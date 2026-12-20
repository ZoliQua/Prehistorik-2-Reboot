# Level editor objects Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In the level editor, edit every property of monsters, items and platforms. Also add and delete them, browse a library of all original objects, and use an icon toolbar with undo and redo in the top bar.

**Architecture:**
- A pure level-object model (`web/editor/levelmodel.js`) parses and serializes the monster block, item slots and platform slots of an uncompressed level. It runs in the browser and under node for tests.
- The page gets three more scripts:
  - `panels.js`: the left object list and the right property panel;
  - `library.js`: harvests the 16 original levels and shows the library dialog;
  - `editor.js`: wiring, drawing and undo.
- The wasm helper also exports the engine's `monster_anim_tbl`.

**Tech Stack:** plain browser JS (no bundler), Emscripten helper (`web/editor/editor_tool.c`), `node:test` for the model tests.

**Spec:** `docs/superpowers/specs/2026-12-20-editor-objects-design.md`

## Global Constraints
- The UI text is Hungarian.
- No game data is committed. Tests build synthetic level buffers.
- The engine is the reference: the record layouts are in `p2/resource.c:141-262`, the movement in `p2/monsters.c`.
- Monster records:
  - The record length is fixed per type: 0:13, 1:13, 2:15, 3:14, 4:17, 5:16, 6:21, 7:15, 8:17, 9:19, 10:14, 11:16, 12:15.
  - The block starts after the columns and has 0x800 bytes. It ends with a byte ≥ 50 (write 0xFF).
  - At most 150 monsters.
- Item and platform slots:
  - 70 item slots of 7 bytes and 16 platform slots of 15 bytes. A slot is free when its sprite is 0xFFFF.
- Sprite numbers in the file:
  - items: `file = spr - 53 + itemsOff`;
  - monsters ≥ 312: `file = spr - 312 + monstersOff`;
  - the other monster sprites use the item rule.
  - When `itemsOff == 0xFFFF`, the file holds the engine numbers unchanged.
- Commits are in the user's name only, with no co-author trailer. Push to `reboot main` after each commit.

## Review Focus
- A monster type change that grows the block past 0x800 bytes is refused with a message, and the level is unchanged.
- Undo after a type change, add or delete restores the exact original bytes.
- A sprite with no animation for the chosen type can't be picked; the engine would skip that monster.
- For zone monsters (types 0 and 10), x and y are tile zones (x low byte = column, x high byte = row, y low byte = width, y high byte = height). Dragging moves the zone in whole tiles.
- A saved level reloads in the engine without asserts (record lengths match the types).

---

### Task 1: Level object model with tests

**Files:**
- Create: `web/editor/levelmodel.js`
- Create: `web/editor/tests/levelmodel.test.js`

**Interfaces:**
- Produces, on `globalThis.LevelModel`, and also as `module.exports` under node:
  - `MONSTER_TYPES`: an array of 13 entries `{ type, len, name, zone: bool, fields: [{ off, key, label, kind: 'u8'|'s8'|'u16', min, max }] }`. The offsets come from `p2/resource.c`. Hungarian names:
    - 0 felülről érkezik (zóna)
    - 1 álló
    - 2 függőleges (fonalon)
    - 3 leesik és fut
    - 4 lengő
    - 5 rárepül
    - 6 rovar (cikázik)
    - 7 nekiugrik
    - 8 ugráló
    - 9 vízszintesen jár
    - 10 földből bújik elő (zóna)
    - 11 felpattan
    - 12 lecsap
  - `parseObjects(raw: Uint8Array, monsterAttr: number) → { monsters, items, platforms, itemsOff, monstersOff, bytesUsed }`.
    - Monster: `{ type, expert: bool, spr, flags, energy, delay, tick, score, x, y, params: Uint8Array }`. `params` is bytes 13..len-1.
    - Item: `{ slot, x, y, spr, ydelta }`.
    - Platform: `{ slot, x, y, spr, rest: Uint8Array(9) }`.
  - `writeMonsters(raw, monsterAttr, monsters, itemsOff, monstersOff) → { ok: true } | { ok: false, error }`. It rewrites the whole block, pads with 0xFF, and fails when the total plus 1 exceeds 0x800 or the count exceeds 150.
  - `writeItem(raw, itemsBase, item, itemsOff)` and `writePlatform(raw, platformsBase, p, itemsOff)`. A slot with `spr: null` writes 0xFFFF.
  - `changeType(monster, newType) → monster`. It keeps the common fields and resizes `params` with zero fill.
  - `parseAnimTable(bytes: Uint8Array) → Map<type, number[]>`. The value is the engine sprite numbers (+312) found between `7D01 type` and the next `7D01`, keeping non-negative words other than 0x7D00.
  - `MONSTER_LIMITS = { count: 150, bytes: 0x800 }`.

