// Okno Nastavení: karty Obecné, Zachycení, Ukládání a tisk, Pevné velikosti, Klávesové zkratky, Vzhled, Zvuky.
#pragma once
#include "app.h"

// Modální okno Nastavení. page = úvodní karta (0 = první). onApply se volá po OK i Použít,
// hlavní okno v něm znovu zaregistruje zkratky, přepne motiv a překreslí se.
// Pořadí karet: 0 Obecné, 1 Zachycení, 2 Ukládání a tisk, 3 Pevné velikosti, 4 Klávesové zkratky, 5 Vzhled, 6 Zvuky.
void ShowSettings(HWND owner, int page, void (*onApply)());
