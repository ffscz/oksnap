// Zvuky rozhraní: kopírování, vložení, uložení, chyba (vestavěné systémové nebo vlastní .wav).
#pragma once
#include "app.h"

enum class UiSound { Copy, Paste, Save, Error };
void PlayUiSound(UiSound s);   // podle nastavení: vypnuto, vestavěný systémový zvuk, nebo vlastní .wav
// Přehrát podle zadané volby bez ohledu na hlavní vypínač (tlačítko Přehrát v Nastavení).
// mode: 0 žádný, 1 vestavěný, 2 vlastní soubor (chybí-li, zazní vestavěný).
void PreviewUiSound(UiSound s, int mode, const std::wstring& file);
