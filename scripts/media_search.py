#!/usr/bin/env python3
"""In-app track search for Manu Second Screen.
Uses official Spotify Web API if ~/.config/manu-second-screen/spotify.env is configured
(SPOTIFY_CLIENT_ID + SPOTIFY_CLIENT_SECRET), otherwise falls back to yt-dlp YouTube search.
Returns a JSON array of {title, artist, album, art, uri, source}.
"""
import base64
import json
import os
import subprocess
import sys
import urllib.parse
import urllib.request


def load_spotify_creds():
    cfg_dir = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    env_path = os.path.join(cfg_dir, "manu-second-screen", "spotify.env")
    creds = {}
    if os.path.isfile(env_path):
        with open(env_path, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith("#") or "=" not in line:
                    continue
                k, v = line.split("=", 1)
                creds[k.strip()] = v.strip().strip('"').strip("'")
    cid = creds.get("SPOTIFY_CLIENT_ID", "")
    sec = creds.get("SPOTIFY_CLIENT_SECRET", "")
    return (cid, sec) if (cid and sec) else (None, None)


def search_spotify(query, client_id, client_secret):
    auth = base64.b64encode(f"{client_id}:{client_secret}".encode()).decode()
    req = urllib.request.Request(
        "https://accounts.spotify.com/api/token",
        data=b"grant_type=client_credentials",
        headers={
            "Authorization": f"Basic {auth}",
            "Content-Type": "application/x-www-form-urlencoded",
        },
    )
    with urllib.request.urlopen(req, timeout=6) as r:
        token = json.loads(r.read())["access_token"]

    q = urllib.parse.quote(query)
    sreq = urllib.request.Request(
        f"https://api.spotify.com/v1/search?q={q}&type=track&limit=8",
        headers={"Authorization": f"Bearer {token}"},
    )
    with urllib.request.urlopen(sreq, timeout=6) as r:
        data = json.loads(r.read())

    items = []
    for t in data.get("tracks", {}).get("items", []):
        images = t.get("album", {}).get("images", [])
        art = images[1]["url"] if len(images) > 1 else (images[0]["url"] if images else "")
        artists = ", ".join(a.get("name", "") for a in t.get("artists", []))
        items.append({
            "title": t.get("name", ""),
            "artist": artists,
            "album": t.get("album", {}).get("name", ""),
            "art": art,
            "uri": t.get("uri", ""),
            "source": "spotify",
        })
    return items


def search_ytdlp(query):
    ytdlp = os.path.expanduser("~/.local/bin/yt-dlp")
    if not os.path.isfile(ytdlp):
        ytdlp = "yt-dlp"
    proc = subprocess.run(
        [ytdlp, "--flat-playlist", "--dump-single-json", "--no-warnings", f"ytsearch6:{query}"],
        capture_output=True,
        text=True,
        timeout=12,
    )
    if proc.returncode != 0 or not proc.stdout.strip():
        return []
    data = json.loads(proc.stdout)
    items = []
    for e in data.get("entries", [])[:6]:
        vid = e.get("id", "")
        if not vid:
            continue
        thumbs = e.get("thumbnails") or []
        art = thumbs[-1]["url"] if thumbs else f"https://i.ytimg.com/vi/{vid}/hqdefault.jpg"
        items.append({
            "title": e.get("title", ""),
            "artist": e.get("channel") or e.get("uploader") or "YouTube",
            "album": "",
            "art": art,
            "uri": f"https://www.youtube.com/watch?v={vid}",
            "source": "youtube",
        })
    return items


def main():
    if len(sys.argv) < 2 or not sys.argv[1].strip():
        print("[]")
        return
    query = sys.argv[1].strip()
    cid, sec = load_spotify_creds()
    if cid and sec:
        try:
            print(json.dumps(search_spotify(query, cid, sec)))
            return
        except Exception:
            pass
    try:
        print(json.dumps(search_ytdlp(query)))
    except Exception:
        print("[]")


if __name__ == "__main__":
    main()
