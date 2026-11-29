// Jazyk rozhraní: čeština (výchozí ve zdrojích) a angličtina. Texty v kódu jsou česky, T() vrátí překlad.
#pragma once

enum class Lang { Cs = 0, En = 1 };

// Nastaví jazyk; volá se jednou při startu po načtení nastavení. Změna se projeví po restartu.
void LangSet(Lang l);
Lang LangGet();
// Jazyk podle Windows: čeština a slovenština = Cs, jinak En.
Lang LangSystem();
// Překlad českého textu. Bez překladu vrátí původní text (a při OKSNAP_I18NCHECK ho zapíše do logu).
const wchar_t* T(const wchar_t* cs);
