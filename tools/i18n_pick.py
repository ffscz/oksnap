# Ze skenu vybere texty pro uživatele (vynechá klíče INI, ikony, písma, masky, čisté formáty).
import re, sys

ASCII_KEYS = set('''Frame Type Print Copies Orientation Position Size Scale Smooth Header Footer Cursor Ruler Loupe
Picker Color Recent Length Vertical Zoom Grid Follow Arrow Wait Crosshair Hand Help Explorer Consolas Delphi Handle
Fixed Area Window Desktop Last Copy Paste Save Error General Capture'''.split())
SKIP_RE = [
    r'^[prcR]:', r'^/grctlext', r'^\*\.', r'^\*\.png', r'Segoe UI', r'Cascadia', r'Control Panel',
    r'^OKSnap:? ?$', r'^(Ctrl|Alt|Shift)\+$', r'^F%u$', r'^#%02X', r'^\$00%02X', r'^%0\*d$',
    r'^%d %%$', r'^%d × %d( px)?$', r'^%ld × %ld px$', r'^%d px$', r'^%d ms$', r'^24 bit$', r'^×$', r'^ %dx%d$',
    r'^%d, %d, %d$', r'^%d°', r'^X %d,? +Y %d$', r'^TID %lu$', r'^%s, PID %lu$', r'^0x%08lX \($', r'^%d \(0x%X\)$',
    r'^RGB %d, %d, %d$', r'^\d+x\d+,', r'^yyyy-mm-dd', r'^snimek-\{', r'^\{.*\}$', r'^/select', r'^\\" --hidden',
    r'^\\\\', r'^ ?(vyska|sirka|mimo plochu)', r'^ vyska pisma', r'^RGB$|^HSL$|^HTML$', r'^OKSnap$',
]
SKIP_FILES = {'ui.cpp:368', 'ui.cpp:369', 'ui.cpp:373', 'ui.cpp:376', 'ui.cpp:382'}

keep = []
for line in open(sys.argv[1], encoding='utf-8'):
    line = line.rstrip('\n')
    m = re.match(r'([^:]+):(\d+): (.*)$', line)
    if not m:
        continue
    f, n, s = m.group(1), int(m.group(2)), m.group(3)
    if f == 'app.h' or f'{f}:{n}' in SKIP_FILES:
        continue
    if s in ASCII_KEYS or any(re.search(p, s) for p in SKIP_RE):
        continue
    keep.append((f, n, s))
with open(sys.argv[2], 'w', encoding='utf-8') as o:
    for f, n, s in keep:
        o.write(f'{f}:{n}: {s}\n')
print(len(keep), 'textu,', len({s for _, _, s in keep}), 'unikatnich')
