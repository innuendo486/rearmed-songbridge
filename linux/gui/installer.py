"""What the Linux installer does, without a window: the Mac app's Installer (app/Sources/SongBridgeApp/Installer.swift).

It installs the mod the app carries (songbridge.so beside this file, put there by linux/appimage.sh) into RS Re-ARMed's
mods folders: <home>/mods for the Mac game, <home>/learn-play/mods for Learn & Play, the same file in both, as the Mac
app does. RS Re-ARMed loads what is there when the game starts. <home> is RS Re-ARMed's home on Linux:
$RS_NATIVE_HOME, else $XDG_DATA_HOME/rs-rearmed, else ~/.local/share/rs-rearmed. A game is installed when its folder
has a game/.
"""
import argparse
import os
import platform
import re
import shutil
import subprocess
import sys

FILE_NAME = "songbridge.so"
VERSION_MARKER = b"songbridge-version:"
SETTINGS_HEADER = "# Re-ARMed Song Bridge's settings: the game reads them when it starts"

# The states, as the Mac app's, and OTHER_MACHINE
NO_REARMED = "noRearmed"                # neither game is installed
NOT_INSTALLED = "notInstalled"
INSTALLED = "installed"                 # up to date (version)
PARTLY_INSTALLED = "partlyInstalled"    # this version is installed for one game, and the other lacks the mod
UPDATE_AVAILABLE = "updateAvailable"    # another version is installed
NEWER_INSTALLED = "newerInstalled"      # a newer mod than the app's (a newer release or a local build)
NO_BUNDLED_LIBRARY = "noBundledLibrary"  # the app was run without the mod beside it
OTHER_MACHINE = "otherMachine"          # the app's mod is for the other machine (other_machine)

# The games RS Re-ARMed runs on Linux, as the Mac app's editions: (name, folder in the home)
EDITIONS = (("the Mac game", ""), ("Learn & Play", "learn-play"))
# This machine, as Linux names it (the Mac's is "arm64", where the tests run too)
MACHINE = platform.machine()

# The machines a mod is built for, by its ELF header's e_machine (byte 18): (Linux's name, what a player reads)
BUILDS = {0x3E: ("x86_64", "x86-64"), 0xB7: ("aarch64", "arm64")}


def other_machine(path):
    """The names in BUILDS of the machine the mod is for and of this one, when they are two; else None. An app for the
    other machine may open here (box64 and FEX run x86-64 programs on arm64, and the app is the system's Python's), but
    the game can't load its mod."""
    try:
        with open(path, "rb") as f:
            head = f.read(20)
    except OSError:
        return None
    built = BUILDS.get(head[18]) if len(head) == 20 and head[:4] == b"\x7fELF" else None
    here = next((b for b in BUILDS.values() if b[0] == MACHINE), None)
    return (built, here) if built and here and built != here else None


# Their programs' process names: the Mac game's, Learn & Play's
PROCESSES = ("rs-rearmed", "rs2014_lp")


def default_home(env=os.environ):
    if env.get("RS_NATIVE_HOME"):
        return env["RS_NATIVE_HOME"]
    data = env.get("XDG_DATA_HOME", "")
    if not data.startswith("/"):
        data = os.path.join(os.path.expanduser("~"), ".local", "share")
    return os.path.join(data, "rs-rearmed")


