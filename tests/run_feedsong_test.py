#!/usr/bin/env python3
"""A feedpak as a song archive: tests/run_feedsong_test.py FEEDSONGTEST --tools DIR --pak FILE [--pak ...] [--codebooks FILE]

Each package is made into an archive for both platforms by feedsongtest (which reads it in several ways, from the
package and from the kept sizes, and compares), with and without a cache folder: the same bytes either way. The
archive is then taken apart with rs-rearmed's reader and looked at: the entries a custom song has, manifests that are
JSON and agree with the package's manifest, sound banks that name and start with their audio, textures of the right
size, and audio that decodes (vgmstream-cli) to what the package's Ogg decodes to (sox). Needs the game's codebook
library; without it the test is skipped."""
import argparse, array, json, os, re, shutil, struct, subprocess, sys, tempfile, wave, zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run_varc_test as varc  # the archive reader with this repository's keys

# rearmed-mods' stems helper keeps a copy of the game's codebook library: in the Mac's caches, on Linux in
# $XDG_CACHE_HOME/rs-rearmed/stems (else ~/.cache)
CODEBOOKS = os.path.expanduser("~/Library/Caches/RS Re-ARMed/stems/codebooks.bin") if sys.platform == "darwin" else \
    os.path.join(os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "rs-rearmed", "stems", "codebooks.bin")

checks = 0


def ok(cond, what):
    global checks
    checks += 1
    if not cond:
        sys.exit("FAIL: " + what)


def pcm(path):
    w = wave.open(path)
    return w.getnframes(), array.array("h", w.readframes(w.getnframes()))


def vocals_of(p):
    """A lyrics song file's payload -> [(time, length, text)]; checks that nothing else is in it"""
    ok(p[:16] == bytes(16), "a lyrics file has no beats, phrases or chords")
    n = struct.unpack_from("<I", p, 16)[0]
    out = []
    for k in range(n):
        t, note, ln = struct.unpack_from("<fif", p, 20 + 60 * k)
        out.append((t, ln, p[32 + 60 * k:80 + 60 * k].split(b"\0")[0].decode()))
    return out


def samples_vocals(a, px, tmp):
    """Real lyrics files, written out as a package's lyrics and made again: the same bytes but for the pitch sung"""
    n = 0
    for name in sorted(os.listdir(a.samples)):
        if not name.endswith(".psarc"):
            continue
        plat = "mac" if name.endswith("_m.psarc") else "pc"
        for entry, data, _ in varc.read_all(px, os.path.join(a.samples, name)):
            if not entry.endswith("_vocals.sng"):
                continue
            f = os.path.join(tmp, "s.sng")
            open(f, "wb").write(data)
            subprocess.run([a.vocalstest, "unpack", plat, f, f + ".bin"], check=True, capture_output=True)
            real = bytearray(open(f + ".bin", "rb").read())
            words = [{"t": float(repr(t)) if False else t, "d": ln, "w": w} for t, ln, w in vocals_of(bytes(real))]
            open(os.path.join(tmp, "l.json"), "w").write(json.dumps(words))
            r = subprocess.run([a.vocalstest, "payload", os.path.join(tmp, "l.json"), f + ".made"], capture_output=True, text=True)
            ok(r.returncode == 0, "%s: %s" % (name, r.stdout))
            for k in range(struct.unpack_from("<I", real, 16)[0]):  # the pitch: custom songs' "none"
                struct.pack_into("<i", real, 24 + 60 * k, 254)
            ok(open(f + ".made", "rb").read() == bytes(real), "%s: its lyrics file made again, byte for byte" % name)
            n += 1
    print("%d real lyrics files made again from their own words" % n)


def widen(chart, low, high, tuning):
    """chart with `low` strings added below and `high` above, a note on each new string, and the tuning"""
    c = json.loads(json.dumps(chart))
    for x in c.get("notes", []) + [n for ch in c.get("chords", []) for n in ch.get("notes", [])]:
        x["s"] += low
    for t in c.get("templates", []):
        for k in ("frets", "fingers"):
            if k in t:
                t[k] = [-1] * low + list(t[k]) + [-1] * high
    first = min(x["t"] for x in c["notes"])
    for k, s in enumerate(list(range(low)) + [low + len(chart["tuning"]) + i for i in range(high)]):
        c["notes"].append({"t": max(0.05, first - 0.3 * (k + 1)), "s": s, "f": 3, "sus": 0})
    c["tuning"] = tuning
    return c


