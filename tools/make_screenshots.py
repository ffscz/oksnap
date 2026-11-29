# Obrázky pro README z build/shots-raw (pořídí je test/screenshots.ps1) do docs/screenshots.
# Bez ozdob: okna jen s jemným 1px okrajem, nástroje vedle sebe na neutrálním pozadí.
import pathlib
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
RAW = ROOT / 'build' / 'shots-raw'
OUT = ROOT / 'docs' / 'screenshots'
OUT.mkdir(parents=True, exist_ok=True)
EDGE = (0, 0, 0, 26)   # černá 10 %


def framed(im):
    im = im.convert('RGBA')
    d = ImageDraw.Draw(im)
    d.rectangle((0, 0, im.width - 1, im.height - 1), outline=EDGE)
    return im


def save(im, name):
    im.convert('RGB').save(OUT / name, optimize=True)
    print(name, im.size, (OUT / name).stat().st_size, 'B')


for name in ('main-light', 'main-dark', 'settings-4'):  # about ukazuje cestu k nastavení, nepublikovat
    src = RAW / f'{name}.png'
    out = {'settings-4': 'settings-shortcuts.png'}.get(name, f'{name}.png')
    save(framed(Image.open(src)), out)

# Nástroje vedle sebe, zarovnané nahoru.
tools = [framed(Image.open(RAW / f'tool-{t}.png')) for t in ('loupe', 'picker', 'wininfo')]
gap, pad = 24, 24
w = sum(t.width for t in tools) + gap * (len(tools) - 1) + 2 * pad
h = max(t.height for t in tools) + 2 * pad
sheet = Image.new('RGBA', (w, h), (243, 243, 243, 255))
x = pad
for t in tools:
    sheet.alpha_composite(t, (x, pad))
    x += t.width + gap
save(sheet, 'tools.png')
