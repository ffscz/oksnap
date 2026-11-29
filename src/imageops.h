// Úpravy obrázku (překlopení, otočení, rámeček, kurzor) a tisk.
#pragma once
#include "app.h"

void FlipHorizontal(Shot& s);
void FlipVertical(Shot& s);
void RotateLeft(Shot& s);
void RotateRight(Shot& s);
// Modální dialogy s náhledem; vrací true, když uživatel úpravu použil (s je pak změněný).
bool FrameDialog(HWND owner, Shot& s);
bool CursorDialog(HWND owner, Shot& s);
// Tisk. showDialog=false pro automatický tisk po zachycení (výchozí tiskárna, uložené volby).
bool PrintShot(HWND owner, const Shot& s, bool showDialog);
// Volitelné: název souboru pro proměnnou {soubor} v záhlaví a zápatí tisku.
// Bez nastavení se vezme z titulku hlavního okna (text před " - "), jinak „bez názvu“.
void SetPrintFileName(const std::wstring& name);
// Okno O aplikaci (verze, systém, soubor nastavení, kopírování údajů).
void AboutDialog(HWND owner);