MADE_UP = """feedpak_version: 1.14.0
title: Made Up
artist: Song Bridge
duration: %(duration)s
arrangements:
- {id: lead7, name: Lead, file: arrangements/lead7.json, type: guitar, tuning: [0, 0, 0, 0, 0, 0, 0]}
- {id: bass5, name: Bass, file: arrangements/bass5.json, type: bass, tuning: [0, 0, 0, 0, 0]}
- id: bass6
  name: Bass
  file: arrangements/bass6.json
  type: bass
  tuning: [-5, -5, -5, -5, -4, -4]
  centOffset: -1200
- id: rhythm
  name: Rhythm
  file: arrangements/rhythm.json
  type: guitar
  tuning: [0, 0, 0, 0, 0, 0]
  tones:
    base: Mine
    changes: [{t: 10, name: Two}, {t: 20, name: Three}, {t: 30, name: Four}, {t: 40, name: Five}, {t: 50, name: Six}]
    definitions: %(definitions)s
stems:
- {id: full, file: stems/full.ogg, default: true}
"""


def made_up_native(a, px, tmp, src):
    """A 7-string lead, a 5- and a 6-string bass (feedBack's way: the guitar's offsets an octave down) and a rhythm
    whose tones are the manifest's, made of a real package's charts and audio: served as RS Extended Range's native
    package, each chart and manifest read by rearmed-mods' own reader when it is there; Tone_E on with SB_TONES"""
    z = zipfile.ZipFile(src)
    charts = [json.loads(z.read(n)) for n in z.namelist() if n.startswith("arrangements/") and n.endswith(".json")]
    bass = [c for c in charts if "bass" in c.get("name", "").lower() and len(c.get("tuning", [])) in (4, 6)]
    guitar = [c for c in charts if c not in bass and len(c.get("tuning", [])) == 6 and c.get("notes")]
    if not bass or not guitar or "stems/full.ogg" not in z.namelist():
        print("made-up native package: skipped, %s has no bass, guitar and full mix" % os.path.basename(src))
        return
    b, g = bass[0], guitar[0]
    gear = [d for d in g.get("tones", {}).get("definitions", []) if isinstance(d, dict) and d.get("GearList")]
    if not gear:
        print("made-up native package: skipped, %s has no tone with its gear" % os.path.basename(src))
        return
    defs = [dict(gear[0], Key=k, Name=k) for k in ("Mine", "Two", "Three", "Four", "Five", "Six")]
    b4 = dict(b, tuning=b["tuning"][:4])
    duration = re.search(r"^duration:\s*(\S+)", z.read("manifest.yaml").decode(), re.M).group(1)
    pak = os.path.join(tmp, "made-up.feedpak")
    with zipfile.ZipFile(pak, "w") as out:
        out.writestr("manifest.yaml", MADE_UP % {"duration": duration, "definitions": json.dumps(defs)})
        out.writestr("arrangements/lead7.json", json.dumps(widen(g, 1, 0, [0] * 7)))
        out.writestr("arrangements/bass5.json", json.dumps(widen(b4, 1, 0, [0] * 5)))
        out.writestr("arrangements/bass6.json", json.dumps(widen(b4, 1, 1, [-5, -5, -5, -5, -4, -4])))
        out.writestr("arrangements/rhythm.json", json.dumps(g))
        out.writestr("stems/full.ogg", z.read("stems/full.ogg"))
    want = {"lead7": (0, 7), "bass5": (1, 5), "bass6": (1, 6)}
    cache = os.path.join(tmp, "made-up-cache")
    for tones in (None, "26"):
        env = dict(os.environ, **({"SB_TONES": tones} if tones else {}))
        out = os.path.join(tmp, "made-up.psarc")
        r = subprocess.run([a.feedsongtest, pak, "pc", cache, a.codebooks, out], capture_output=True, text=True, env=env)
        ok(r.returncode == 0 and r.stdout.strip().endswith("ok"), "the made-up package: %s%s" % (r.stdout, r.stderr[-3000:]))
        d = bytearray(open(out, "rb").read())
        ok(d[:4] == b"PSXR", "extended instruments: a native package (PSXR)")
        d[:4] = b"PSAR"  # the test's archive reader knows that magic only
        open(out, "wb").write(d)
        by = dict((n, x) for n, x, _ in varc.read_all(px, out))
        key = re.search(r"^key (\w+)$", r.stdout, re.M).group(1)
        seen = {}
        for n in sorted(by):
            if not (n.startswith("manifests/") and n.endswith(".json")) or n.endswith("_vocals.json"):
                continue
            at = list(json.loads(by[n].decode("utf-8-sig"))["Entries"].values())[0]["Attributes"]
            stem = n.rsplit("/", 1)[1][:-5]
            sng = by.get("songs/bin/generic/%s.sng" % stem)
            ok(sng is not None, "%s: its song file" % n)
            f = os.path.join(tmp, "m.sng")
            open(f, "wb").write(sng)
            subprocess.run([a.vocalstest, "unpack", "pc", f, f + ".bin"], check=True, capture_output=True)
            payload = open(f + ".bin", "rb").read()
            if "ExtendedRange" not in at:
                ok(payload[:4] != b"SNXR" and len(at["Tuning"]) == 6, "%s: a stock arrangement stays the game's own" % n)
                ok(at["Tone_Base"] == "Mine" and at["Tone_A"] == "Mine" and at["Tone_D"] == "Four",
                   "%s: the manifest's tones, not the chart's: %s" % (n, at["Tone_Base"]))
                names = sorted(t["Key"] for t in at["Tones"])
                if tones:
                    ok(at.get("Tone_E") == "Five" and at.get("Tone_F") == "Six" and "Tone_G" not in at and
                       names == ["Five", "Four", "Mine", "Six", "Three", "Two"],
                       "%s: Tone_E with the setting on: %s" % (n, names))
                else:
                    ok("Tone_E" not in at and names == ["Four", "Mine", "Three", "Two"], "%s: four tones with it off: %s" % (n, names))
                seen["rhythm"] = 1
                continue
            ok(at["ExtendedRange"] == {"Version": 1}, "%s: ExtendedRange 1" % n)
            strings = len(at["Tuning"])
            isbass = payload[5] == 1
            ok(payload[:4] == b"SNXR" and payload[4] == 1 and payload[6] == strings and payload[7] == 0,
               "%s: an SNXR chart as wide as its tuning (%d): %s" % (n, strings, payload[:8].hex()))
            ok(at["Tuning"] == dict(("string%d" % i, 0) for i in range(strings)), "%s: standard, lowest first: %s" % (n, at["Tuning"]))
            ok(at.get("CentOffset", 0) == 0 and (at["ArrangementName"] == "Bass") == isbass, "%s: in tune and named as it is" % n)
            ok(len(at["ChordTemplates"]) == 0 or all(len(t["Frets"]) == 6 for t in at["ChordTemplates"]), "%s: chord templates six wide" % n)
            name = [k for k, v in want.items() if v == (isbass, strings)]
            ok(len(name) == 1 and name[0] not in seen, "%s: one of the made-up arrangements: %s" % (n, (isbass, strings)))
            seen[name[0]] = 1
            if a.nativecheck:
                for what, kind, body, need in (("chart", "sng", payload, "ok"), ("manifest", "manifest", by[n], "rewritten 1 bad 0")):
                    i, o = os.path.join(tmp, "nc.in"), os.path.join(tmp, "nc.out")
                    open(i, "wb").write(body)
                    r2 = subprocess.run([a.nativecheck, kind, i, o], capture_output=True, text=True)
                    ok(r2.stdout.strip() == need, "%s: rearmed-mods' reader takes its %s: %s" % (n, what, r2.stdout.strip()))
        ok(sorted(seen) == ["bass5", "bass6", "lead7", "rhythm"], "every made-up arrangement: %s" % sorted(seen))
        hsan = by["manifests/songs_dlc_%s/songs_dlc_%s.hsan" % (key, key)]
        attrs = [e["Attributes"] for e in json.loads(hsan.decode("utf-8-sig"))["Entries"].values()]
        ok(sum("ExtendedRange" in x for x in attrs) == 3, "the song list marks the three native arrangements")
        if a.nativecheck:
            i, o = os.path.join(tmp, "nc.in"), os.path.join(tmp, "nc.out")
            open(i, "wb").write(hsan)
            r2 = subprocess.run([a.nativecheck, "manifest", i, o], capture_output=True, text=True)
            ok(r2.stdout.strip() == "rewritten 3 bad 0", "rearmed-mods' reader takes the song list: %s" % r2.stdout.strip())
    print("made-up native package: a 7-string lead, a 5- and a 6-string bass, the manifest's tones, Tone_E%s" %
          (", read by rearmed-mods' own reader" if a.nativecheck else ""))


