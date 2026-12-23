# rearmed-songbridge

A mod for RS Re-ARMed: each edition reads the other platform's song archives in place. The Mac edition reads
`*_p.psarc`, Learn & Play reads `*_m.psarc`. Nothing is converted or written to disk. A song that is in `dlc` in
both forms is shown once, from the edition's own archive.

An [RS Extended Range](https://github.com/SomeeName/rs-extended-range) native package (`x_rsxr_p.psarc`, or a Mac
form `x_rsxr_m.psarc` as rocksmithconvert makes one: charts for seven or eight strings or a five- or six-string bass)
is served the same way, as it is but for its platform's parts (the names and the aggregate graph): it keeps its
`PSXR` magic, its plain table of contents and its plain charts, byte for byte. An edition reads it only with the
native format's support (rearmed-mods' Seven-String Guitar, with Plain Packages on), as it would its own. Any other
plain archive is served encrypted, so that it needs nothing of the game.

A custom song (an archive with a `toolkit.version`) is served with the AppID custom songs are made with, 248750, so
the game lists it whatever AppID it carries. Other archives keep theirs.

An edition only looks in its own `dlc` folder. To share one edition's songs with the other, link its folder into
the other's (one way only, or the folders contain each other):

    ln -s "<RS Re-ARMed>/game/dlc" "<RS Re-ARMed>/learn-play/game/dlc/mac-edition"

## Install

