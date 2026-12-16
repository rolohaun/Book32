"""Saves what a touch device is showing as an upright 1-bit PNG.

    python tools/screen_snapshot.py <device address> <out.png>

Reads the firmware's test hook GET /api/screen.pbm: the display's canvas, as
drawn (not a photo: a press's flash or ghosting on the panel is not in it).
Needs no extra modules.
"""
import struct
import sys
import urllib.request
import zlib


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    host, out = sys.argv[1], sys.argv[2]
    reply = urllib.request.urlopen(f"http://{host}/api/screen.pbm", timeout=20)
    rotation = int(reply.headers.get("X-Rotation", "0"))
    magic, size, bits = reply.read().split(b"\n", 2)
    if magic != b"P4":
        sys.exit(f"not a PBM image: {magic!r}")
    raw_w, raw_h = map(int, size.split())
    pitch = (raw_w + 7) // 8
    # The canvas is unrotated; the page is turned `rotation` quarter turns (Adafruit GFX).
    w, h = (raw_h, raw_w) if rotation & 1 else (raw_w, raw_h)
    rows = []
    for y in range(h):
        row = bytearray((w + 7) // 8)
        for x in range(w):
            if rotation == 0:
                nx, ny = x, y
            elif rotation == 1:
                nx, ny = raw_w - 1 - y, x
            elif rotation == 2:
                nx, ny = raw_w - 1 - x, raw_h - 1 - y
            else:
                nx, ny = y, raw_h - 1 - x
            # 1 = white in the canvas and in a 1-bit grayscale PNG alike.
            if bits[ny * pitch + (nx >> 3)] & (0x80 >> (nx & 7)):
                row[x >> 3] |= 0x80 >> (x & 7)
        rows.append(b"\x00" + bytes(row))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(out, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 1, 0, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
    print(f"{out}: {w}x{h}, rotation {rotation}")


if __name__ == "__main__":
    main()
