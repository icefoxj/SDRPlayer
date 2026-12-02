"""Renders the SP-01 screens with the app's own drawing code and writes the
images in docs/img.

    python tools/previews.py            (needs g++ and Pillow)

Steps: compile tools/preview.cpp with core/src (the synthetic band runs
through the real engine and app, ui.cpp draws), run it into a temporary
folder (one PPM per screen), then build:

    docs/img/screen-<name>.png     every screen, 2x, nearest neighbour
    docs/img/screens.png           all screens on one sheet
    docs/img/hero.png              a CardputerZero mock-up with the dongle, on a light background
    cardputerzero/packaging/sp01_100.png   the launcher icon (alpha from its 4x drawings on black and on white)

The pixels are exactly what the device shows: same code, same RGB565
quantisation.
"""

import glob
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE = os.path.join(ROOT, "core", "src")
OUT = os.path.join(ROOT, "docs", "img")
SCREENS = ["radio-fm", "radio-air", "radio-hf", "entry", "menu", "bands", "memories", "help",
           "scan", "adsb", "adsb-list", "server", "setup", "nodongle", "splash"]


def build_and_run(tmp):
    exe = os.path.join(tmp, "preview.exe" if os.name == "nt" else "preview")
    cxx = os.environ.get("CXX", "g++")
    cmd = [cxx, "-std=c++14", "-O2", "-I" + CORE, os.path.join(ROOT, "tools", "preview.cpp")]
    cmd += sorted(glob.glob(os.path.join(CORE, "*.cpp")))
    cmd += ["-o", exe]
    subprocess.run(cmd, check=True)
    subprocess.run([exe, tmp], check=True)


def load(tmp, name):
    return Image.open(os.path.join(tmp, name + ".ppm")).convert("RGB")


def icon_from(on_black, on_white, size=100):
    """The icon from its drawings on black and on white (at a whole multiple of `size`): averaged down to `size`,
    alpha from the difference between the two, colour from the drawing on black divided by the alpha. Edges and
    45-degree cuts come out smooth, and the code knocked out of the band stays opaque (ET-01's et01 --previews)."""
    b = on_black.resize((size, size), Image.BOX).load()
    w = on_white.resize((size, size), Image.BOX).load()
    out = Image.new("RGBA", (size, size))
    o = out.load()
    for y in range(size):
        for x in range(size):
            pb, pw = b[x, y], w[x, y]
            a = 1.0 - sum(pw[c] - pb[c] for c in range(3)) / (3 * 255.0)
            a = max(0.0, min(1.0, a))
            rgb = tuple(int(max(0.0, min(255.0, pb[c] / a + 0.5))) if a > 0.004 else 0 for c in range(3))
            o[x, y] = rgb + (int(a * 255 + 0.5),)
    return out


def big(img, k):
    return img.resize((img.width * k, img.height * k), Image.NEAREST)