1. Download `Re-ARMed-Song-Bridge-<version>.zip` from the [Releases](https://github.com/innuendo486/rearmed-songbridge/releases)
   page, open it and move **Re-ARMed Song Bridge.app** to Applications.
2. Quit RS Re-ARMed, open the app and click **Install**. It puts the mod into the mods folder of each edition that is
   installed (`~/Library/Application Support/RS Re-ARMed/mods` and `.../learn-play/mods`); the game loads it at its
   next start. **Update** brings an older one up to date, **Remove** takes it out again; songs are never touched.

The app is not notarized: the first time, open it with a right-click and **Open** (or allow it in System Settings,
Privacy & Security). Needs RS Re-ARMed 1.14.0 or later.

### On Linux

RS Re-ARMed's Linux edition runs the Mac game and Learn & Play, on x86-64 PCs and, as a beta, on arm64 ones. Each game
reads the other platform's archives and feedpaks as it does on the Mac: the Mac game PC archives (`*_p.psarc`), Learn &
Play Mac archives (`*_m.psarc`).

1. Download `Re-ARMed_Song_Bridge-<version>-x86_64.AppImage` (on an arm64 PC `...-aarch64.AppImage`), make it
   executable (`chmod +x`, or Allow executing in the file's properties) and open it.
2. Quit RS Re-ARMed and click **Install**. It puts `songbridge.so` into the mods folder of each game that is installed
   (`~/.local/share/rs-rearmed/mods` and `.../learn-play/mods`, or the same in `$RS_NATIVE_HOME`); the game loads it
   at its next start. **Update** and **Remove** work as on the Mac.

The app uses the system's Python 3 with GTK 3 (PyGObject), as RS Re-ARMed's installer does; a desktop has them.
Start the AppImage with `--menu` to add it to the applications menu (`--no-menu` takes it out).
Without that, the app writes an entry that no menu shows, `~/.local/share/applications/rearmed-songbridge.desktop`, so
that KDE Plasma gives its window the app's icon.
The settings are in `~/.local/share/rs-rearmed/songbridge.ini`, one file for both games, and what is kept of feedpaks
in `~/.cache/rs-rearmed/songbridge`. Needs RS Re-ARMed 1.23.0 or later, its first release with the Linux edition.
Learn & Play on Linux, and either game on arm64, needs 1.24.0 or later. To share one game's songs with the other, link
its `dlc` into a folder of the other's, as above:

    ln -s ~/.local/share/rs-rearmed/game/dlc ~/.local/share/rs-rearmed/learn-play/game/dlc/mac-edition

On arm64 it has been tried on a Raspberry Pi 5 (Learn & Play) and on an M1 MacBook Air with Fedora Asahi Remix (both
games).

## Feedpaks (experimental)

A [feedpak](https://github.com/got-feedBack/feedpak-spec) in `dlc` or a folder below it (`x.feedpak`, the zip or the
folder form) is listed as a song of the edition and played from the package: its charts become the game's song files,
its audio is repacked into the game's own format without being decoded, its cover becomes the album art, its lyrics
the song's vocals, and tones the package carries in the game's form are used as they are. Nothing of the song is written to disk; the sizes of
what a package turns into are kept in `~/Library/Caches/RS Re-ARMed/songbridge` (on Linux `~/.cache/rs-rearmed/songbridge`;
`RS_SONGBRIDGE_CACHE` names another folder), so that only a package's first start takes a moment. That folder can be deleted at any time.
A start that finds many new packages makes them on as many threads as the processor has, up to sixteen, while the game
waits at its profile screen, and the game's log counts them every ten seconds: a library of 2,144 took two minutes on
a four-core desktop processor of 2014, and the starts after took no time for them.

A 7- or 8-string guitar and a 5- or 6-string bass are served in RS Extended Range's native form (the package's archive
a native package, `PSXR`, with charts as wide as the instrument), so an edition plays them only with rearmed-mods'
Seven-String Guitar with Plain Packages on, as it would a native package. A 6-string bass written as feedBack writes
one (steps from the guitar's standard, a cent offset of an octave down) is read as the B E A D G C it is. Tones the
manifest gives an arrangement (its `tones`) take the place of the chart's.

The game has four tones an arrangement changes between; a package's changes to more are left out. With
`extended_tones = on` in `~/Library/Application Support/RS Re-ARMed/songbridge.ini` (on Linux
`~/.local/share/rs-rearmed/songbridge.ini`; the app's **Feedpak tones past four**; `RS_SONGBRIDGE_SETTINGS` names
another file) they are written as Tone_E to Tone_Z, up to 26 in all. Only
rearmed-mods' Seven-String Guitar (on RS Re-ARMed 1.22.0 or later) plays those; without it the changes are left out
as before. The setting is read when the game starts.

A package converted from an archive is the same song with a song key of its own, which the game would list twice. A
package is therefore left out when the game already has a song with the same artist and title, as the song list
manifests give them (whatever the case of Latin letters, the spaces and the punctuation): in an archive in `dlc`, in
the game's own `songs.psarc` beside it, or in an earlier package. A song of the first Rocksmith's DLC (the RS1
compatibility pack) counts only when RS Re-ARMed counts that DLC as owned, as the game shows only those. The game's
log counts the packages left out. `hide_duplicate_feedpaks = off` in the same file (the app's **Hide duplicate
feedpaks**, on unless turned off) lists them all. A package by the name of an archive in its folder (`x.feedpak` beside
`x_p.psarc` or `x_m.psarc`) is left out whatever its song, as the two would be listed by one name.

It is experimental: two packages have been played, in both editions. What it does not do yet:

- **More than one lyric track.** The package's primary lyrics are the song's; translations and transliterations are
  left out.
- **Audio the game cannot be given as it is.** Ogg Vorbis is repacked when every codebook it uses decodes to entries
  (and values) that a codebook in the game's library has: what libvorbis writes, old versions included (feedBack's
  packages from the 2003 libvorbis 1.0.1), and what ffmpeg's own Vorbis encoder writes. Where the game's codebook has
  other codewords, the audio's codewords are written again; the sound is the same, bit for bit. A package with only
  Opus, MP3 or a Vorbis whose codebooks the game has nothing like is not served. A package without a full mix plays
  one of its stems.
- **More than eight strings (six on a bass), drums, keys, notation.** Arrangements the game has no place for are left
  out; a guitar chart with more strings keeps its lowest eight (the notes above are left out, and said so).
- **Tones made outside the game.** Without a tone in the game's own form an arrangement gets a plain default tone.
- **Phrase names.** The package format has none, so every phrase counts as its own: the game's difficulty for one
  chorus does not carry to the next.
- **Two songs whose audio gets the same number** (it is made from the song's name; unlikely, not checked).

What was left out of a package, or put right in it, is said in the game's log (`[songbridge]`). An empty file named
`trace` in the cache folder makes the mod log every open, read and close of what it serves.

## Building

Needs an RS Re-ARMed with the file provider interface (`rc_file.h`).

    ./build.sh             # build/songbridge.dylib
    ./build.sh --install   # into the mods folder of each installed edition
    ./build.sh --test      # no game needed
    app/build-app.sh       # app/build/Re-ARMed Song Bridge.app, the installer, with the mod inside
    app/build-app.sh --zip # and the release download; --test: the installer's tests

`VERSION` is the mod's version: it is in the library, where the installer reads it.

On GitHub, every push and pull request builds the Mac and Linux versions (x86-64 and arm64) and runs the tests that
need no game (`.github/workflows/build.yml`). A release: set `VERSION`, push the commit to main, then a tag `v<VERSION>`
(`git tag v0.4.0 && git push origin v0.4.0`). `release.yml` builds and tests them again and makes a draft release
of that tag with the Mac's zip, the x86-64 Linux AppImage and `songbridge.so`, and the arm64 AppImage and
`songbridge-aarch64.so` (a beta); write its notes and publish it on GitHub.

The release also gets `mod.json` and its signature, `mod.json.sig` (Ed25519), for RS Re-ARMed's installer, which can
then offer the mod. `mod.json` has the version, and each app's file name, size and SHA-256, with the oldest RS Re-ARMed it
works with. The installer opens nothing of a release whose signature is wrong or missing. `release/files.json` lists the
files and those oldest versions (`needs`; a version up to `after` gets no `mod.json`, as its app has no `--install`); `release/mod_json.py` makes, signs and checks the two files.

The installer runs the downloaded app with `--install --home DIR` (DIR is RS Re-ARMed's folder), which does what
**Install** does, with no window. It exits with 0 when every installed game has this version or a newer one, which
stays; 1 when not, with why on stderr; 2 for arguments it doesn't know. RS Re-ARMed's installer rests on that and on
`mod.json`'s form, so keep both.

The private key is the secret `MOD_SIGNING_KEY` of the repository's environment `release`. It is in no commit, log or
message: whoever has it can make a release that players' installers accept. Its public half is in `files.json`, and RS
Re-ARMed's installer has to have the same. The environment is set up once, in Settings > Environments > `release`: a required reviewer,
deployments limited to the tags `v*`, and the secret, the one line of the key's file
(`gh secret set MOD_SIGNING_KEY --env release < FILE`). A new key (`release/mod_json.py keygen FILE`) needs a new RS
Re-ARMed too: the installers in use refuse what it signs.

On Linux (x86-64 or arm64), the same `./build.sh` makes `build/songbridge.so` (it needs a C compiler and zlib's
headers), and `--install` puts it into `~/.local/share/rs-rearmed/mods` and `.../learn-play/mods`, for each game
installed (plain `char` is signed on arm64 too, as RS Re-ARMed builds the games). What
macOS has and Linux has not is in `linux/`: the CommonCrypto calls and `mergesort` (`linux/compat.c`, behind
`linux/compat`), the installer app (`linux/gui`, Python and GTK 3), and the scripts:

    linux/container-build.sh         # build/songbridge.so and the AppImage, built on Ubuntu 22.04 (podman or docker)
    linux/container-build.sh --test  # the same after linux/test.sh in that container
    linux/container-build.sh aarch64 [--test]  # the same for arm64, into build/aarch64 (emulated on an x86-64 PC)
    linux/test.sh                    # the tests that need no game, on Linux
    linux/appimage.sh                # the AppImage of what ./build.sh made, on this system

The container's build runs on Ubuntu 22.04, Debian 12, SteamOS 3 and everything newer. The album art is read with
stb_image there (`vendor/stb`) and scaled by the area of each source pixel, so its textures differ a little from the
Mac's (scaled by Core Graphics). Everything else the mod serves unpacks to the same files as on the Mac; what it packs
is packed by the system's zlib, whose bytes can differ (zlib-ng's do), and what is kept of feedpaks is worked out again
when that zlib changes. The tests' tools on Linux: `cjpeg` (libjpeg-turbo's tools) for the album art's, `sox` and
`vgmstream-cli` for the sound's (without them those say so and are left out).

`RS_REARMED` names the rs-rearmed checkout to build against (default `~/src/rs-rearmed`). The tests compare with the
offline converter (`--converter FILE`) and with sample archives: `--samples DIR`, a folder with songs as both
`x_p.psarc` and `x_m.psarc` (default `/Volumes/Storage/Rocksmith/songs/backup-dlc`; without such a folder the parts
that need samples are skipped, and the test says so), `--all` for every sample. RS Extended Range native packages are
tried in both editions, each with its Mac form made by the test: each `--native FILE` (by default two DotCharter
exports in `~/Downloads`, a 7-string lead with a 5-string bass and a stock rhythm, and an 8-string lead, when they are
there), and packages made from a sample: a 7- and an 8-string lead, a 5- and a 6-string bass, and an encrypted
7-string one, with the sample itself as the stock control.
The parts a feedpak's archive is made of have tests of their own: `--test-pak`, `--test-varc`, `--test-wem`,
`--test-cache`, `--test-feed` (`--pak FILE` for each package to try, the zip or the folder form; the first zip is also
made into a package of extended instruments and the manifest's own tones), `--test-names --pak FILE` (a package left
out beside a song with its artist and title, in both editions), and `tests/build_*_test.sh` for the song
file writer, the manifests, the sound banks and the album art. Where rearmed-mods is checked out (`RS_MODS`, default
`~/src/rearmed-mods`), the native charts and manifests written are also read by its own reader of the format. Some need the game's codebook library, which the game
gives at run time and rearmed-mods' stems helper keeps a copy of; without it they say so and skip.

## License

MIT (`LICENSE`). The libraries in `vendor/` are other people's, under their own licenses: libyaml and yyjson (MIT) and
stb_image (public domain or MIT); see `vendor/README.md`.
