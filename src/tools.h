// Nástroje: pravítko, lupa, kapátko barev a informace o okně (samostatná malá okna nahoře).
#pragma once
#include "app.h"
void ToolsInit(HINSTANCE inst);   // registrace tříd oken, jednou po startu
void ToolShow(Tool t);            // otevře nástroj (když je otevřený, přenese ho dopředu); Tool je v app.h
void ToolsThemeChanged();         // po přepnutí světlý/tmavý motiv: překreslit, UiApplyWindowTheme
void ToolsCloseAll();             // při ukončení aplikace
void ToolsSetCaptureWindow(void (*fn)(HWND));   // Informace o okně: tlačítko Zachytit toto okno
