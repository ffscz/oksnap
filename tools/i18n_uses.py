# Překlad statických polí v místě použití.
import os

SRC = os.path.join(os.path.dirname(__file__), '..', 'src')


def edit(name, pairs):
    p = os.path.join(SRC, name)
    raw = open(p, 'rb').read().decode('utf-8')
    crlf = '\r\n' in raw
    s = raw.replace('\r\n', '\n')
    for a, b, n in pairs:
        c = s.count(a)
        assert c == n, f'{name}: {a!r} nalezeno {c}x, cekano {n}x'
        s = s.replace(a, b)
    if crlf:
        s = s.replace('\n', '\r\n')
    open(p, 'wb').write(s.encode('utf-8'))


edit('main.cpp', [
    ('std::wstring t = kModeNames[i];', 'std::wstring t = T(kModeNames[i]);', 1),
    ('b.text = kModeNames[i];', 'b.text = T(kModeNames[i]);', 1),
    ('std::wstring hint = kModeHints[(int)g_cfg.railMode];', 'std::wstring hint = T(kModeHints[(int)g_cfg.railMode]);', 1),
])
edit('settings.cpp', [
    ('if (it.depth == dpt) return it.label;', 'if (it.depth == dpt) return T(it.label);', 1),
    ('+ kHkNames[j];', '+ T(kHkNames[j]);', 1),
    ('Heading(kPageNames[', 'Heading(T(kPageNames[', 7),
    ('kTransp[std::clamp(d.transparentPick, 0, 5)]', 'T(kTransp[std::clamp(d.transparentPick, 0, 5)])', 1),
    ('CardRow(kHkNames[i], desc', 'CardRow(T(kHkNames[i]), desc', 1),
    ('kThemes[std::clamp(d.themeMode, 0, 2)]', 'T(kThemes[std::clamp(d.themeMode, 0, 2)])', 1),
    ('CardRow(kSoundNames[i], desc', 'CardRow(T(kSoundNames[i]), desc', 1),
    ('b.text = kPageNames[p];', 'b.text = T(kPageNames[p]);', 1),
    ('t.push_back(kDepths[i].label);', 't.push_back(T(kDepths[i].label));', 1),
    ('std::vector<std::wstring> t(std::begin(kTransp), std::end(kTransp));',
     'std::vector<std::wstring> t;\n        for (const wchar_t* s : kTransp) t.push_back(T(s));', 1),
    ('std::vector<std::wstring> t(std::begin(kThemes), std::end(kThemes));',
     'std::vector<std::wstring> t;\n        for (const wchar_t* s : kThemes) t.push_back(T(s));', 1),
])
edit('tools.cpp', [
    ('+ kPickLabels[i],', '+ T(kPickLabels[i]),', 1),
    ('DrawTextIn(dc, fl, P.muted, kPickLabels[i],', 'DrawTextIn(dc, fl, P.muted, T(kPickLabels[i]),', 1),
    ('std::wstring(kInfoLabels[i])', 'std::wstring(T(kInfoLabels[i]))', 1),
    ('DrawTextIn(dc, fl, P.muted, kInfoLabels[i],', 'DrawTextIn(dc, fl, P.muted, T(kInfoLabels[i]),', 1),
    ('kToolClass, kTitle[(int)tool],', 'kToolClass, T(kTitle[(int)tool]),', 1),
])
print('ok')
