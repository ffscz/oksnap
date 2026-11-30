# Náhled repozitáře pro sdílení odkazu (GitHub Social preview, 1280 x 640): docs/social-preview.png.
# Ikona aplikace, název, krátký popis a hlavní okno (build/shots-raw/main-light.png).
import pathlib
from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / 'docs' / 'social-preview.png'
FONTS = pathlib.Path(r'C:\Windows\Fonts')
W, H = 1280, 640
BG = (243, 243, 243)
INK = (26, 26, 26)
MUTED = (92, 92, 92)

img = Image.new('RGBA', (W, H), BG + (255,))
d = ImageDraw.Draw(img)

ico = Image.open(ROOT / 'res' / 'app.ico')
ico.size = max(ico.ico.sizes())
icon = ico.convert('RGBA').resize((96, 96), Image.LANCZOS)
img.alpha_composite(icon, (72, 150))

bold = ImageFont.truetype(str(FONTS / 'segoeuib.ttf'), 76)
reg = ImageFont.truetype(str(FONTS / 'segoeui.ttf'), 30)
small = ImageFont.truetype(str(FONTS / 'segoeui.ttf'), 24)
d.text((68, 262), 'OKSnap', font=bold, fill=INK)
d.text((72, 370), 'Tiny, fast screen capture', font=reg, fill=INK)
d.text((72, 410), 'for Windows 10 and 11', font=reg, fill=INK)
d.text((72, 478), 'One 600 KB exe, no installer,', font=small, fill=MUTED)
d.text((72, 510), 'no telemetry. Free and open source.', font=small, fill=MUTED)

shot = Image.open(ROOT / 'build' / 'shots-raw' / 'main-light.png').convert('RGBA')
k = 700 / shot.width
shot = shot.resize((700, round(shot.height * k)), Image.LANCZOS)
ImageDraw.Draw(shot).rectangle((0, 0, shot.width - 1, shot.height - 1), outline=(0, 0, 0, 26))
img.alpha_composite(shot, (W - shot.width - 64, (H - shot.height) // 2))

img.convert('RGB').save(OUT, optimize=True)
print(OUT, OUT.stat().st_size, 'B')
