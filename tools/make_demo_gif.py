# Animovaná ukázka pro README: docs/screenshots/demo.gif.
# Snímky vykreslí test/demo-frames.ps1 (build/demo-frames), nástroje bere z docs/screenshots/tools.png.
import pathlib
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / 'build' / 'demo-frames'
OUT = ROOT / 'docs' / 'screenshots' / 'demo.gif'
W = 960
BG = (243, 243, 243)
EDGE = (0, 0, 0, 26)


def framed(im):
    im = im.convert('RGBA')
    ImageDraw.Draw(im).rectangle((0, 0, im.width - 1, im.height - 1), outline=EDGE)
    return im


def window(name):
    return framed(Image.open(SRC / f'{name}.png'))


base = window('light-mode1')
CW, CH = base.size


def canvas(im):
    # Vše na stejné plátno o velikosti hlavního okna, menší obrázky na střed.
    c = Image.new('RGBA', (CW, CH), BG + (255,))
    if im.width > CW or im.height > CH:
        k = min(CW / im.width, CH / im.height)
        im = im.resize((round(im.width * k), round(im.height * k)), Image.LANCZOS)
    c.alpha_composite(im, ((CW - im.width) // 2, (CH - im.height) // 2))
    return c.convert('RGB').resize((W, round(CH * W / CW)), Image.LANCZOS)


tools = canvas(Image.open(ROOT / 'docs' / 'screenshots' / 'tools.png').convert('RGBA'))
F = {n: canvas(window(n)) for n in (
    'light-mode1', 'light-mode0', 'light-mode2', 'light-mode3', 'light-mode4',
    'light-zoom150', 'light-zoom200', 'dark-mode1')}
F['tools'] = tools

seq = [('light-mode1', 1400), ('light-mode0', 500), ('light-mode2', 500), ('light-mode3', 500),
       ('light-mode4', 500), ('light-mode1', 700), ('light-zoom150', 700), ('light-zoom200', 1200),
       ('light-mode1', 600), ('fade', 'dark-mode1'), ('dark-mode1', 1800),
       ('fade', 'tools'), ('tools', 2600), ('fade', 'light-mode1')]

frames, durations = [], []
cur = None
for a, b in seq:
    if a == 'fade':
        for i in range(1, 6):
            frames.append(Image.blend(F[cur], F[b], i / 6))
            durations.append(50)
        cur = b
        continue
    frames.append(F[a])
    durations.append(b)
    cur = a

pal = [f.quantize(colors=128, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE) for f in frames]
pal[0].save(OUT, save_all=True, append_images=pal[1:], duration=durations, loop=0, optimize=True, disposal=1)
print(OUT, frames[0].size, len(frames), 'snímků', sum(durations) / 1000, 's', OUT.stat().st_size, 'B')
