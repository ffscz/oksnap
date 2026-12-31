# OKSnap

**Malý a rychlý program na snímky obrazovky pro Windows&nbsp;10 a&nbsp;11.** Jeden soubor do 700&nbsp;KB, bez instalace, bez dalších knihoven a&nbsp;bez telemetrie.
Zachytí pevný obdélník, libovolnou oblast, okno, nabídku nebo celou plochu a&nbsp;snímek pak upravíte, uložíte, zkopírujete nebo vytisknete.
Navíc má pravítko, lupu, kapátko barev a&nbsp;informace o&nbsp;okně.

[English](README.md)

![OKSnap: režimy zachycení, přiblížení, tmavý motiv a nástroje](docs/screenshots/demo.gif)

## Proč OKSnap

OKSnap je inspirovaný programem [MWSnap&nbsp;3](https://github.com/MiDevel/MWSnap) od Mirka Wójtowicze.
Dvě desetiletí byl MWSnap mým oblíbeným nástrojem na snímky obrazovky, ale už nestačil dnešním požadavkům:
modernímu vzhledu, obrazovkám s&nbsp;vysokým rozlišením (DPI) a&nbsp;více monitorům s&nbsp;různým měřítkem.
OKSnap je napsaný znovu od nuly v&nbsp;C++ a&nbsp;zachovává to, co byla na MWSnap nejlepší: je malý, rychlý a&nbsp;každý snímek je na jednu zkratku.
Kdo používal MWSnap, bude jako doma, výchozí zkratky jsou stejné.

## Stažení

Stáhněte `OKSnap.exe` v&nbsp;části [Releases](https://github.com/ffscz/oksnap/releases), uložte ho kamkoli a&nbsp;spusťte.

Nebo ho nainstalujte přes [Scoop](https://scoop.sh):

```
scoop bucket add oksnap https://github.com/ffscz/oksnap
scoop install oksnap
```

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
| Soubory | exe 417&nbsp;KB ve složce s&nbsp;32&nbsp;soubory | jeden exe do 700&nbsp;KB |
| Vlastní paměť | 4,3&nbsp;MB | 3,0&nbsp;MB |
| Objekty GDI / USER | 146 / 148 | 42 / 21 |
| Start | asi 750&nbsp;ms | asi 100&nbsp;ms |
| Procesor v&nbsp;klidu | 0 | 0 |
| Architektura | 32&nbsp;bitů, bez podpory DPI | 64&nbsp;bitů, Per-Monitor DPI v2 |

## Soukromí

OKSnap neposílá žádnou telemetrii ani statistiky.
Jediný přístup k&nbsp;síti je volitelná kontrola nových verzí a&nbsp;do zapnutí je vypnutá.
OKSnap se na ni jednou zeptá a&nbsp;změnit to jde v&nbsp;Nastavení, Obecné, **Upozorňovat na nové&nbsp;verze**.

Když je kontrola zapnutá, OKSnap jednou týdně stáhne z&nbsp;GitHub Releases malý podepsaný soubor `OKSnap.update` a&nbsp;ověří jeho&nbsp;podpis.
GitHub vidí vaši IP adresu a&nbsp;čas dotazu a&nbsp;dotaz se započítá do veřejného počtu stažení toho&nbsp;souboru.
Nic dalšího se neodesílá: žádné cookies ani identifikátor, User-Agent je jen&nbsp;`OKSnap`.
Při automatickém zjišťování proxy může Windows hledat nastavení proxy i&nbsp;v&nbsp;místní&nbsp;síti.
OKSnap jen upozorní na novou verzi, sám nikdy žádný program nestahuje ani&nbsp;neinstaluje.
Tlačítko **Zkontrolovat** v&nbsp;okně O&nbsp;aplikaci zkontroluje jednou, i&nbsp;když je týdenní kontrola&nbsp;vypnutá.
Novou verzi OKSnap oznámí, jen když platí podpis vlastním klíčem autora, který není uložený na&nbsp;GitHubu.
Jak ověřit stažený soubor, popisuje [SECURITY.md](SECURITY.md).

Zapisuje jen soubory, které uložíte, soubor nastavení `%APPDATA%\OKSnap\oksnap.ini` a&nbsp;při otevření nápovědy její stránku do&nbsp;`%TEMP%\OKSnap`.
Když zapnete spouštění s&nbsp;Windows, přidá jednu položku mezi programy po spuštění vašeho&nbsp;účtu.
Pro přenosné použití zkopírujte soubor nastavení vedle&nbsp;exe.
Přenosný soubor stažený z&nbsp;internetu se nepoužije, dokud ho&nbsp;neodblokujete,
a&nbsp;před ukládáním do síťové složky, kterou jste na tom počítači sami nenastavili, se OKSnap&nbsp;zeptá.
Program nepředává žádné informace jiným systémům v&nbsp;síti, pokud o&nbsp;to výslovně nepožádá uživatel nebo ten, kdo ho instaluje či&nbsp;provozuje.

## První spuštění

Dokud exe nemá digitální podpis a&nbsp;pověst, může Windows SmartScreen ukázat „Systém Windows ochránil váš počítač“.
Klikněte na **Další informace** a&nbsp;pak na **Přesto spustit**.

## Zapojte se

Dotazy a&nbsp;nápady pište do [Discussions](https://github.com/ffscz/oksnap/discussions), chyby hlaste v&nbsp;[Issues](https://github.com/ffscz/oksnap/issues).
Návod pro přispěvatele je v&nbsp;angličtině&nbsp;v&nbsp;[CONTRIBUTING.md](CONTRIBUTING.md).

## Poděkování

Děkuji Mirku Wójtowiczovi za [MWSnap](https://github.com/MiDevel/MWSnap), který byl pro OKSnap inspirací.
OKSnap je samostatný program napsaný od nuly, s&nbsp;MWSnap ani jeho autorem nijak nesouvisí.
Z&nbsp;MWSnap nepřevzal žádný kód, grafiku ani texty.

## Licence

[GNU General Public License v3.0 nebo novější](LICENSE).
