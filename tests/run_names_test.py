#!/usr/bin/env python3
"""A feedpak whose song an archive has by artist and title: tests/run_names_test.py SBTEST VARCTEST --pak FILE
[--codebooks FILE]

A package converted from an archive has a song key of its own (made from the artist and the title), so the listing
knows the two for one song by the artist and title in each one's song list manifest (.hsan). The package is copied
as a folder with an artist and a title set here; next to it goes an archive made by varctest whose song key is another
but whose song has that artist and title, spelt with other capitals (an accented one too) and punctuation. The
package is left out, in both editions, beside an archive of the edition's own and one of the other's, in a folder
below the archive's, when the game's own songs.psarc beside the dlc folder has the song, and beside a song of the
first Rocksmith's DLC that counts as owned (RS_STEAM_OWNED), and beside an archive of another song by its own name
(the two would be listed by one name); it is shown beside an archive of another song, beside that DLC song when it
isn't owned, and with hide_duplicate_feedpaks = off. Needs the game's codebook library (the
package's audio is made); without it the test is skipped."""
import argparse, json, os, re, shutil, subprocess, sys, tempfile, zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from run_feedsong_test import CODEBOOKS

SFX = {"mac-x64": "_m.psarc", "win-x86": "_p.psarc"}
OTHER = {"mac-x64": "win-x86", "win-x86": "mac-x64"}
ARTIST, TITLE = "Test Artist", "Song Bridge's Café"
RS1 = 206165  # (a WIN32 AppID of the first Rocksmith's DLC)
checks = 0


def ok(cond, what):
    global checks
    checks += 1
    if not cond:
        sys.exit("FAIL: " + what)


def package(src, out):
    """src (a zip or a folder) as the folder out, its manifest's artist and title ARTIST and TITLE"""
    if os.path.isdir(src):
        shutil.copytree(src, out)
    else:
        zipfile.ZipFile(src).extractall(out)
    mf = os.path.join(out, "manifest.yaml")
    text = open(mf, encoding="utf-8").read()
    for field, value in (("artist", ARTIST), ("title", TITLE)):
        text, n = re.subn(r"(?m)^%s:.*$" % field, "%s: %s" % (field, json.dumps(value, ensure_ascii=False)), text)
        ok(n == 1, "%s: one %s line in its manifest" % (src, field))
    open(mf, "w", encoding="utf-8").write(text)