class Folder:
    """A feedpak in its folder form, read like a zip."""

    def __init__(self, root):
        self.root = root

    def namelist(self):
        return [os.path.relpath(os.path.join(d, f), self.root).replace(os.sep, "/")
                for d, _, fs in os.walk(self.root) for f in fs]

    def read(self, name):
        return open(os.path.join(self.root, name), "rb").read()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("feedsongtest")
    ap.add_argument("--tools", required=True)
    ap.add_argument("--pak", action="append", default=[])
    ap.add_argument("--vocalstest")
    ap.add_argument("--samples")
    ap.add_argument("--nativecheck", help="tests/nativecheck.c built with rearmed-mods' reader")
    ap.add_argument("--codebooks", default=CODEBOOKS)
    a = ap.parse_args()
    if not os.path.exists(a.codebooks):
        print("skipped: no codebook library at", a.codebooks)
        return
    if not a.pak:
        print("skipped: no --pak given")
        return
    px = varc.reader(a.tools, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "keys.h"))
    sound_tools = shutil.which("vgmstream-cli") and shutil.which("sox")
    if not sound_tools:
        print("skipped: the audio played and compared with the package's (it needs sox and vgmstream-cli)")
    with tempfile.TemporaryDirectory() as tmp:
        if a.samples and a.vocalstest:
            samples_vocals(a, px, tmp)
        if a.vocalstest:
            lj = os.path.join(tmp, "odd.json")
            for text_, want in (('[{"t": 2, "d": 1, "w": "b+"}, {"t": "1.5", "w": "a-"}, {"t": -1, "w": "x"}, {"w": "no time"}, 7, {"t": 3, "w": ""}]', "ok 2"),
                                ('{"not": "a list"}', "not a list"), ("[]", "no lyrics"), ("nonsense", "not a list"),
                                ('[{"t": 1, "w": "' + "é" * 60 + '+"}]', "ok 1")):
                open(lj, "w").write(text_)
                r = subprocess.run([a.vocalstest, "payload", lj, lj + ".bin"], capture_output=True, text=True)
                ok(want in r.stdout, "odd lyrics %r: %s" % (text_[:30], r.stdout))
            got = vocals_of(open(lj + ".bin", "rb").read())
            ok(len(got[0][2].encode()) < 48 and got[0][2].endswith("+") and got[0][2].startswith("é"), "a long syllable is cut at a character and keeps its line end")
            open(lj, "w").write(json.dumps([{"t": i * 0.5, "d": 0.2, "w": "la%d" % i} for i in range(300)]))
            r = subprocess.run([a.vocalstest, "fuzz", lj, "3000"], capture_output=True, text=True)
            ok(r.returncode == 0, "damaged lyrics: %s%s" % (r.stdout, r.stderr[-2000:]))
        zips = [p for p in a.pak if not os.path.isdir(p)]
        if zips:
            made_up_native(a, px, tmp, zips[0])
        for pak in a.pak:
            z = Folder(pak) if os.path.isdir(pak) else zipfile.ZipFile(pak)
            text = z.read("manifest.yaml").decode()
            title = re.search(r"^title:\s*(.+)$", text, re.M).group(1).strip().strip("'\"")
            artist = re.search(r"^artist:\s*(.+)$", text, re.M).group(1).strip().strip("'\"")
            for plat, adir, sdir in (("mac", "audio/mac/", "songs/bin/macos/"), ("pc", "audio/windows/", "songs/bin/generic/")):
                outs = []
                for cache in (os.path.join(tmp, "cache"), "-"):
                    out = os.path.join(tmp, "out-%d.psarc" % len(outs))
                    r = subprocess.run([a.feedsongtest, pak, plat, cache, a.codebooks, out], capture_output=True, text=True)
                    ok(r.returncode == 0 and r.stdout.strip().endswith("ok"), "%s (%s): %s%s" % (pak, plat, r.stdout, r.stderr[-3000:]))
                    outs.append(open(out, "rb").read())
                said = r.stdout
                ok(outs[0] == outs[1], "the same archive with and without kept sizes")
                key = re.search(r"^key (\w+)$", said, re.M).group(1)
                ents = varc.read_all(px, out)
                by = dict((n, d) for n, d, _ in ents)
                ok(len(by) == len(ents), "no name twice")
                ok(by.get("appid.appid") == b"248750", "the free DLC's AppID")
                for n in ("gamexblocks/nsongs/%s.xblock" % key, "%s_aggregategraph.nt" % key, "songs/arr/%s_showlights.xml" % key,
                          "flatmodels/rs/rsenumerable_root.flat", "flatmodels/rs/rsenumerable_song.flat",
                          adir + "song_%s.bnk" % key, adir + "song_%s_preview.bnk" % key):
                    ok(n in by and by[n], "%s is there" % n)
                for px_, size in ((64, 2176), (128, 8320), (256, 32896)):
                    d = by.get("gfxassets/album_art/album_%s_%d.dds" % (key, px_), b"")
                    ok(len(d) == size and d[:4] == b"DDS ", "album art %d" % px_)
                hsan = json.loads(by["manifests/songs_dlc_%s/songs_dlc_%s.hsan" % (key, key)].decode("utf-8-sig"))
                arrs = [e["Attributes"] for e in hsan["Entries"].values()]
                played = [x for x in arrs if "SongName" in x]  # (the vocals' line has no song name)
                ok(played and all(x["SongName"] == title and x["ArtistName"] == artist for x in played), "the song list manifest names the song")
                manifests = [n for n in by if n.startswith("manifests/") and n.endswith(".json")]
                sngs = [n for n in by if n.startswith(sdir) and n.endswith(".sng")]
                ok(len(manifests) == len(arrs) == len(sngs) > 0, "a manifest and a song file for each arrangement listed")
                for n in manifests:
                    m = json.loads(by[n].decode("utf-8-sig"))
                    at = list(m["Entries"].values())[0]["Attributes"]
                    ok(at["PersistentID"] in hsan["Entries"], n + ": listed by its persistent ID")
                    if n.endswith("_vocals.json"):
                        continue
                    ok(at["SongKey"].lower() == key and at["Tones"] and at["Tone_Base"] in [t["Key"] for t in at["Tones"]],
                       "%s: its key and a tone it starts with" % n)
                    ok(adir.split("/")[1] in ("mac", "windows") and len(at["PhraseIterations"]) > 0 and len(at["Sections"]) > 0, n + ": phrases and sections")
                # the package's lyrics are the song's vocals, word for word
                has = "lyrics.json" in z.namelist() and re.search(r"^lyrics:", text, re.M)
                voc = [n for n in sngs if n.endswith("_vocals.sng")]
                ok(bool(voc) == bool(has), "a vocals song file when the package has lyrics, and only then")
                if voc and a.vocalstest:
                    f = os.path.join(tmp, "v.sng")
                    open(f, "wb").write(by[voc[0]])
                    subprocess.run([a.vocalstest, "unpack", plat, f, f + ".bin"], check=True, capture_output=True)
                    got = vocals_of(open(f + ".bin", "rb").read())
                    want = sorted(json.loads(z.read("lyrics.json")), key=lambda w: w["t"])
                    ok(len(got) == len(want), "%d syllables, the package has %d" % (len(got), len(want)))
                    ok(all(abs(g[0] - w["t"]) < 1e-4 and g[2] == w["w"] for g, w in zip(got, want)), "each at its time with its text")
                # the banks name their audio and start with it; the audio is the package's
                wems = sorted(n for n in by if n.startswith(adir) and n.endswith(".wem"))
                ok(len(wems) == 2, "two audio files")
                for bnk, ogg in ((adir + "song_%s.bnk" % key, "stems/full.ogg"), (adir + "song_%s_preview.bnk" % key, "preview.ogg")):
                    d = by[bnk]
                    ok(d[:4] == b"BKHD" and d[36:40] == b"DIDX", bnk + ": a sound bank")
                    fid, off, size = struct.unpack_from("<III", d, 44)
                    wem = by.get(adir + "%d.wem" % fid)
                    ok(wem is not None and d[64:64 + size] == wem[:size], bnk + ": names its audio and starts with it")
                    if ogg in z.namelist() and plat == "mac" and sound_tools:
                        open(os.path.join(tmp, "a.wem"), "wb").write(wem)
                        open(os.path.join(tmp, "a.ogg"), "wb").write(z.read(ogg))
                        subprocess.run(["vgmstream-cli", "-o", os.path.join(tmp, "a.wav"), os.path.join(tmp, "a.wem")], check=True, capture_output=True)
                        subprocess.run(["sox", os.path.join(tmp, "a.ogg"), "-b", "16", os.path.join(tmp, "b.wav")], check=True, capture_output=True)
                        (n1, x), (n2, y) = pcm(os.path.join(tmp, "a.wav")), pcm(os.path.join(tmp, "b.wav"))
                        ok(n1 == n2 and max(abs(p - q) for p, q in zip(x, y)) <= 2, "%s plays as the package's %s" % (bnk, ogg))
            print("%s: %s by %s, key %s, %d arrangements; %s" % (os.path.basename(pak), title, artist, key, len(arrs),
                                                                    re.search(r"^note (.*)$", said, re.M).group(1) or "nothing left out"))
    print("ok, %d checks" % checks)


if __name__ == "__main__":
    main()
