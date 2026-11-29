# Obalí vybrané texty (seznam z i18n_pick.py) voláním T(...). Statická pole na úrovni souboru vynechá,
# ta se překládají až v místě použití.
import os, re, sys
from collections import defaultdict

SRC = os.path.join(os.path.dirname(__file__), '..', 'src')
EXCLUDE = {
    'main.cpp': set(range(81, 88)),
    'settings.cpp': {19, 20, 26, 27, 28, 254, 255, 256, 257, 258, 259},
    'tools.cpp': {58, 556, 846, 847, 848},
}

todo = defaultdict(lambda: defaultdict(list))
for line in open(sys.argv[1], encoding='utf-8'):
    m = re.match(r'([^:]+):(\d+): (.*)$', line.rstrip('\n'))
    if not m:
        continue
    f, n, s = m.group(1), int(m.group(2)), m.group(3)
    if n in EXCLUDE.get(f, set()):
        continue
    todo[f][n].append(s)

for f, lines in todo.items():
    p = os.path.join(SRC, f)
    raw = open(p, 'rb').read().decode('utf-8')
    crlf = '\r\n' in raw
    src = raw.replace('\r\n', '\n').split('\n')
    count = 0
    for n, texts in lines.items():
        ln = src[n - 1]
        for s in set(texts):
            lit = 'L"' + s + '"'
            out, i = [], 0
            while True:
                j = ln.find(lit, i)
                if j < 0:
                    out.append(ln[i:])
                    break
                before = ln[:j]
                if before.endswith('T('):
                    out.append(ln[i:j + len(lit)])
                else:
                    out.append(ln[i:j] + 'T(' + lit + ')')
                    count += 1
                i = j + len(lit)
            ln = ''.join(out)
        src[n - 1] = ln
    text = '\n'.join(src)
    if '#include "i18n.h"' not in text:
        text = re.sub(r'(#include "[^"]+"\n)', lambda m: m.group(1) + '#include "i18n.h"\n', text, count=1)
        assert '#include "i18n.h"' in text, f
    if crlf:
        text = text.replace('\n', '\r\n')
    open(p, 'wb').write(text.encode('utf-8'))
    print(f, count)
