"""What the Linux installer does, without a window: the Mac app's Installer (app/Sources/SongBridgeApp/Installer.swift).

It installs the mod the app carries (songbridge.so beside this file, put there by linux/appimage.sh) into RS Re-ARMed's
mods folder, <home>/mods, where RS Re-ARMed loads it when the game starts. <home> is RS Re-ARMed's home on Linux:
$RS_NATIVE_HOME, else $XDG_DATA_HOME/rs-rearmed, else ~/.local/share/rs-rearmed. RS Re-ARMed is installed when it
has a game/ there. Linux has one edition, the Mac game's, so there is one mods folder.
"""
import os
import re
import shutil
import subprocess

FILE_NAME = "songbridge.so"
VERSION_MARKER = b"songbridge-version:"
SETTINGS_HEADER = "# Re-ARMed Song Bridge's settings: the game reads them when it starts"

# The states, as the Mac app's
NO_REARMED = "noRearmed"                # RS Re-ARMed is not installed
NOT_INSTALLED = "notInstalled"
INSTALLED = "installed"                 # up to date (version)
UPDATE_AVAILABLE = "updateAvailable"    # another version is installed
NEWER_INSTALLED = "newerInstalled"      # a newer mod than the app's (a newer release or a local build)
NO_BUNDLED_LIBRARY = "noBundledLibrary"  # the app was run without the mod beside it


def default_home(env=os.environ):
    if env.get("RS_NATIVE_HOME"):
        return env["RS_NATIVE_HOME"]
    data = env.get("XDG_DATA_HOME", "")
    if not data.startswith("/"):
        data = os.path.join(os.path.expanduser("~"), ".local", "share")
    return os.path.join(data, "rs-rearmed")


def game_running():
    """RS Re-ARMed's program runs (its process is rs-rearmed)"""
    try:
        return subprocess.run(["pgrep", "-x", "rs-rearmed"], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode == 0
    except OSError:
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
        self.extended_tones = False
        self.hide_duplicates = True

    @property
    def bundled_version(self):
        return version_of(self.bundled) if self.bundled else None

    @property
    def found(self):
        """RS Re-ARMed is installed: its home has a game/"""
        return os.path.isdir(os.path.join(self.home, "game"))

    @property
    def installed_path(self):
        return os.path.join(self.home, "mods", FILE_NAME)

    @property
    def songs_folder(self):
        """Where songs go: the game's dlc (a .psarc archive or a .feedpak package there, or in a folder inside it)"""
        return os.path.join(self.home, "game", "dlc") if self.found else None

    @property
    def settings_path(self):
        """The mod's settings (songbridge.c reads them)"""
        return os.path.join(self.home, "songbridge.ini")

    def _settings_text(self):
        try:
            with open(self.settings_path, encoding="utf-8") as f:
                return f.read()
        except (OSError, UnicodeDecodeError):
            return ""

    def refresh(self):
        self.message = None
        text = self._settings_text()
        self.extended_tones = setting("extended_tones", text)
        self.hide_duplicates = setting("hide_duplicate_feedpaks", text, True)
        self.version = None
        if not self.found:
            self.state = NO_REARMED
            return
        bundled_version = self.bundled_version
        if not self.bundled or not bundled_version:
            self.state = NO_BUNDLED_LIBRARY
            return
        if not os.path.isfile(self.installed_path):
            self.state = NOT_INSTALLED
            return
        if same_file(self.installed_path, self.bundled):
            self.state, self.version = INSTALLED, bundled_version
            return
        installed = version_of(self.installed_path) or "unknown"
        # never offered as an update: it would put the older mod over the newer
        if is_newer(installed, bundled_version):
            self.state, self.version = NEWER_INSTALLED, installed
        else:
            self.state, self.version = UPDATE_AVAILABLE, installed

    def install(self):
        if not self.bundled:
            return
        if self.game_is_running():
            self.message = "Quit RS Re-ARMed first."
            return
        target = self.installed_path
        temp = target + ".new"
        try:
            os.makedirs(os.path.dirname(target), exist_ok=True)
            # a new file renamed over the old one, never a library the game may have loaded overwritten in place
            shutil.copyfile(self.bundled, temp)
            os.chmod(temp, 0o755)
            os.replace(temp, target)
            result = "Installed. Start RS Re-ARMed to use it."
        except OSError as e:
            try:
                os.unlink(temp)
            except OSError:
                pass
            result = "Install failed: %s" % (e.strerror or e)
        self.refresh()
        self.message = result

    def uninstall(self):
        if self.game_is_running():
            self.message = "Quit RS Re-ARMed first."
            return
        try:
            if os.path.exists(self.installed_path):
                os.unlink(self.installed_path)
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