def archive(varctest, tmp, tag, key, artist, title, rs1=None):
    """An archive with one song, key, whose song list manifest says artist and title (and, given rs1, that it is a
    song of the first Rocksmith's DLC with that AppID): its path"""
    d = os.path.join(tmp, "arc-" + tag)
    at = {"ArtistName": artist, "SongName": title, "SongKey": key}
    if rs1:
        at["DLCRS1Key"] = [{"WIN32": rs1}]
    hsan = {"Entries": {"0123456789ABCDEF0123456789ABCDEF": {"Attributes": at}}, "InsertRoot": "Static.Songs.Headers"}
    files = [("manifests/songs_dlc_%s/songs_dlc_%s.hsan" % (key, key),
              json.dumps(hsan, indent=2, ensure_ascii=False).encode()),
             ("gamexblocks/nsongs/%s.xblock" % key, b"<game/>\n")]
    for n, data in files:
        os.makedirs(os.path.dirname(os.path.join(d, n)), exist_ok=True)
        open(os.path.join(d, n), "wb").write(data)
    open(os.path.join(d, "names.txt"), "w").write("\n".join(n for n, _ in files) + "\n")
    out = os.path.join(tmp, tag + ".psarc")
    r = subprocess.run([varctest, d, out], capture_output=True, text=True)
    ok(r.returncode == 0, "%s: varctest: %s%s" % (tag, r.stdout, r.stderr))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sbtest")
    ap.add_argument("varctest")
    ap.add_argument("--pak", required=True)
    ap.add_argument("--codebooks", default=CODEBOOKS)
    a = ap.parse_args()
    if not os.path.exists(a.codebooks):
        print("skipped: no codebook library at", a.codebooks)
        return
    tmp = tempfile.mkdtemp(prefix="songbridge-names-")
    try:
        pak = os.path.join(tmp, "src.feedpak")
        package(a.pak, pak)
        same = archive(a.varctest, tmp, "same", "otherkey", ARTIST.upper(), "Song-Bridges  CAFÉ!")
        rs1 = archive(a.varctest, tmp, "rs1", "rs1key", ARTIST, TITLE, rs1=RS1)
        another = archive(a.varctest, tmp, "another", "anotherkey", ARTIST, "Another Song")
        on = os.path.join(tmp, "default.ini")
        off = os.path.join(tmp, "off.ini")
        open(on, "w").write("# nothing set: packages of a song an archive has are left out\n")
        open(off, "w").write("hide_duplicate_feedpaks = off\n")
        n = [0]

        def listing(target, settings, *files, disc=None, sub="", owned=None, stat=None):
            """The names the game finds in the dlc folder (or its folder sub) holding files, and the log; given stat, a
            name in the folder, what the game finds there as well (sbtest's stat: served or real, its size)"""
            n[0] += 1
            dlc = os.path.join(tmp, "case%d" % n[0], "dlc")
            os.makedirs(dlc)
            if disc:  # the game's own songs, beside the dlc folder
                os.symlink(disc, os.path.join(os.path.dirname(dlc), "songs.psarc"))
            for name, src in files:
                os.makedirs(os.path.dirname(os.path.join(dlc, name)), exist_ok=True)
                os.symlink(src, os.path.join(dlc, name))
            env = dict(os.environ, SB_TEST_CODEBOOKS=a.codebooks, RS_SONGBRIDGE_SETTINGS=settings,
                       RS_SONGBRIDGE_CACHE=os.path.join(tmp, "cache"))
            env.pop("RS_STEAM_OWNED", None)
            if owned:
                env["RS_STEAM_OWNED"] = owned
            r = subprocess.run([a.sbtest, target, "list", os.path.join(dlc, sub)], capture_output=True, text=True,
                               env=env)
            ok(r.returncode == 0, "sbtest %s list: exit %d\n%s" % (target, r.returncode, r.stderr))
            # (the package's own name is listed as it is: the game reads only archives)
            got = sorted(x for x in r.stdout.split() if not x.endswith(".feedpak"))
            if not stat:
                return got, r.stderr
            r = subprocess.run([a.sbtest, target, "stat", os.path.join(dlc, sub, stat)], capture_output=True, text=True,
                               env=env)
            ok(r.returncode == 0, "sbtest %s stat: exit %d\n%s" % (target, r.returncode, r.stderr))
            return got, r.stderr, r.stdout.strip()

        for target in ("mac-x64", "win-x86"):
            own, other = SFX[target], SFX[OTHER[target]]
            got, log = listing(target, on, ("song.feedpak", pak), ("another" + own, another))
            ok(got == ["another" + own, "song" + own], "%s: the package beside an archive of another song: shown (%s)\n%s" % (target, got, log))
            got, log = listing(target, on, ("song.feedpak", pak), ("same" + own, same))
            ok(got == ["same" + own], "%s: the package beside an archive of its song: left out (%s)" % (target, got))
            ok("1 feedpaks by artist and title" in log, "%s: the log says why\n%s" % (target, log))
            got, _ = listing(target, on, ("song.feedpak", pak), ("same" + other, same))
            ok(got == ["same" + own], "%s: beside the other platform's archive of its song: left out (%s)" % (target, got))
            got, _ = listing(target, on, ("sub/song.feedpak", pak), ("another" + own, another), sub="sub")
            ok(got == ["song" + own], "%s: in a folder below another song's archive: shown (%s)" % (target, got))
            got, _ = listing(target, on, ("sub/song.feedpak", pak), ("same" + own, same), sub="sub")
            ok(got == [], "%s: in a folder below its song's archive: left out (%s)" % (target, got))
            for owned, shown in ((None, True), (str(RS1 + 1), True), ("1,%d" % RS1, False), ("all", False)):
                got, _ = listing(target, on, ("song.feedpak", pak), ("rs1" + own, rs1), owned=owned)
                want = ["rs1" + own] + (["song" + own] if shown else [])
                ok(got == want, "%s: beside the first Rocksmith's DLC song, RS_STEAM_OWNED=%s: %s (%s)"
                   % (target, owned, "shown" if shown else "left out", got))
            got, _ = listing(target, on, ("song.feedpak", pak), disc=same)
            ok(got == [], "%s: a song of the game's own (songs.psarc): left out (%s)" % (target, got))
            got, _ = listing(target, on, ("song.feedpak", pak), disc=another)
            ok(got == ["song" + own], "%s: the game's own songs, another: shown (%s)" % (target, got))
            # by one name: the game lists it once, and it is the archive's (as it is beside the edition's own)
            _, _, the_arc = listing(target, on, ("song" + other, another), stat="song" + own)
            _, _, the_pak = listing(target, on, ("song.feedpak", pak), stat="song" + own)
            ok(the_arc.startswith("served ") and the_pak.startswith("served ") and the_arc != the_pak,
               "%s: the archive and the package served apart, by sizes of their own (%s, %s)" % (target, the_arc, the_pak))
            got, log, both = listing(target, on, ("song.feedpak", pak), ("song" + other, another), stat="song" + own)
            ok(got == ["song" + own] and both == the_arc, "%s: beside the other platform's archive of another song by the "
               "same name: the archive (%s, %s, the archive's %s)" % (target, got, both, the_arc))
            ok("1 left out" in log, "%s: the package counted as left out\n%s" % (target, log))
            got, log = listing(target, off, ("song.feedpak", pak), ("same" + own, same))
            ok(got == ["same" + own, "song" + own], "%s: hide_duplicate_feedpaks = off: shown (%s)" % (target, got))
            ok("shown as well" in log, "%s: the log says the setting is off\n%s" % (target, log))
            print("  %s  a feedpak of an archive's song, by artist and title" % target)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("passed: %d checks" % checks)


if __name__ == "__main__":
    main()