- [ ] **Step 1: Write the failing tests** (`node --test web/editor/tests/`). The tests use a synthetic buffer with a header of 0x900 bytes, monsterAttr = 0, items and platforms laid out as in the engine.
  - `roundtrip`: parse, then `writeMonsters` with the same list, gives identical bytes.
  - `type change grows`: monster 0 changes type 1 → 9; its length is 19; the following monster's bytes are shifted by 6; the terminator is 0xFF.
  - `overflow refused`: 0x800/13 + 1 monsters returns `ok:false`, and the buffer is unchanged.
  - `sprite mapping`: with `monstersOff = 400`, a monster spr 317 writes file value 405, and parse gives back 317.
  - `free slot`: `writeItem` with `spr:null` writes FF FF at +4.
  - `anim table`: bytes `01 7D 02 00 06 00 07 00 FE FF 00 7D 11 00 FE FF 01 7D 03 00` give type 2 = [318, 319, 329].
- [ ] **Step 2:** Run `node --test web/editor/tests/`. Expected: FAIL (module missing).
- [ ] **Step 3:** Implement `levelmodel.js` with the interfaces above. Wrap it in an IIFE that assigns `globalThis.LevelModel`, plus `module.exports` when `typeof module !== 'undefined'`.
- [ ] **Step 4:** Run `node --test web/editor/tests/`. Expected: all pass.
- [ ] **Step 5:** Commit: "Editor: level object model (monsters, items, platforms) with tests".

### Task 2: Engine animation table in the wasm helper

**Files:** Modify `web/editor/editor_tool.c` and `web/build_editor.sh` (copy `tests/` is not needed; it already copies `*.js`).

**Interfaces:**
- Produces:
  - `ed_monster_anim() → const uint8_t *`, pointing at `monster_anim_tbl`;
  - `ed_monster_anim_size() → int`, which is 1100.

- [ ] **Step 1:** Add both exports with `extern const uint8_t monster_anim_tbl[];`.
- [ ] **Step 2:** Run `./web/build_editor.sh`. Expected: "Editor built into …".
- [ ] **Step 3:** Commit with the next task.

### Task 3: Editor wiring on the model (drawing, zones, undo by snapshot)

**Files:** Modify `web/editor/editor.js`, `web/editor/index.html` (add the `levelmodel.js` script before `editor.js`).

**Interfaces:**
- Consumes: the Task 1 model and Task 2 `ed_monster_anim`.
- Produces:
  - `state.model`: the result of `parseObjects`;
  - `state.anim`: `Map<type, number[]>`;
  - `commit(label, mutate)`: snapshots `state.raw`, runs `mutate()`, writes through the model, re-parses, and pushes `{ label, before, after }` to undo;
  - `select(kind, index)`;
  - `centreOn(obj)`.
- Undo and redo swap whole raw snapshots. Levels are under 64 KB, so this is simple and exact. The existing tile undo keeps working, because it also goes through snapshots.

- [ ] **Step 1:** Replace the ad hoc monster, item and platform parsing in `parseLevel` with `LevelModel.parseObjects`.
- [ ] **Step 2:** Drawing order: type 1 monsters first, then items, platforms, the other monsters.
  - A zone monster draws a dashed rectangle over its zone (tiles × 16) with the sprite at the zone's top-left.
  - A drawn monster sprite is the first sprite of its animation (the engine lookup in `p2/level.c:1639-1655`).
- [ ] **Step 3:** The move tool drags a zone by whole tiles: the x low byte and the x high byte change; the width and height bytes are kept.
- [ ] **Step 4: Verify in Playwright** (`http://127.0.0.1:8642/editor/?level=0`):
  - level 1 shows 16 monsters, and none outside the map;
  - drag, then undo, restores identical bytes: `state.raw` equals `state.original`.
- [ ] **Step 5:** Commit: "Editor: objects through the level model; zone monsters; snapshot undo".

