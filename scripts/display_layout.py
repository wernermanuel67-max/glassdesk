#!/usr/bin/env python3
"""
GlassDesk Universal Linux Display Layout Controller.
Supports the Top 10 Linux Desktop Environments & Window Managers:
  1. GNOME (Wayland)          -> gdctl
  2. KDE Plasma 5/6           -> kscreen-doctor
  3. Hyprland                 -> hyprctl
  4. Sway                     -> swaymsg
  5. COSMIC (Pop!_OS)         -> cosmic-randr
  6. wlroots (Wayfire/Labwc/River/Niri/LXQt-Wayland) -> wlr-randr
  7. Cinnamon (X11)           -> xrandr
  8. XFCE (X11)               -> xrandr
  9. MATE (X11)               -> xrandr
 10. Budgie / LXQt / i3 (X11) -> xrandr
"""
import json
import os
import re
import shutil
import subprocess
import sys


def run_cmd(args):
    try:
        res = subprocess.run(args, capture_output=True, text=True, timeout=4)
        return res.stdout or ""
    except Exception:
        return ""


def detect_desktop():
    de = os.environ.get("XDG_CURRENT_DESKTOP", "") or os.environ.get("DESKTOP_SESSION", "")
    session = os.environ.get("XDG_SESSION_TYPE", "").lower()
    de_low = de.lower()

    if "gnome" in de_low and shutil.which("gdctl"):
        return ("GNOME (Wayland)" if session == "wayland" else "GNOME"), "gdctl"
    if ("kde" in de_low or "plasma" in de_low) and shutil.which("kscreen-doctor"):
        return ("KDE Plasma (Wayland)" if session == "wayland" else "KDE Plasma"), "kscreen-doctor"
    if "hyprland" in de_low and shutil.which("hyprctl"):
        return "Hyprland (Wayland)", "hyprctl"
    if "sway" in de_low and shutil.which("swaymsg"):
        return "Sway (Wayland)", "swaymsg"
    if "cosmic" in de_low and shutil.which("cosmic-randr"):
        return "COSMIC (Wayland)", "cosmic-randr"

    # Fallback by available tool & session type
    if session == "wayland":
        for name, tool in [
            ("GNOME (Wayland)", "gdctl"),
            ("KDE Plasma (Wayland)", "kscreen-doctor"),
            ("Hyprland (Wayland)", "hyprctl"),
            ("Sway (Wayland)", "swaymsg"),
            ("COSMIC (Wayland)", "cosmic-randr"),
            ("wlroots (Wayland)", "wlr-randr"),
        ]:
            if shutil.which(tool):
                return name, tool

    if shutil.which("xrandr"):
        label = de.split(":")[0] if de else "X11"
        return f"{label} (X11)", "xrandr"

    return (de or "Linux"), "none"


def is_virtual_connector(conn, product=""):
    c = conn.lower()
    p = product.lower()
    return (
        c.startswith("meta-")
        or c.startswith("headless")
        or c.startswith("virtual")
        or c.startswith("dummy")
        or "virtual" in p
        or "headless" in p
    )


# ---------------------------------------------------------------------------
# Backend Parsers (pure functions for easy unit testing!)
# ---------------------------------------------------------------------------

def parse_gdctl(out):
    mons = []
    in_logical = False
    expecting_mode = False
    cur_x = cur_y = 0
    cur_primary = False

    for line in out.splitlines():
        if "Logical monitors:" in line:
            in_logical = True
            continue
        if not in_logical:
            m = re.search(r"Monitor\s+(\S+)", line)
            if m:
                mons.append({
                    "connector": m.group(1), "product": "", "mode": "",
                    "x": 0, "y": 0, "width": 1920, "height": 1080, "primary": False,
                })
                expecting_mode = False
            elif mons and "Product:" in line:
                mons[-1]["product"] = line.split("Product:", 1)[1].strip()
            elif mons and "Current mode" in line:
                expecting_mode = True
            elif expecting_mode and mons:
                mm = re.search(r"(\d+)x(\d+)@([\d.]+)", line)
                if mm:
                    mons[-1]["mode"] = mm.group(0)
                    mons[-1]["width"] = int(mm.group(1))
                    mons[-1]["height"] = int(mm.group(2))
                expecting_mode = False
        else:
            pm = re.search(r"Position:\s*\((-?\d+),\s*(-?\d+)\)", line)
            if pm:
                cur_x, cur_y = int(pm.group(1)), int(pm.group(2))
            elif "Primary:" in line:
                cur_primary = "yes" in line.lower()
            else:
                for mon in mons:
                    if re.search(rf"\b{re.escape(mon['connector'])}\b", line):
                        mon["x"], mon["y"], mon["primary"] = cur_x, cur_y, cur_primary
                        break
    return mons


