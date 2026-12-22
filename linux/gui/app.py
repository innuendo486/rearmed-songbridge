#!/usr/bin/env python3
"""Re-ARMed Song Bridge for Linux: the installer app, as the Mac's (app/Sources/SongBridgeApp/SongBridgeApp.swift).

One window: puts the mod into RS Re-ARMed's mods folders (the Mac game's and Learn & Play's), brings it up to date,
takes it out again, and sets the settings it has. What it does is in installer.py beside it, which needs no window.

    python3 linux/gui/app.py [--home DIR]

The window is GTK 3 (PyGObject), which a Linux desktop has, as RS Re-ARMed's installer and Re-ARMed Mods use.
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import gi  # noqa: E402

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gio, GLib, Gtk  # noqa: E402

import installer as inst  # noqa: E402

TITLE = "Re-ARMed Song Bridge"
CSS = b"""
.page-title { font-size: 1.35em; font-weight: 600; }
.dim { opacity: 0.66; }
.caption { font-size: 0.86em; opacity: 0.66; }
.good-icon { color: #2fa84f; }
.warning-icon { color: #e08600; }
.action-icon { color: @theme_selected_bg_color; }
"""


def short(path):
    """path with the home folder as ~"""
    home = os.path.expanduser("~")
    return "~" + path[len(home):] if path == home or path.startswith(home + os.sep) else path


def label(text, *classes, wrap=True):
    l = Gtk.Label(label=text, xalign=0)
    l.set_line_wrap(wrap)
    l.set_max_width_chars(60)
    for c in classes:
        l.get_style_context().add_class(c)
    return l


class Window(Gtk.ApplicationWindow):
    def __init__(self, app, installer):
        super().__init__(application=app, title=TITLE)
        self.inst = installer
        self.set_default_size(520, -1)
        self.set_resizable(False)
        self.set_wmclass("rearmed-songbridge", TITLE)

        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=14, margin=20)
        self.add(box)
        box.pack_start(label("Song Bridge", "page-title"), False, False, 0)
        box.pack_start(label("Each game of RS Re-ARMed plays the other platform's songs, and feedpak song packages "
                             "(experimental), straight from its dlc folder: the Mac game reads PC songs (_p.psarc), "
                             "Learn & Play Mac songs (_m.psarc). Needs RS Re-ARMed 1.23.0 or later (1.24.0 for "
                             "Learn & Play, and on arm64).", "dim"),
                       False, False, 0)
        box.pack_start(Gtk.Separator(), False, False, 0)

        status = Gtk.Box(spacing=10)
        self.icon = Gtk.Image()
        self.icon.set_valign(Gtk.Align.START)
        status.pack_start(self.icon, False, False, 0)
        texts = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        self.status = label("")
        self.found = label("", "caption")
        texts.pack_start(self.status, False, False, 0)
        texts.pack_start(self.found, False, False, 0)
        status.pack_start(texts, True, True, 0)
        box.pack_start(status, False, False, 0)

        self.dups_row, self.dups, self.dups_handler = self.setting_row(
            "Hide duplicate feedpaks",
            "A feedpak is left out when the game already has a song with the same artist and title.", self.on_dups)
        box.pack_start(self.dups_row, False, False, 0)
        self.tones_row, self.tones, self.tones_handler = self.setting_row(
            "Feedpak tones past four (Tone_E to Tone_Z)",
            "Needs rearmed-mods' Seven-String Guitar; without it those tone changes are left out, as when this is off.",
            self.on_tones)
        box.pack_start(self.tones_row, False, False, 0)

        self.message = label("")
        box.pack_start(self.message, False, False, 0)

        buttons = Gtk.Box(spacing=8)
        self.install = Gtk.Button(label="Install")
        self.install.connect("clicked", lambda _b: self.act(self.inst.install))
        self.install.get_style_context().add_class("suggested-action")
        self.install.set_can_default(True)
        self.remove = Gtk.Button(label="Remove")
        self.remove.connect("clicked", lambda _b: self.act(self.inst.uninstall))
        self.songs = Gtk.Button(label="Show Songs Folder")
        self.songs.set_tooltip_text("Put .psarc archives and .feedpak packages here, or in a folder inside it.")
        self.songs.connect("clicked", self.on_songs)
        buttons.pack_start(self.install, False, False, 0)
        buttons.pack_start(self.remove, False, False, 0)
        buttons.pack_end(self.songs, False, False, 0)
        box.pack_start(buttons, False, False, 0)

        # brought back to the front: what changed meanwhile (the game started or quit, another install), the last
        # result kept until the next action
        self.connect("focus-in-event", lambda *_a: self.show_state(keep_message=True))
        self.inst.refresh()
        self.show_state()
        self.show_all()
        self.show_state()  # (hides what doesn't apply, after show_all)

    def setting_row(self, title, caption, on_toggled):
        """A setting's check box with its title and caption: (row, check box, its handler)"""
        row = Gtk.Box(spacing=10)
        check = Gtk.CheckButton()
        check.set_valign(Gtk.Align.START)
        handler = check.connect("toggled", on_toggled)
        row.pack_start(check, False, False, 0)
        texts = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2)
        texts.pack_start(label(title), False, False, 0)
        texts.pack_start(label(caption, "caption"), False, False, 0)
        row.pack_start(texts, True, True, 0)
        return row, check, handler

    def act(self, what):
        what()
        self.show_state()

    def on_tones(self, button):
        self.inst.set_extended_tones(button.get_active())
        self.show_state(refresh=False)

    def on_dups(self, button):
        self.inst.set_hide_duplicates(button.get_active())
        self.show_state(refresh=False)

    def on_songs(self, _button):
        folder = self.inst.songs_folder
        if folder:
            os.makedirs(folder, exist_ok=True)
            try:
                Gio.AppInfo.launch_default_for_uri(GLib.filename_to_uri(folder, None), None)
            except GLib.Error as e:
                self.inst.message = "The folder could not be opened: %s" % e.message
                self.show_state(refresh=False)

    def show_state(self, refresh=False, keep_message=False):
        if refresh or keep_message:
            message = self.inst.message
            self.inst.refresh()
            if keep_message:
                self.inst.message = message
        i, s, v = self.inst, self.inst.state, self.inst.version
        have = i.bundled_version
        texts = {
            inst.NO_REARMED: "RS Re-ARMed is not installed (no game in %s)." % short(i.home),
            inst.NOT_INSTALLED: "Not installed." + (" This app has %s." % have if have else ""),
            inst.INSTALLED: "Installed, version %s." % v,
            inst.PARTLY_INSTALLED: i.partly_installed_text if s == inst.PARTLY_INSTALLED else "",
            inst.UPDATE_AVAILABLE: "Version %s is installed." % v + (" This app has %s." % have if have else ""),
            inst.NEWER_INSTALLED: "A newer version (%s) is installed than this app has" % v + (" (%s)." % have if have else "."),
            inst.NO_BUNDLED_LIBRARY: "This app was built without the mod.",
            inst.OTHER_MACHINE: i.other_machine_text if s == inst.OTHER_MACHINE else "",
        }
        self.status.set_text(texts[s])
        self.found.set_text("Found in %s: %s" % (short(i.home), ", ".join(i.edition_names)) if i.found else "")
        self.found.set_visible(i.found)
        name, kind = (("emblem-ok-symbolic", "good-icon") if s == inst.INSTALLED else
                      ("go-down-symbolic", "action-icon") if s in (inst.NOT_INSTALLED, inst.PARTLY_INSTALLED,
                                                                   inst.UPDATE_AVAILABLE) else
                      ("dialog-warning-symbolic", "warning-icon"))
        self.icon.set_from_icon_name(name, Gtk.IconSize.LARGE_TOOLBAR)
        ctx = self.icon.get_style_context()
        for c in ("good-icon", "action-icon", "warning-icon"):
            ctx.remove_class(c)
        ctx.add_class(kind)
        for row, check, handler, on in ((self.dups_row, self.dups, self.dups_handler, i.hide_duplicates),
                                        (self.tones_row, self.tones, self.tones_handler, i.extended_tones)):
            row.set_visible(s != inst.NO_REARMED)
            with check.handler_block(handler):
                check.set_active(on)
        self.message.set_text(i.message or "")
        self.message.set_visible(bool(i.message))
        label_ = {inst.NOT_INSTALLED: "Install", inst.PARTLY_INSTALLED: "Install", inst.UPDATE_AVAILABLE: "Update"}.get(s)
        self.install.set_visible(label_ is not None)
        if label_:
            self.install.set_label(label_)
            self.install.grab_default()
        self.remove.set_visible(s in (inst.INSTALLED, inst.PARTLY_INSTALLED, inst.UPDATE_AVAILABLE,
                                      inst.NEWER_INSTALLED))
        self.songs.set_visible(i.songs_folder is not None)


class App(Gtk.Application):
    def __init__(self, installer):
        super().__init__(application_id="io.github.innuendo486.rearmed-songbridge",
                         flags=Gio.ApplicationFlags.NON_UNIQUE)
        self.inst = installer

    def do_activate(self):
        provider = Gtk.CssProvider()
        provider.load_from_data(CSS)
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), provider,
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        Window(self, self.inst).present()


def main(argv=None):
    ap = argparse.ArgumentParser(description=TITLE)
    ap.add_argument("--home", help="RS Re-ARMed's home, with Learn & Play in its learn-play/ "
                    "(default: $RS_NATIVE_HOME, else ~/.local/share/rs-rearmed)")
    a = ap.parse_args(argv)
    GLib.set_prgname("rearmed-songbridge")
    GLib.set_application_name(TITLE)
    return App(inst.Installer(home=a.home)).run([sys.argv[0]])


if __name__ == "__main__":
    sys.exit(main())
