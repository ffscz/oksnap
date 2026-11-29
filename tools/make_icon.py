# Vygeneruje res/app.ico: rohy výřezu a terčík, systémová modrá, vykresleno 4x a zmenšeno.
import sys
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "res" / "app.ico"
BLUE = (0, 103, 192, 255)
SIZES = [16, 20, 24, 32, 40, 48, 64, 256]


def draw(size: int) -> Image.Image:
    k = 4
    s = size * k
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # Podklad: zaoblený čtverec.
    r = s * 0.22
    d.rounded_rectangle([0, 0, s - 1, s - 1], radius=r, fill=BLUE)
    w = max(k, round(s * 0.085))
    m = s * 0.2
    L = s * 0.2
    white = (255, 255, 255, 255)
    for (x, y, dx, dy) in [(m, m, 1, 1), (s - m, m, -1, 1), (m, s - m, 1, -1), (s - m, s - m, -1, -1)]:
        d.line([(x, y + dy * L), (x, y), (x + dx * L, y)], fill=white, width=w, joint="curve")
    c = s / 2
    rr = s * 0.12
    d.ellipse([c - rr, c - rr, c + rr, c + rr], outline=white, width=w)
    return im.resize((size, size), Image.LANCZOS)


def main() -> int:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    imgs = [draw(n) for n in SIZES]
    imgs[-1].save(OUT, format="ICO", sizes=[(n, n) for n in SIZES], append_images=imgs[:-1])
    print(OUT, OUT.stat().st_size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