def game_running():
    """A program of RS Re-ARMed's runs (PROCESSES)"""
    for name in PROCESSES:
        try:
            if subprocess.run(["pgrep", "-x", name], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode == 0:
                return True
        except OSError:
            pass
    return False


def version_of(path):
    """The version tag the mod carries (sb_version_tag in src/songbridge.c); None for a mod without one"""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return None
    at = data.find(VERSION_MARKER)
    if at < 0:
        return None
    tail = data[at + len(VERSION_MARKER):at + len(VERSION_MARKER) + 32]
    return tail.split(b"\0", 1)[0].decode("utf-8", "replace")


def is_newer(version, other):
    """Versions are major.minor.patch (VERSION), compared by their numbers; one that doesn't parse is never newer"""
    if not version or not version[0].isdigit():
        return False

    def parts(v):
        return [(int(p) if p.isdigit() else 0, p) for p in re.split(r"[.\-]", v)]

    a, b = parts(version), parts(other or "")
    n = max(len(a), len(b))
    a += [(0, "")] * (n - len(a))
    b += [(0, "")] * (n - len(b))
    return a > b


def setting(name, text, default=False):
    """A "name = value" line's value is on (on, 1, true, yes), as the mod reads it; default without the line"""
    for line in text.splitlines():
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        if key.strip().lower() != name:
            continue
        words = re.split(r"[ \t#;]+", value.strip())
        return (words[0].lower() if words else "") in ("on", "1", "true", "yes")
    return default


def with_setting(name, value, text):
    """text with the setting's line set to value (added when there is none), the other lines as they are"""
    lines = text.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    line = "%s = %s" % (name, value)
    for i, old in enumerate(lines):
        if "=" in old and old.split("=", 1)[0].strip().lower() == name:
            lines[i] = line
            break
    else:
        if not lines:
            lines.append(SETTINGS_HEADER)
        lines.append(line)
    return "\n".join(lines) + "\n"


def same_file(a, b):
    try:
        with open(a, "rb") as fa, open(b, "rb") as fb:
            return fa.read() == fb.read()
    except OSError:
        return False


class Installer:
    def __init__(self, bundled=None, home=None, game_is_running=game_running):
        here = os.path.dirname(os.path.abspath(__file__))
        if bundled is None:
            bundled = os.path.join(here, FILE_NAME)
        self.bundled = bundled if bundled and os.path.isfile(bundled) else None
        self.home = home or default_home()
        self.game_is_running = game_is_running
        self.state = NOT_INSTALLED
        self.version = None  # the state's version
        self.message = None
        self.edition_names = []
        self.extended_tones = False
        self.hide_duplicates = True

    @property
    def bundled_version(self):
        return version_of(self.bundled) if self.bundled else None

    @property
    def other_machine_text(self):
        """What the window says in OTHER_MACHINE: which app this machine needs"""
        built, here = other_machine(self.bundled)
        return ("This app is for %s PCs, and this PC is %s. To install the mod, download "
                "Re-ARMed_Song_Bridge-%s-%s.AppImage." % (built[1], here[1], self.bundled_version, here[0]))

    @property
    def partly_installed_text(self):
        """What the window says in PARTLY_INSTALLED: which game has the mod, and which lacks it"""
        have = [n for n, f in self.editions if os.path.isfile(self.installed_path(f))]
        lack = [n for n in self.edition_names if n not in have]
        return "Installed for %s, but not yet for %s." % (" and ".join(have), " and ".join(lack))

    @property
    def editions(self):
        """The installed games: [(name, folder)], each folder with its game/ and mods/"""
        out = []
        for name, sub in EDITIONS:
            folder = os.path.join(self.home, sub) if sub else self.home
            if os.path.isdir(os.path.join(folder, "game")):
                out.append((name, folder))
        return out

    @property
    def found(self):
        """RS Re-ARMed is installed: a game's folder has a game/"""
        return bool(self.editions)

    @staticmethod
    def installed_path(folder):
        return os.path.join(folder, "mods", FILE_NAME)

    @property
    def songs_folder(self):
        """Where songs go: the Mac game's dlc when it is there (Learn & Play sees it through a link, when one is made),
        else Learn & Play's (a .psarc archive or a .feedpak package there, or in a folder inside it)"""
        editions = self.editions
        return os.path.join(editions[0][1], "game", "dlc") if editions else None

    @property
    def settings_path(self):
        """The mod's settings, one file for both games (songbridge.c reads it)"""
        return os.path.join(self.home, "songbridge.ini")

    def _settings_text(self):
        try:
            with open(self.settings_path, encoding="utf-8") as f:
                return f.read()
        except (OSError, UnicodeDecodeError):
            return ""

    def refresh(self):
        self.message = None
        editions = self.editions
        self.edition_names = [name for name, _ in editions]
        text = self._settings_text()
        self.extended_tones = setting("extended_tones", text)
        self.hide_duplicates = setting("hide_duplicate_feedpaks", text, True)
        self.version = None
        if not editions:
            self.state = NO_REARMED
            return
        bundled_version = self.bundled_version
        if not self.bundled or not bundled_version:
            self.state = NO_BUNDLED_LIBRARY
            return
        if other_machine(self.bundled):
            self.state = OTHER_MACHINE
            return
        installed = [p for p in (self.installed_path(f) for _, f in editions) if os.path.isfile(p)]
        if not installed:
            self.state = NOT_INSTALLED
            return
        if len(installed) == len(editions) and all(same_file(p, self.bundled) for p in installed):
            self.state, self.version = INSTALLED, bundled_version
            return
        versions = [version_of(p) or "unknown" for p in installed]
        # never offered as an update, in either game: it would put the older mod over the newer
        # (one for the other machine is not: no game here loads it, as in a home copied from another PC)
        newer = [v for p, v in zip(installed, versions) if is_newer(v, bundled_version) and not other_machine(p)]
        if newer:
            self.state, self.version = NEWER_INSTALLED, newer[0]
        elif len(installed) < len(editions) and all(v == bundled_version for v in versions):
            self.state, self.version = PARTLY_INSTALLED, bundled_version
        else:
            self.state, self.version = UPDATE_AVAILABLE, versions[0]

    def has_newer(self, folder):
        """The game has a newer mod than the app's, and one for this machine: the app leaves it alone"""
        path = self.installed_path(folder)
        return is_newer(version_of(path), self.bundled_version) and not other_machine(path)

    def install(self):
        """Whether every game has the mod after it: the app's, or a newer one, which stays"""
        if not self.bundled:
            return False
        if other_machine(self.bundled):
            self.refresh()  # (which says so)
            return False
        if self.game_is_running():
            self.message = "Quit RS Re-ARMed first."
            return False
        editions = self.editions
        temp, done = None, False
        try:
            for _, folder in editions:
                if self.has_newer(folder):
                    continue
                target = self.installed_path(folder)
                temp = target + ".new"
                os.makedirs(os.path.dirname(target), exist_ok=True)
                # a new file renamed over the old one, never a library the game may have loaded overwritten in place
                shutil.copyfile(self.bundled, temp)
                os.chmod(temp, 0o755)
                os.replace(temp, target)
                temp = None
            result = "Installed for %s. Start RS Re-ARMed to use it." % " and ".join(n for n, _ in editions)
            done = True
        except OSError as e:
            if temp:
                try:
                    os.unlink(temp)
                except OSError:
                    pass
            result = "Install failed: %s" % (e.strerror or e)
        self.refresh()
        self.message = result
        return done

    def uninstall(self):
        if self.game_is_running():
            self.message = "Quit RS Re-ARMed first."
            return
        try:
            for _, folder in self.editions:
                if os.path.exists(self.installed_path(folder)):
                    os.unlink(self.installed_path(folder))
            result = "Removed. RS Re-ARMed starts without the mod; your songs are untouched."
        except OSError as e:
            result = "Remove failed: %s" % (e.strerror or e)
        self.refresh()
        self.message = result

    def _save_setting(self, name, on):
        """The setting written into the file, its other lines kept: True, or False with the message why not"""
        text = with_setting(name, "on" if on else "off", self._settings_text())
        try:
            os.makedirs(self.home, exist_ok=True)
            temp = self.settings_path + ".new"
            with open(temp, "w", encoding="utf-8") as f:
                f.write(text)
            os.replace(temp, self.settings_path)
            self.message = "RS Re-ARMed uses this from its next start."
            return True
        except OSError as e:
            self.message = "The setting could not be saved: %s" % (e.strerror or e)
            return False

    def set_extended_tones(self, on):
        if self._save_setting("extended_tones", on):
            self.extended_tones = on

    def set_hide_duplicates(self, on):
        """hide_duplicate_feedpaks: a feedpak whose song an archive has, by artist and title, is left out (the default)"""
        if self._save_setting("hide_duplicate_feedpaks", on):
            self.hide_duplicates = on


def main(argv=None):
    """--install [--home DIR]: what Install does, with no window (and no GTK), for RS Re-ARMed's installer. It exits
    with 0 when every game in DIR has the mod, this app's version or a newer one, which stays; 1 when not, with why
    on stderr; 2 for arguments it doesn't know. RS Re-ARMed's installer rests on these: keep them."""
    parser = argparse.ArgumentParser(prog="rearmed-songbridge", allow_abbrev=False)
    parser.add_argument("--install", action="store_true", required=True)
    parser.add_argument("--home", metavar="DIR", help="RS Re-ARMed's folder (default: %(default)s)", default=default_home())
    args = parser.parse_args(argv)
    if not args.home:
        parser.error("--home needs a folder")  # ("" would be the current one)
    i = Installer(home=os.path.abspath(args.home))
    i.refresh()
    refused = {NO_REARMED: lambda: "RS Re-ARMed is not installed in %s." % args.home,
               NO_BUNDLED_LIBRARY: lambda: "This app was built without the mod.",
               OTHER_MACHINE: lambda: i.other_machine_text}.get(i.state)
    if refused:
        print(refused(), file=sys.stderr)
        return 1
    if not i.install():
        print(i.message, file=sys.stderr)
        return 1
    if i.state == NEWER_INSTALLED:
        print("Version %s is installed, newer than this app's: it stays." % i.version)
    else:
        print(i.message)
    return 0


if __name__ == "__main__":
    sys.exit(main())