def parse_kscreen(out):
    # Strip ANSI escape codes from kscreen-doctor -o
    clean = re.sub(r"\x1b\[[0-9;]*m", "", out)
    mons = []
    cur = None
    for line in clean.splitlines():
        m = re.match(r"\s*Output:\s+\d+\s+(\S+)", line)
        if m:
            if cur:
                mons.append(cur)
            cur = {
                "connector": m.group(1), "product": m.group(1), "mode": "",
                "x": 0, "y": 0, "width": 1920, "height": 1080, "primary": False,
            }
        elif cur:
            if "priority 1" in line.lower() or "primary" in line.lower():
                cur["primary"] = True
            gm = re.search(r"Geometry:\s*(-?\d+),(-?\d+)\s+(\d+)x(\d+)", line)
            if gm:
                cur["x"], cur["y"] = int(gm.group(1)), int(gm.group(2))
                cur["width"], cur["height"] = int(gm.group(3)), int(gm.group(4))
            mm = re.search(r"(\d+x\d+@\d+(?:\.\d+)?)\*", line)
            if mm:
                cur["mode"] = mm.group(1)
    if cur:
        mons.append(cur)
    if mons and not any(m["primary"] for m in mons):
        mons[0]["primary"] = True
    return mons


def parse_hyprctl(out):
    try:
        data = json.loads(out)
    except Exception:
        return []
    mons = []
    for idx, m in enumerate(data):
        w = int(m.get("width", 1920))
        h = int(m.get("height", 1080))
        hz = m.get("refreshRate", 60)
        mons.append({
            "connector": m.get("name", f"MON-{idx}"),
            "product": m.get("model") or m.get("description") or m.get("name", ""),
            "mode": f"{w}x{h}@{hz:.2f}",
            "x": int(m.get("x", 0)),
            "y": int(m.get("y", 0)),
            "width": w,
            "height": h,
            "primary": idx == 0,
        })
    return mons


def parse_swaymsg(out):
    try:
        data = json.loads(out)
    except Exception:
        return []
    mons = []
    for idx, m in enumerate(data):
        if not m.get("active", True):
            continue
        rect = m.get("rect", {})
        mode = m.get("current_mode", {})
        w = int(rect.get("width") or mode.get("width") or 1920)
        h = int(rect.get("height") or mode.get("height") or 1080)
        hz = (mode.get("refresh", 60000) / 1000.0) if mode.get("refresh") else 60.0
        mons.append({
            "connector": m.get("name", f"OUT-{idx}"),
            "product": m.get("model") or m.get("make") or m.get("name", ""),
            "mode": f"{w}x{h}@{hz:.2f}",
            "x": int(rect.get("x", 0)),
            "y": int(rect.get("y", 0)),
            "width": w,
            "height": h,
            "primary": bool(m.get("focused", idx == 0)),
        })
    return mons


def parse_wlr_randr(out):
    mons = []
    cur = None
    for line in out.splitlines():
        if line and not line[0].isspace():
            if cur:
                mons.append(cur)
            parts = line.split(None, 1)
            conn = parts[0]
            prod = parts[1].strip('" ') if len(parts) > 1 else conn
            cur = {
                "connector": conn, "product": prod, "mode": "",
                "x": 0, "y": 0, "width": 1920, "height": 1080, "primary": len(mons) == 0,
            }
        elif cur:
            pm = re.search(r"Position:\s*(-?\d+),(-?\d+)", line)
            if pm:
                cur["x"], cur["y"] = int(pm.group(1)), int(pm.group(2))
            mm = re.search(r"(\d+)x(\d+)\s+px,\s+([\d.]+)\s+Hz.*current", line)
            if mm:
                cur["width"], cur["height"] = int(mm.group(1)), int(mm.group(2))
                cur["mode"] = f"{mm.group(1)}x{mm.group(2)}@{mm.group(3)}"
    if cur:
        mons.append(cur)
    return mons


