# 🦴 Prehistorik 2 Reboot

[English](README.md) · **Magyar**

A **Prehistorik 2** (Titus, 1993) hű, visszafejtésen alapuló átirata **macOS**-re és **böngészőbe** (WebAssembly), választható **HD megjelenítéssel**, pályaválasztóval és beállításokkal. Alapja a [blues](https://github.com/cyxx/blues) motor.

> ⚠️ **A játék adatfájljai nincsenek benne.** A Prehistorik 2 a Titus Interactive tulajdona. Kell hozzá a saját DOS-os példányod (például a GOG-os kiadás) `*.SQZ` / `*.TRK` fájljai.

## ✨ Funkciók

- **Hű játékmenet**: az időzítések, a szörnyek megjelenése, az előtér-csempék, a bemutató és a rejtett billentyűk az eredeti DOS-os program alapján, rutinról rutinra összevetve.
- **HD mód**: minden figura és csempe 2× felskálázva (xBR), 640×400-as kép, menet közben kapcsolható.
- **Új menüpontok**: `3-LEVEL SELECT` (mind a 10 pálya és 6 titkos pálya) és `4-SETTINGS` (HD mód, örök élet). A beállítások megmaradnak.
- **Mac app** és **böngészős** változat (billentyűzet, kontroller).
- Az eredeti rejtett extrái: a fejlesztők fotói (Ctrl+Alt+E a game over képernyőn), a stáblista (Ctrl+Alt+W), F1/F2.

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
