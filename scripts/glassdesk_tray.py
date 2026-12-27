#!/usr/bin/env python3
"""GlassDesk System-Tray Indicator for GNOME / Linux (AyatanaAppIndicator3)."""
import json
import os
import subprocess
import urllib.request
import webbrowser

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("AyatanaAppIndicator3", "0.1")
from gi.repository import AyatanaAppIndicator3, GLib, Gtk

API_BASE = os.environ.get("GLASSDESK_URL", "http://127.0.0.1:8080")
ICON_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "web", "icon.svg")


def api_get(path):
    try:
        with urllib.request.urlopen(f"{API_BASE}{path}", timeout=1.5) as r:
            return json.loads(r.read().decode("utf-8"))
    except Exception:
        return None


def api_post(path):
    try:
        req = urllib.request.Request(f"{API_BASE}{path}", method="POST")
        with urllib.request.urlopen(req, timeout=1.5) as r:
            return r.status == 200
    except Exception:
        return False


class GlassDeskTray:
    def __init__(self):
        icon = ICON_PATH if os.path.exists(ICON_PATH) else "video-display"
        self.ind = AyatanaAppIndicator3.Indicator.new(
            "glassdesk-tray",
            icon,
            AyatanaAppIndicator3.IndicatorCategory.APPLICATION_STATUS,
        )
        self.ind.set_status(AyatanaAppIndicator3.IndicatorStatus.ACTIVE)
        self.ind.set_title("GlassDesk")

        self.tv_on = True
        self.ipad_on = False

        menu = Gtk.Menu()

        self.item_status = Gtk.MenuItem(label="GlassDesk: Verbinde …")
        self.item_status.set_sensitive(False)
        menu.append(self.item_status)

        menu.append(Gtk.SeparatorMenuItem())

        item_open = Gtk.MenuItem(label="GlassDesk Control öffnen")
        item_open.connect("activate", lambda _: webbrowser.open(f"{API_BASE}/control.html"))
        menu.append(item_open)

        self.item_tv = Gtk.MenuItem(label="TV-Audio (Pi 3): AN")
        self.item_tv.connect("activate", self.on_toggle_tv)
        menu.append(self.item_tv)

        self.item_ipad = Gtk.MenuItem(label="iPad-Audio: AUS")
        self.item_ipad.connect("activate", self.on_toggle_ipad)
        menu.append(self.item_ipad)

        item_disc = Gtk.MenuItem(label="Alle Geräte trennen")
        item_disc.connect("activate", lambda _: (api_post("/api/disconnect?all=1"), self.poll()))
        menu.append(item_disc)

        menu.append(Gtk.SeparatorMenuItem())

        item_restart = Gtk.MenuItem(label="Server neu starten")
        item_restart.connect(
            "activate",
            lambda _: subprocess.Popen(["systemctl", "--user", "restart", "manu-second-screen.service"]),
        )
        menu.append(item_restart)

        item_quit = Gtk.MenuItem(label="Tray beenden")
        item_quit.connect("activate", lambda _: Gtk.main_quit())
        menu.append(item_quit)

        menu.show_all()
        self.ind.set_menu(menu)
        self.poll()
        GLib.timeout_add_seconds(3, self.poll)

    def on_toggle_tv(self, _):
        api_post(f"/api/tv-audio?on={0 if self.tv_on else 1}")
        self.poll()

    def on_toggle_ipad(self, _):
        api_post(f"/api/ipad-audio?on={0 if self.ipad_on else 1}")
        self.poll()

    def poll(self):
        d = api_get("/api/devices")
        if not d:
            self.item_status.set_label("GlassDesk: Server offline")
            return True
        n = d.get("connected_clients", 0)
        self.tv_on = bool(d.get("tv_audio", False))
        self.ipad_on = bool(d.get("ipad_audio", False))
        self.item_status.set_label(f"GlassDesk · {n} Gerät(e) verbunden")
        self.item_tv.set_label(f"TV-Audio (Pi 3): {'AN' if self.tv_on else 'AUS'}")
        self.item_ipad.set_label(f"iPad-Audio: {'AN' if self.ipad_on else 'AUS'}")
        return True


if __name__ == "__main__":
    GlassDeskTray()
    Gtk.main()