def parse_xrandr(out):
    mons = []
    for line in out.splitlines():
        m = re.match(r"^(\S+)\s+connected\s+(primary\s+)?(\d+)x(\d+)\+(-?\d+)\+(-?\d+)", line)
        if m:
            conn = m.group(1)
            primary = bool(m.group(2))
            w, h, x, y = int(m.group(3)), int(m.group(4)), int(m.group(5)), int(m.group(6))
            mons.append({
                "connector": conn, "product": conn, "mode": f"{w}x{h}@60",
                "x": x, "y": y, "width": w, "height": h, "primary": primary,
            })
    if mons and not any(m["primary"] for m in mons):
        mons[0]["primary"] = True
    return mons


def get_monitors(backend):
    if backend == "gdctl":
        return parse_gdctl(run_cmd(["gdctl", "show"]))
    if backend == "kscreen-doctor":
        return parse_kscreen(run_cmd(["kscreen-doctor", "-o"]))
    if backend == "hyprctl":
        return parse_hyprctl(run_cmd(["hyprctl", "monitors", "-j"]))
    if backend == "swaymsg":
        return parse_swaymsg(run_cmd(["swaymsg", "-t", "get_outputs"]))
    if backend == "cosmic-randr":
        return parse_wlr_randr(run_cmd(["cosmic-randr", "list"]))
    if backend == "wlr-randr":
        return parse_wlr_randr(run_cmd(["wlr-randr"]))
    if backend == "xrandr":
        return parse_xrandr(run_cmd(["xrandr", "--query"]))
    return []


# ---------------------------------------------------------------------------
# Unified Layout Application (Coords & Presets) across ALL 7 Backends
# ---------------------------------------------------------------------------

def apply_coords(backend, entries, mons):
    if not entries:
        return False
    min_x = min(e["x"] for e in entries)
    min_y = min(e["y"] for e in entries)
    mon_map = {m["connector"]: m for m in mons}

    if backend == "gdctl":
        args = ["gdctl", "set"]
        for e in entries:
            m = mon_map.get(e["conn"], {})
            args += ["-L", "--x", str(e["x"] - min_x), "--y", str(e["y"] - min_y)]
            if m.get("primary"):
                args.append("--primary")
            args += ["-M", e["conn"]]
            if m.get("mode"):
                args += ["--mode", m["mode"]]
        subprocess.Popen(args)
        return True

    if backend == "kscreen-doctor":
        args = ["kscreen-doctor"]
        for e in entries:
            args.append(f"output.{e['conn']}.position.{e['x'] - min_x},{e['y'] - min_y}")
        subprocess.Popen(args)
        return True

    if backend == "hyprctl":
        for e in entries:
            m = mon_map.get(e["conn"], {})
            w, h = m.get("width", 1920), m.get("height", 1080)
            hz = m.get("mode", "60").split("@")[-1] if "@" in m.get("mode", "") else "60"
            subprocess.Popen(["hyprctl", "keyword", "monitor",
                              f"{e['conn']},{w}x{h}@{hz},{e['x'] - min_x}x{e['y'] - min_y},1"])
        return True

    if backend == "swaymsg":
        for e in entries:
            subprocess.Popen(["swaymsg", "output", e["conn"], "pos", str(e["x"] - min_x), str(e["y"] - min_y)])
        return True

    if backend == "wlr-randr":
        args = ["wlr-randr"]
        for e in entries:
            args += ["--output", e["conn"], "--pos", f"{e['x'] - min_x},{e['y'] - min_y}"]
        subprocess.Popen(args)
        return True

    if backend == "cosmic-randr":
        for e in entries:
            subprocess.Popen(["cosmic-randr", "position", e["conn"], str(e["x"] - min_x), str(e["y"] - min_y)])
        return True

    if backend == "xrandr":
        args = ["xrandr"]
        for e in entries:
            m = mon_map.get(e["conn"], {})
            args += ["--output", e["conn"], "--pos", f"{e['x'] - min_x}x{e['y'] - min_y}"]
            if m.get("primary"):
                args.append("--primary")
        subprocess.Popen(args)
        return True

    return False