def sheet(images, cols, pad=14, bg=(30, 31, 34)):
    w, h = images[0].size
    rows = (len(images) + cols - 1) // cols
    out = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + pad) + pad), bg)
    for i, im in enumerate(images):
        out.paste(im, (pad + (i % cols) * (w + pad), pad + (i // cols) * (h + pad)))
    return out


def rounded(draw, box, r, fill, outline=None, width=1):
    draw.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def hero(screen):
    """A CardputerZero seen from the front with an RTL-SDR dongle in its USB-A
    port: a drawn mock-up, not a photo. The screen is the real frame."""
    k = 3                                   # screen scale
    sw, sh = screen.width * k, screen.height * k
    bx0, by0 = 470, 90
    bw, bh = sw + 140, sh + 560
    W, H = bx0 + bw + 90, by0 + bh + 90
    img = Image.new("RGB", (W, H), (236, 237, 239))
    d = ImageDraw.Draw(img)
    # Body and its shadow
    shadow = Image.new("L", (W, H), 0)
    sd = ImageDraw.Draw(shadow)
    sd.rounded_rectangle((bx0 + 18, by0 + 30, bx0 + bw + 18, by0 + bh + 30), radius=46, fill=120)
    shadow = shadow.filter(ImageFilter.GaussianBlur(26))
    img.paste((150, 152, 156), (0, 0), shadow)
    rounded(d, (bx0, by0, bx0 + bw, by0 + bh), 46, (52, 55, 60), (32, 34, 38), 3)
    rounded(d, (bx0 + 14, by0 + 14, bx0 + bw - 14, by0 + bh - 14), 36, (64, 67, 73))
    # Screen bezel and the frame
    sx0, sy0 = bx0 + 70, by0 + 70
    rounded(d, (sx0 - 22, sy0 - 22, sx0 + sw + 22, sy0 + sh + 22), 16, (14, 15, 17))
    img.paste(big(screen, k), (sx0, sy0))
    # Keyboard: 4 rows of keys
    ky0 = sy0 + sh + 70
    keys = [12, 12, 11, 10]
    kw, kh, gap = 62, 54, 14
    for r, n in enumerate(keys):
        row_w = n * kw + (n - 1) * gap
        x = bx0 + (bw - row_w) // 2
        y = ky0 + r * (kh + gap)
        for i in range(n):
            rounded(d, (x, y, x + kw, y + kh), 9, (38, 40, 44), (28, 30, 33), 2)
            d.line((x + 10, y + kh - 8, x + kw - 10, y + kh - 8), fill=(50, 53, 58), width=2)
            x += kw + gap
    # The yellow accent strip on the body
    d.rectangle((bx0 + bw - 150, by0 + bh - 50, bx0 + bw - 50, by0 + bh - 40), fill=(255, 204, 0))
    # USB-A port on the left side and the dongle
    py = by0 + 330
    d.rectangle((bx0 - 6, py - 26, bx0 + 4, py + 26), fill=(30, 31, 34))
    dx1 = bx0 - 6
    dx0 = dx1 - 260
    d.rectangle((dx1 - 34, py - 18, dx1, py + 18), fill=(175, 178, 182))          # USB plug
    rounded(d, (dx0, py - 40, dx1 - 30, py + 40), 10, (28, 29, 32))                # body
    rounded(d, (dx0 + 26, py - 40, dx1 - 56, py + 40), 4, (54, 56, 61))
    for i in range(6):
        y = py - 30 + i * 12
        d.line((dx0 + 36, y, dx1 - 66, y), fill=(64, 67, 73), width=2)
    d.rectangle((dx0 - 40, py - 13, dx0, py + 13), fill=(205, 170, 70))           # SMA
    d.rectangle((dx0 - 54, py - 9, dx0 - 40, py + 9), fill=(185, 150, 60))
    # Telescopic antenna, up and to the left
    ax, ay = dx0 - 54, py
    d.line((ax, ay, ax - 90, 70), fill=(120, 123, 128), width=10)
    d.line((ax - 90, 70, ax - 104, 20), fill=(150, 153, 158), width=6)
    d.ellipse((ax - 114, 6, ax - 94, 26), fill=(40, 40, 44))
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="sp01_prev_")
    try:
        build_and_run(tmp)
        shots = []
        for name in SCREENS:
            im = load(tmp, name)
            big(im, 2).save(os.path.join(OUT, f"screen-{name}.png"), optimize=True)
            shots.append(big(im, 2))
        sheet(shots, 3).save(os.path.join(OUT, "screens.png"), optimize=True)
        hero(load(tmp, "radio-fm")).save(os.path.join(OUT, "hero.png"), optimize=True)
        # Launcher icon: alpha from the 4x drawings on black and on white
        icon = icon_from(load(tmp, "icon-black"), load(tmp, "icon-white"))
        icon.save(os.path.join(ROOT, "cardputerzero", "packaging", "sp01_100.png"), optimize=True)
        big(icon, 2).save(os.path.join(OUT, "icon.png"), optimize=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    for f in sorted(os.listdir(OUT)):
        print(f"{os.path.getsize(os.path.join(OUT, f)):>8}  docs/img/{f}")


if __name__ == "__main__":
    sys.exit(main())