### Task 4: Icon toolbar, left object list, right property panel

**Files:**
- Modify `web/editor/index.html` and `web/editor/editor.css`;
- create `web/editor/panels.js`;
- modify `web/editor/editor.js` (wiring).

**Interfaces:**
- Consumes `commit`, `select`, `centreOn`, `state.model`, `state.anim` and `LevelModel.MONSTER_TYPES`.
- Produces:
  - `Panels.renderList()`;
  - `Panels.renderProps()`;
  - `Panels.thumb(spr) → canvas`.

- [ ] **Step 1: Header.**
  - Inline SVG icon buttons: pan V, paint B, pick I, move M, start S | undo, redo | zoom −, label, +, fit, 1:1 | grid, objects, zones toggles | level select, light palette | save, download, revert, PNG | library.
  - Every button has a Hungarian `title` with its key.
- [ ] **Step 2: Left aside.**
  - Tabs Szörnyek / Tárgyak / Platformok / Kapuk, with a count on each.
  - Each row shows a 24 px thumbnail, a name (type name, or sprite number for items), and the position.
  - Clicking a row selects the object and centres the view on it.
  - Buttons: „+ új” (opens the library filtered to the tab) and „törlés”.
- [ ] **Step 3: Right aside.** It keeps the tile palette below. For the selected monster it shows:
  - a type `<select>` (13 names);
  - an „csak expert” checkbox;
  - a sprite grid limited to `state.anim.get(type)`;
  - number inputs for energia, pontszám, késleltetés (×4 képkocka), and the type's `fields` with min and max;
  - x and y, or for zones: oszlop, sor, szélesség, magasság (tiles).

  Items show sprite (53..311), x, y and y delta. Platforms show sprite, x, y and the raw remaining bytes as numbers. Every change goes through `commit`.
- [ ] **Step 4: Verify in Playwright:**
  - changing monster 0's type 1 → 9 saves to EDT;
  - the Mac engine run as in the v0.3.0 test (headless, temp data dir, `--level=0 --debug=1`) prints "edited level" and no assert;
  - a screenshot shows the layout.
- [ ] **Step 5:** Commit: "Editor: icon toolbar, object list, property panel".

### Task 5: Library and adding objects

**Files:** create `web/editor/library.js`; modify `index.html`, `editor.css`, `editor.js`.

**Interfaces:**
- Consumes `unpack(name)`, `parseLevel` (layout only), `LevelModel.parseObjects`, `commit` and `Panels.thumb`.
- Produces `Library.open(filter: 'monsters'|'items'|'platforms')`.
  - Entries are grouped by (type, spr) for monsters and by spr for items and platforms: `{ kind, type, spr, sample, levels: number[], count }`.
- [ ] **Step 1:** Harvest all 16 `LEVELx.SQZ` once (cached, the original files only, never the EDT files).
- [ ] **Step 2:** Show a modal dialog with tabs, a search field, and cards. Each card has the animation (it cycles the type's sprites every 150 ms), the type name, the energy, delay and score of the sample, the parameters, and „pályák: 1, 3, 7”.
- [ ] **Step 3:** „Lerakás” closes the dialog and places a copy at the centre of the view (snapped to 16).
  - Items and platforms go into the first free slot.
  - When there is no free slot, or the monster block is full, the status line shows the error and nothing changes.
- [ ] **Step 4: Verify in Playwright:**
  - the library lists more than 30 monster entries;
  - placing one on level 1 raises the count to 17;
  - undo returns to 16 with identical bytes;
  - deleting an item frees its slot.
- [ ] **Step 5:** Commit: "Editor: object library, add and delete objects".

### Task 6: Mac app, docs, release

**Files:** `mac/bundle.sh` (copy every `*.js`, the html, the css and the wasm from `web/dist/editor`); `README.md`, `README.hu.md`, `CHANGELOG.md` ([0.4.0]), `VERSION` 0.4.0.
- [ ] **Step 1:** Run `make app`. Expected: "Updated ../Prehistorik 2.app", and `Contents/Resources/editor` contains `levelmodel.js`, `panels.js` and `library.js`.
- [ ] **Step 2:** Native check: run `pre2-editor` against the temporary data dir and load `?native=` in Playwright. The library and the panels work, and the save writes `LEVEL1.EDT`.
- [ ] **Step 3:** Commit, tag v0.4.0 and push.
