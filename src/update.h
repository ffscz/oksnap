// Kontrola nové verze: podepsaný soubor OKSnap.update z GitHub Releases, ověření ECDSA P-256 (CNG).
// Síť jen přes winhttp.dll ze System32, načtený až při kontrole. Nic nestahuje ani nespouští, jen oznámí.
#pragma once
#include "app.h"

// Výsledek kontroly na pozadí dorazí touto zprávou do okna předaného UpdateCheckAsync (bez parametrů).
constexpr UINT WM_APP_UPDATE = WM_APP + 40;

enum class UpdState { None, Checking, UpToDate, Available, NetFailed, Invalid };
struct UpdResult {
    UpdState state = UpdState::None;
    std::wstring version;   // u Available ověřená verze z podepsaného souboru
};

// Spustí kontrolu ve vlákně; když už jedna běží, jen počká na její výsledek (oznámí oběma oknům).
// also: další okno (ruční kontrola z okna O aplikaci registruje i hlavní okno, aby se výsledek uložil
// i po zavření dialogu).
void UpdateCheckAsync(HWND notify, HWND also = nullptr);
UpdResult UpdateLast();
// Vrátí poslední výsledek; když kontrola právě běží, pošle okno WM_APP_UPDATE i jemu.
UpdResult UpdateSubscribe(HWND notify);
// Volat v hlavním vlákně po WM_APP_UPDATE: zapíše výsledek do g_cfg (LastCheck, Latest) a vrátí ho.
UpdResult UpdateApplyResult();
// Je čas na automatickou kontrolu (zapnutá, týden od poslední úspěšné, den od posledního pokusu)?
bool UpdateDue();

// Verze X.Y.Z: čísla 0 až 9999 bez úvodních nul.
bool UpdateParseVersion(const std::wstring& s, int v[3]);
// Je verze novější než tato (APP_VERSION)?
bool UpdateIsNewer(const std::wstring& version);
// Stránka vydání na github.com/ffscz/oksnap, adresa se skládá jen z ověřené verze.
void UpdateOpenRelease(HWND owner, const std::wstring& version);

// Ověří podpis a formát manifestu (bajty souboru OKSnap.update). Bez I/O, kvůli testům.
struct UpdManifest {
    std::wstring version;
    unsigned long long size = 0;
    BYTE sha256[32]{};
    int keyId = 0;
};
bool UpdateVerifyManifest(const std::string& bytes, UpdManifest& m);

// --verify-update <složka>: ověří OKSnap.update (a OKSnap.exe, je-li vedle) ve složce, vypíše výsledek.
// Návratový kód: 0 podpis i exe v pořádku, 1 soubor nejde přečíst, 2 neplatný podpis nebo formát,
// 3 exe neodpovídá, 4 podpis v pořádku, ale OKSnap.exe ve složce není (exe se neověřilo).
int UpdateVerifyCli(const std::wstring& dir);
