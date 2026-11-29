# Volba jazyka: konfigurace, Nastavení (Obecné), start a restart aplikace.
import os

SRC = os.path.join(os.path.dirname(__file__), '..', 'src')


def edit(name, pairs):
    p = os.path.join(SRC, name)
    raw = open(p, 'rb').read().decode('utf-8')
    crlf = '\r\n' in raw
    s = raw.replace('\r\n', '\n')
    for a, b in pairs:
        assert s.count(a) == 1, f'{name}: {a[:70]!r} nalezeno {s.count(a)}x'
        s = s.replace(a, b)
    if crlf:
        s = s.replace('\n', '\r\n')
    open(p, 'wb').write(s.encode('utf-8'))


edit('settings.cpp', [
    ('    ID_SIZE_ADD, ID_SIZE_RESET, ID_WARNHK, ID_THEME,',
     '    ID_SIZE_ADD, ID_SIZE_RESET, ID_WARNHK, ID_LANG, ID_THEME,'),
    ('''    Heading(T(kPageNames[PGeneral]));
    CardRow(T(L"Spouštět s Windows"), L"");''',
     '''    Heading(T(kPageNames[PGeneral]));
    CardRow(T(L"Jazyk (Language)"), T(L"Změna se projeví po restartu aplikace"));
    Drop(ID_LANG, LangText(d.langMode), S(180));
    CardRow(T(L"Spouštět s Windows"), L"");'''),
    ('''const wchar_t* kThemes[] = {''',
     '''// Názvy jazyků se nepřekládají (každý ve svém jazyce), jen volba „podle Windows“.
std::wstring LangText(int m) { return m == 1 ? L"Čeština" : m == 2 ? L"English" : T(L"Podle Windows"); }
const wchar_t* kThemes[] = {'''),
    ('''    case ID_THEME: {
        std::vector<std::wstring> t;''',
     '''    case ID_LANG: {
        int r = PopupChoice(id, { LangText(0), LangText(1), LangText(2) }, d.langMode);
        if (r >= 0) d.langMode = r;
        break;
    }
    case ID_THEME: {
        std::vector<std::wstring> t;'''),
    ('''    n.firstRunDone = g_cfg.firstRunDone;
    g_cfg = n;''',
     '''    n.firstRunDone = g_cfg.firstRunDone;
    bool langChanged = n.langMode != g_cfg.langMode;
    g_cfg = n;'''),
    ('''    if (g->onApply) g->onApply();
    Retheme();''',
     '''    if (g->onApply) g->onApply();
    if (langChanged) {
        // Text v cílovém jazyce: uživatel si právě vybral jazyk, kterému rozumí.
        Lang to = g_cfg.langMode == 1 ? Lang::Cs : g_cfg.langMode == 2 ? Lang::En : LangSystem();
        bool en = to == Lang::En;
        g_restartRequested = MessageBoxW(g->top,
            en ? L"The language changes after the app restarts. Restart now?" : L"Jazyk se změní po restartu aplikace. Restartovat teď?",
            APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES;
        if (g_restartRequested) PostMessageW(g->top, WM_CLOSE, 0, 0);
    }
    Retheme();'''),
])

edit('main.cpp', [
    ('''    ConfigLoad();
    ImageInit();
''',
     '''    ConfigLoad();
    LangSet(g_cfg.langMode == 1 ? Lang::Cs : g_cfg.langMode == 2 ? Lang::En : LangSystem());
    ImageInit();
'''),
    ('''        else if (!lstrcmpiW(argv[i], L"--instance") && i + 1 < argc) instanceName = argv[++i];   // jen pro testy vedle běžící kopie
''',
     '''        else if (!lstrcmpiW(argv[i], L"--instance") && i + 1 < argc) instanceName = argv[++i];   // jen pro testy vedle běžící kopie
        else if (!lstrcmpiW(argv[i], L"--lang") && i + 1 < argc) { ++i; LangSet(!lstrcmpiW(argv[i], L"en") ? Lang::En : Lang::Cs); }
        else if (!lstrcmpiW(argv[i], L"--restart")) restarted = true;
'''),
    ('''    std::wstring renderOut, renderImage, instanceName;
''',
     '''    std::wstring renderOut, renderImage, instanceName;
    bool restarted = false;
'''),
    ('''        mutex = CreateMutexW(nullptr, TRUE, (L"Local\\\\OKSnapSingleInstance" + instanceName).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS) {''',
     '''        std::wstring mutexName = L"Local\\\\OKSnapSingleInstance" + instanceName;
        mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
        // Po restartu (změna jazyka) může předchozí proces ještě chvíli doběhnout.
        for (int i = 0; restarted && GetLastError() == ERROR_ALREADY_EXISTS && i < 50; ++i) {
            CloseHandle(mutex);
            Sleep(100);
            mutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {'''),
    ('''    if (mutex) CloseHandle(mutex);
''',
     '''    if (mutex) CloseHandle(mutex);
    if (g_restartRequested) {
        // Nový proces se stejnými parametry (kromě starého --restart), jazyk si načte z nastavení.
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = L"\\"" + std::wstring(exe) + L"\\" --restart";
        if (!instanceName.empty()) cmd += L" --instance \\"" + instanceName + L"\\"";
        STARTUPINFOW si{ sizeof si };
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
'''),
    ('''    case ID_SETTINGS:
        ShowSettings(g_main, 0, OnSettingsApplied);
        Layout();
        InvalidateAll();
        break;''',
     '''    case ID_SETTINGS:
        ShowSettings(g_main, 0, OnSettingsApplied);
        if (g_restartRequested) { DestroyWindow(g_main); break; }   // změna jazyka
        Layout();
        InvalidateAll();
        break;'''),
])
print('ok')
