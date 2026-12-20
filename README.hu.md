# 🦴 Prehistorik 2 Reboot

[English](README.md) · **Magyar**

A **Prehistorik 2** (Titus, 1993) hű, visszafejtésen alapuló átirata **macOS**-re és **böngészőbe** (WebAssembly), választható **HD megjelenítéssel**, pályaválasztóval és beállításokkal. Alapja a [blues](https://github.com/cyxx/blues) motor.

> ⚠️ **A játék adatfájljai nincsenek benne.** A Prehistorik 2 a Titus Interactive tulajdona. Kell hozzá a saját DOS-os példányod (például a GOG-os kiadás) `*.SQZ` / `*.TRK` fájljai.

## ✨ Funkciók

- **Hű játékmenet**: az időzítések, a szörnyek, az előtér-csempék, a demó és a rejtett billentyűk az eredeti DOS-programot követik.
- **HD módok** (SETTINGS > HD MODE, Macen és böngészőben is): `2X` / `4X` figuránként és csempénként xBR-rel (a 16 pixeles csempék között nincs varrat); `PACK`: saját, MI-vel felskálázott **HD-csomag**, ahol nincs kép, ott xBR 4×. A csomag képe csak akkor jelenik meg, ha pontosan arra illik, amit a játék rajzol. Macen natív Retina felbontás.
- **Új menüpontok**: `3-LEVEL SELECT` (10 pálya, 6 titkos pálya és `CONTINUE`) és `4-SETTINGS`: HD mód, örök élet, teljes képernyő, képszélesség (320 / 400 / 432 széles) és `CONTROLS`.
- **Mentés és folytatás**: minden pálya elején automatikus mentés; a `LEVEL SELECT > CONTINUE` ponttal, életekkel, bunkóval folytatja.
- **Átállítható irányítás**: minden művelethez egy billentyű és egy kontrollergomb; a nyilak, a Space/Return és az Esc a menükben mindig működnek.
- **Pályanéző és -szerkesztő** a böngészőben és a Mac-es appban (`SETTINGS > EDITOR`): minden pálya nagyítással, mozgatással; csempék rajzolása, tárgyak, szörnyek, platformok és a kezdőpont áthelyezése; tulajdonságpanel (mozgástípus, paraméterek, sprite, energia, pontszám, késleltetés, csak szakértő módban, indító zóna), objektumok hozzáadása és törlése, valamint könyvtár az eredeti pályák összes szörnyéről, tárgyáról és platformjáról; a Mac-es appban ugyanez a szerkesztő; limitek: 150 szörny, 2048 bájtos szörnyblokk, 70 tárgy, 16 platform; a játék a szerkesztett pályát tölti be.
- **Mac-es app** és **böngészős** változat.

## 🔧 Fordítás

```sh
brew install sdl2 libmodplug
make          # ./blues
make app      # frissíti a "../Prehistorik 2.app"-ot
make web      # böngészős változat a web/dist mappába (emsdk kell)
```

Részletek, irányítás, tesztelés: [README.md](README.md).

## 📜 Licenc

Lásd [LICENSE](LICENSE) és [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
