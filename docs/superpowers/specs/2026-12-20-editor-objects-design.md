# Level editor: object panels, properties, new objects, library

## Intent
Make objects (monsters, items, platforms) fully editable in the level editor (web and macOS app):
change what a monster is and how it moves, add and delete objects, browse every object of the
original game in a library. Make the editor tidier with an icon toolbar.

## Decided
- Top bar: icon tools (pan, paint, pick, move, start), undo and redo icons, zoom, grid and layer toggles, save actions.
- Left panel with tabs: monsters / items / platforms / gates, each a list with a thumbnail; click selects and centres.
- Right panel: exact properties of the selection.
  - Monster: movement type (0–12, Hungarian names), the type's own parameters, sprite (only sprites
    that have an animation for that type in `monster_anim_tbl`), energy, score, delay / respawn ticks,
    expert-only flag (type bit 0x80), position (or trigger zone in tiles for types 0 and 10).
  - Item / platform: sprite, position, y delta / platform fields.
- Add and delete monsters, items and platforms. Limits: 150 monsters, monster records fit in 0x800 bytes
  (with the terminator), 70 item slots and 16 platform slots (free = sprite 0xFFFF).
  Changing a monster's type rebuilds the whole monster block.
- Library window: every monster and item used in the 16 original levels: picture and animation, type,
  properties, the levels it appears in; "place" puts a copy (original values as defaults) on the current level.
- Drawing: static decoration monsters (type 1, e.g. spider web) under the others; zone monsters as a zone frame.

## Approaches
- Chosen: everything in the existing web editor (one code base for the browser and the Mac app);
  the engine tables (`monster_anim_tbl`) come from the wasm helper.
- Rejected: a native macOS editor (two code bases); hand-written object catalogue (the library is
  harvested from the original levels, so it never disagrees with the game).

## Left to the builder
Exact icons, layout sizes, field ranges.
