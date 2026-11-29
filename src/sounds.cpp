#include "sounds.h"
#include <mmsystem.h>

namespace {
// Systémové zvuky (aliasy z Ovládacích panelů, Zvuky). SND_NODEFAULT: když alias chybí, je ticho.
const wchar_t* kAlias[kSoundCount] = { L"SystemAsterisk", L"SystemNotification", L"SystemDefault", L"SystemHand" };
}

void PreviewUiSound(UiSound s, int mode, const std::wstring& file) {
    int i = (int)s;
    if (i < 0 || i >= kSoundCount || mode == 0) return;
    if (mode == 2 && !file.empty() && GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES &&
        PlaySoundW(file.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT))
        return;
    PlaySoundW(kAlias[i], nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
}

void PlayUiSound(UiSound s) {
    int i = (int)s;
    if (!g_cfg.soundsOn || i < 0 || i >= kSoundCount) return;
    PreviewUiSound(s, g_cfg.soundMode[i], g_cfg.soundFile[i]);
}
