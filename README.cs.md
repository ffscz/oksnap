# OKSnap

**Malý a rychlý program na snímky obrazovky pro Windows&nbsp;10 a&nbsp;11.** Jeden soubor o velikosti 600&nbsp;KB, bez instalace, bez dalších knihoven a&nbsp;bez přístupu na internet.
Zachytí pevný obdélník, libovolnou oblast, okno, nabídku nebo celou plochu a&nbsp;snímek pak upravíte, uložíte, zkopírujete nebo vytisknete.
Navíc má pravítko, lupu, kapátko barev a&nbsp;informace o&nbsp;okně.

[English](README.md)

![Hlavní okno OKSnap](docs/screenshots/main-light.png)

## Proč OKSnap

OKSnap je inspirovaný programem [MWSnap&nbsp;3](https://github.com/MiDevel/MWSnap) od Mirka Wójtowicze.
Dvě desetiletí byl MWSnap mým oblíbeným nástrojem na snímky obrazovky, ale už nestačil dnešním požadavkům:
modernímu vzhledu, obrazovkám s&nbsp;vysokým rozlišením (DPI) a&nbsp;více monitorům s&nbsp;různým měřítkem.
OKSnap je napsaný znovu od nuly v&nbsp;C++ a&nbsp;zachovává to, co byla na MWSnap nejlepší: je malý, rychlý a&nbsp;každý snímek je na jednu zkratku.
Kdo používal MWSnap, bude jako doma, výchozí zkratky jsou stejné.

## Stažení

Stáhněte `OKSnap.exe` v&nbsp;části [Releases](https://github.com/ffscz/oksnap/releases), uložte ho kamkoli a&nbsp;spusťte.

Požadavky: Windows&nbsp;11 nebo Windows&nbsp;10 od verze 1703, 64bitové.

## Co umí

- **Zachycení:** pět režimů s&nbsp;globálními zkratkami (pevný obdélník s&nbsp;uloženými velikostmi, libovolná oblast, okno nebo nabídka, s&nbsp;Ctrl jednotlivý ovládací prvek, celá plocha, opakovat poslední). Obrazovka se při zachycení zmrazí, takže otevřené nabídky nezmizí. Všechny monitory, výběr na pixel s&nbsp;lupou u&nbsp;kurzoru, zpoždění 3, 5 nebo 10&nbsp;sekund.
- **Úpravy:** překlopit, otočit, rámeček (jednoduchý, stínovaný, tlačítko), vložení ukazatele myši (21&nbsp;typů), zpět a&nbsp;znovu, přiblížení 10 až 2000&nbsp;%.
- **Ukládání, schránka, tisk:** PNG, JPEG, BMP, GIF a&nbsp;TIFF s&nbsp;barevnou hloubkou 1 až 32&nbsp;bitů, automatické ukládání se vzorem názvu, číslováním a&nbsp;datem. Kopírování jako bitmapa i&nbsp;PNG, snímky se neukládají do historie schránky (Win+V) ani do cloudu. Tisk s&nbsp;náhledem, záhlavím a&nbsp;zápatím.
- **Nástroje:** pravítko, lupa 200 až 1600&nbsp;%, kapátko (RGB, HSL, HTML, Delphi, systémové barvy), informace o&nbsp;okně.
- **Všude:** světlý a&nbsp;tmavý motiv podle Windows, čeština a&nbsp;angličtina, úplná nápověda na F1, ikona v&nbsp;oznamovací oblasti.

![Lupa, kapátko a informace o okně](docs/screenshots/tools.png)

## Úsporný

Měřeno na stejném počítači v&nbsp;klidu po spuštění:

| | MWSnap&nbsp;3 | OKSnap |
|---|---|---|
| Soubory | exe 417&nbsp;KB ve složce s&nbsp;32&nbsp;soubory | jeden exe 585&nbsp;KB |
| Vlastní paměť | 4,3&nbsp;MB | 3,0&nbsp;MB |
| Objekty GDI / USER | 146 / 148 | 42 / 21 |
| Start | asi 750&nbsp;ms | asi 100&nbsp;ms |
| Procesor v&nbsp;klidu | 0 | 0 |
| Architektura | 32&nbsp;bitů, bez podpory DPI | 64&nbsp;bitů, Per-Monitor DPI v2 |

## Soukromí

OKSnap nikdy nekomunikuje po síti: žádná telemetrie, statistiky ani kontrola aktualizací.
Zapisuje jen soubory, které uložíte, a&nbsp;soubor nastavení `%APPDATA%\OKSnap\oksnap.ini`.
Pro přenosné použití ho zkopírujte vedle exe.
Program nepředává žádné informace jiným systémům v&nbsp;síti, pokud o&nbsp;to výslovně nepožádá uživatel nebo ten, kdo ho instaluje či&nbsp;provozuje.

## První spuštění

Dokud exe nemá digitální podpis a&nbsp;pověst, může Windows SmartScreen ukázat „Systém Windows ochránil váš počítač“.
Klikněte na **Další informace** a&nbsp;pak na **Přesto spustit**.

## Zásady podepisování kódu (Code signing policy)

Bezplatné podepisování kódu poskytuje [SignPath.io](https://about.signpath.io/), certifikát vydává [SignPath&nbsp;Foundation](https://signpath.org/).

Vydávané soubory sestavuje z&nbsp;tohoto repozitáře [GitHub Actions](.github/workflows/build.yml) na serverech GitHubu a&nbsp;podepisují se až po ručním schválení každého vydání.

Role v&nbsp;týmu:
- Autoři a&nbsp;revize změn: [ffscz](https://github.com/ffscz)
- Schvalování podpisu: [ffscz](https://github.com/ffscz)

Změny od dalších přispěvatelů se slučují až po kontrole autorem.
Všichni členové týmu používají vícefázové ověření na GitHubu i&nbsp;v&nbsp;SignPath.

## Poděkování

Děkuji Mirku Wójtowiczovi za [MWSnap](https://github.com/MiDevel/MWSnap), který byl pro OKSnap inspirací.
OKSnap je samostatný program napsaný od nuly, s&nbsp;MWSnap ani jeho autorem nijak nesouvisí.
Z&nbsp;MWSnap nepřevzal žádný kód, grafiku ani texty.

## Licence

[GNU General Public License v3.0 nebo novější](LICENSE).
