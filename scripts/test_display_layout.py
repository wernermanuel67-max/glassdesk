#!/usr/bin/env python3
"""Unit tests for GlassDesk Universal Linux Display Layout parsers (Top 10 DEs)."""
import json
import unittest
import display_layout as dl


class TestDisplayLayoutParsers(unittest.TestCase):
    def test_gdctl_gnome(self):
        sample = """
Monitors:
├──Monitor HDMI-1 (Samsung 24")
│  ├──Product: LS24DG30X
│  └──Current mode
│      └──1920x1080@179.998
└──Monitor Meta-0 (MetaVendor)
   ├──Product: Virtual remote monitor
   └──Current mode
       └──1620x1215@60.000
Logical monitors:
├──Logical monitor #1
│  ├──Position: (0, 0)
│  ├──Primary: yes
│  └──Monitors: (1)
│      └──HDMI-1 (Samsung 24")
└──Logical monitor #2
   ├──Position: (0, 1080)
   ├──Primary: no
   └──Monitors: (1)
       └──Meta-0 (MetaVendor)
"""
        mons = dl.parse_gdctl(sample)
        self.assertEqual(len(mons), 2)
        self.assertEqual(mons[0]["connector"], "HDMI-1")
        self.assertTrue(mons[0]["primary"])
        self.assertEqual((mons[1]["x"], mons[1]["y"], mons[1]["width"], mons[1]["height"]), (0, 1080, 1620, 1215))

    def test_kscreen_kde_plasma(self):
        sample = """
Output: 1 DP-1
    enabled
    connected
    priority 1
    Geometry: 0,0 2560x1440
    Modes:  1:2560x1440@144*!
Output: 2 Virtual-1
    enabled
    connected
    priority 2
    Geometry: 2560,0 1920x1080
    Modes:  1:1920x1080@60*
"""
        mons = dl.parse_kscreen(sample)
        self.assertEqual(len(mons), 2)
        self.assertTrue(mons[0]["primary"])
        self.assertEqual(mons[1]["connector"], "Virtual-1")
        self.assertEqual((mons[1]["x"], mons[1]["y"], mons[1]["width"], mons[1]["height"]), (2560, 0, 1920, 1080))

    def test_hyprctl_hyprland(self):
        sample = json.dumps([
            {"name": "DP-1", "model": "LG UltraGear", "width": 1920, "height": 1080, "refreshRate": 144.0, "x": 0, "y": 0},
            {"name": "HEADLESS-2", "model": "Virtual", "width": 1620, "height": 1215, "refreshRate": 60.0, "x": -1620, "y": 0},
        ])
        mons = dl.parse_hyprctl(sample)
        self.assertEqual(len(mons), 2)
        self.assertEqual(mons[1]["connector"], "HEADLESS-2")
        self.assertEqual(mons[1]["x"], -1620)

    def test_swaymsg_sway(self):
        sample = json.dumps([
            {"name": "eDP-1", "make": "BOE", "model": "Panel", "active": True, "focused": True,
             "rect": {"x": 0, "y": 0, "width": 1920, "height": 1080}, "current_mode": {"refresh": 60000}},
            {"name": "HEADLESS-1", "make": "Sway", "model": "Virtual", "active": True, "focused": False,
             "rect": {"x": 1920, "y": 0, "width": 1280, "height": 960}, "current_mode": {"refresh": 60000}},
        ])
        mons = dl.parse_swaymsg(sample)
        self.assertEqual(len(mons), 2)
        self.assertTrue(mons[0]["primary"])
        self.assertEqual(mons[1]["width"], 1280)

    def test_wlr_randr_wlroots(self):
        sample = """
HDMI-A-1 "Samsung Display"
  Enabled: yes
  Modes:
    1920x1080 px, 60.000000 Hz (preferred, current)
  Position: 0,0
HEADLESS-1 "Virtual"
  Enabled: yes
  Modes:
    1620x1215 px, 60.000000 Hz (current)
  Position: 1920,0
"""
        mons = dl.parse_wlr_randr(sample)
        self.assertEqual(len(mons), 2)
        self.assertEqual(mons[1]["x"], 1920)
        self.assertEqual(mons[1]["height"], 1215)

    def test_xrandr_x11_cinnamon_xfce_mate_i3(self):
        sample = """
Screen 0: minimum 320 x 200, current 3840 x 1080, maximum 16384 x 16384
HDMI-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis)
VIRTUAL1 connected 1920x1080+1920+0 (normal left inverted right x axis y axis)
DP-2 disconnected
"""
        mons = dl.parse_xrandr(sample)
        self.assertEqual(len(mons), 2)
        self.assertTrue(mons[0]["primary"])
        self.assertEqual(mons[1]["connector"], "VIRTUAL1")
        self.assertEqual(mons[1]["x"], 1920)


if __name__ == "__main__":
    unittest.main()