def apply_preset(backend, preset):
    mons = get_monitors(backend)
    if len(mons) < 2:
        return False
    primary = next((m for m in mons if m.get("primary")), mons[0])
    others = [m for m in mons if m["connector"] != primary["connector"]]
    entries = [{"conn": primary["connector"], "x": 0, "y": 0}]

    def is_16_9(m):
        return (m["width"], m["height"]) in {(1920, 1080), (1280, 720), (1024, 576), (2560, 1440)}

    left_x = 0
    right_x = primary["width"]
    below_y = primary["height"]

    for m in others:
        pos = "right"
        if preset == "pi_left_ipad_below":
            pos = "left" if is_16_9(m) else "below"
        elif preset == "pi_right_ipad_below":
            pos = "right" if is_16_9(m) else "below"
        elif preset == "pi_left_ipad_right":
            pos = "left" if is_16_9(m) else "right"
        elif preset == "all_left":
            pos = "left"
        elif preset == "all_right":
            pos = "right"

        if pos == "left":
            left_x -= m["width"]
            entries.append({"conn": m["connector"], "x": left_x, "y": 0})
        elif pos == "below":
            entries.append({"conn": m["connector"], "x": 0, "y": below_y})
            below_y += m["height"]
        else:
            entries.append({"conn": m["connector"], "x": right_x, "y": 0})
            right_x += m["width"]

    return apply_coords(backend, entries, mons)


def apply_dock(backend, position, slot_index=0, anchor="pc"):
    mons = get_monitors(backend)
    if len(mons) < 2:
        return False
    primary = next((m for m in mons if m.get("primary")), mons[0])
    others = [m for m in mons if m["connector"] != primary["connector"]]
    if not others:
        return False

    idx = min(max(0, int(slot_index)), len(others) - 1)
    target = others[idx]
    ref = others[0] if (anchor == "ipad1" and idx > 0) else primary

    # Start from current positions of all monitors
    pos_map = {m["connector"]: {"conn": m["connector"], "x": m["x"], "y": m["y"]} for m in mons}
    rx, ry, rw, rh = ref["x"], ref["y"], ref["width"], ref["height"]
    tw, th = target["width"], target["height"]

    if position == "left":
        nx, ny = rx - tw, ry
    elif position == "right":
        nx, ny = rx + rw, ry
    elif position == "above":
        nx, ny = rx, ry - th
    elif position == "below":
        nx, ny = rx, ry + rh
    else:
        return False

    pos_map[target["connector"]] = {"conn": target["connector"], "x": nx, "y": ny}
    return apply_coords(backend, list(pos_map.values()), mons)


def main():
    desktop, backend = detect_desktop()
    cmd = sys.argv[1] if len(sys.argv) > 1 else "info"

    if cmd == "info":
        print(json.dumps({"desktop": desktop, "backend": backend, "monitors": get_monitors(backend)}))
    elif cmd == "desktop":
        print(desktop)
    elif cmd == "monitors":
        print(json.dumps(get_monitors(backend)))
    elif cmd == "coords" and len(sys.argv) >= 3:
        mons = get_monitors(backend)
        valid = {m["connector"] for m in mons}
        entries = []
        for tok in sys.argv[2].split(";"):
            if ":" not in tok or "," not in tok:
                continue
            conn, xy = tok.split(":", 1)
            if conn not in valid:
                continue
            xs, ys = xy.split(",", 1)
            entries.append({"conn": conn, "x": int(xs), "y": int(ys)})
        ok = apply_coords(backend, entries, mons)
        sys.exit(0 if ok else 1)
    elif cmd == "preset" and len(sys.argv) >= 3:
        ok = apply_preset(backend, sys.argv[2])
        sys.exit(0 if ok else 1)
    elif cmd == "dock" and len(sys.argv) >= 3:
        pos = sys.argv[2]
        slot = int(sys.argv[3]) if len(sys.argv) >= 4 else 0
        anc = sys.argv[4] if len(sys.argv) >= 5 else "pc"
        ok = apply_dock(backend, pos, slot, anc)
        sys.exit(0 if ok else 1)
    elif cmd == "create-virtual":
        if backend == "hyprctl":
            subprocess.run(["hyprctl", "output", "create", "headless"], check=False)
        elif backend == "swaymsg":
            subprocess.run(["swaymsg", "create_output"], check=False)
    else:
        print(json.dumps({"desktop": desktop, "backend": backend}))


if __name__ == "__main__":
    main()
