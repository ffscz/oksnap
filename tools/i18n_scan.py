# Vypíše textové literály L"..." ze zdrojů, které vypadají jako text pro uživatele.
import re, sys, os

SRC = os.path.join(os.path.dirname(__file__), '..', 'src')
LIT = re.compile(r'L"((?:[^"\\]|\\.)*)"')
CZ = re.compile(r'[áčďéěíňóřšťúůýžÁČĎÉĚÍŇÓŘŠŤÚŮÝŽ]')


def looks_ui(s):
    if not re.search(r'[A-Za-zÀ-ž]', s):
        return False
    if CZ.search(s):
        return True
    if ' ' in s.strip():
        return True
    # jedno slovo bez diakritiky: identifikátory (CamelCase, klíče INI, třídy) vynechat
    if re.fullmatch(r'[A-Za-z0-9_.\\:%-]+', s):
        return s[:1].isupper() and s[1:].islower() and len(s) > 2 and s not in IGNORE
    return True


IGNORE = set()


def main():
    files = sys.argv[1:] or sorted(f for f in os.listdir(SRC) if f.endswith(('.cpp', '.h')))
    total = 0
    for f in files:
        lines = open(os.path.join(SRC, f), encoding='utf-8').read().split('\n')
        for i, line in enumerate(lines, 1):
            st = line.strip()
            if st.startswith('//'):
                continue
            for m in LIT.finditer(line):
                s = m.group(1)
                if looks_ui(s):
                    total += 1
                    print(f'{f}:{i}: {s}')
    print('celkem', total, file=sys.stderr)


main()
