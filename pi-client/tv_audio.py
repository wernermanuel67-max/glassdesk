#!/usr/bin/env python3
"""GlassDesk Pi 3 HDMI TV Audio Receiver.
Connects to GlassDesk /ws-audio (48kHz Stereo S16_LE PCM) and outputs directly to ALSA vc4hdmi.
"""
import socket
import subprocess
import sys
import time

HOST = sys.argv[1] if len(sys.argv) > 1 else "192.168.178.50"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8080
ALSA_DEV = sys.argv[3] if len(sys.argv) > 3 else "plughw:CARD=vc4hdmi,DEV=0"


def recv_exact(sock, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)


def run_once():
    sock = socket.create_connection((HOST, PORT), timeout=5)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    sock.settimeout(None)

    req = (
        f"GET /ws-audio HTTP/1.1\r\n"
        f"Host: {HOST}:{PORT}\r\n"
        f"Upgrade: websocket\r\n"
        f"Connection: Upgrade\r\n"
        f"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        f"Sec-WebSocket-Version: 13\r\n\r\n"
    ).encode()
    sock.sendall(req)

    resp = b""
    while b"\r\n\r\n" not in resp and len(resp) < 4096:
        c = sock.recv(1)
        if not c:
            sock.close()
            return
        resp += c
    if b"101 " not in resp:
        sock.close()
        return

    print(f"[GlassDesk-Audio] Verbunden mit {HOST}:{PORT}/ws-audio -> {ALSA_DEV}", flush=True)
    aplay = subprocess.Popen(
        ["aplay", "-q", "-D", ALSA_DEV, "-f", "S16_LE", "-r", "48000", "-c", "2", "--buffer-time=45000"],
        stdin=subprocess.PIPE,
    )

    try:
        while True:
            hdr = recv_exact(sock, 2)
            if not hdr:
                break
            opcode = hdr[0] & 0x0F
            length = hdr[1] & 0x7F
            if length == 126:
                ext = recv_exact(sock, 2)
                if not ext:
                    break
                length = (ext[0] << 8) | ext[1]
            elif length == 127:
                ext = recv_exact(sock, 8)
                if not ext:
                    break
                length = int.from_bytes(ext, "big")
            payload = recv_exact(sock, length) if length > 0 else b""
            if payload is None:
                break
            if opcode == 0x08:
                break
            if opcode == 0x02 and aplay.stdin:
                aplay.stdin.write(payload)
                aplay.stdin.flush()
    finally:
        try:
            sock.close()
        except Exception:
            pass
        try:
            if aplay.stdin:
                aplay.stdin.close()
            aplay.terminate()
            aplay.wait(timeout=2)
        except Exception:
            pass


def main():
    while True:
        try:
            run_once()
        except Exception as e:
            print(f"[GlassDesk-Audio] Reconnect ({e})", flush=True)
        time.sleep(2)


if __name__ == "__main__":
    main()
