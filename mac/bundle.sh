#!/bin/bash
# Installs the freshly built ./blues into the macOS application bundle.
# The game data (Contents/Resources/data) is the player's own and is never touched here.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
APP="${1:-$HERE/../Prehistorik 2.app}"
C="$APP/Contents"
[ -d "$C/MacOS" ] || { echo "No application bundle at $APP"; exit 1; }
cp "$HERE/blues" "$C/MacOS/pre2"
# use the libraries bundled in Contents/Frameworks (the Homebrew SDL2 is sdl2-compat)
for l in $(otool -L "$C/MacOS/pre2" | awk '/\/opt\/homebrew/ {print $1}'); do
	name="$(basename "$l")"
	[ -f "$C/Frameworks/$name" ] || cp "$l" "$C/Frameworks/$name"
	install_name_tool -change "$l" "@executable_path/../Frameworks/$name" "$C/MacOS/pre2" 2>/dev/null
done
# the level editor: its window (pre2-editor) and its page (web/editor, built by web/build_editor.sh)
cp "$HERE/pre2-editor" "$C/MacOS/pre2-editor"
rm -rf "$C/Resources/editor"
mkdir -p "$C/Resources/editor"
cp "$HERE"/web/dist/editor/*.js "$HERE"/web/dist/editor/{index.html,editor.css,editor_wasm.wasm} "$C/Resources/editor/"
cp "$HERE/mac/launcher.sh" "$C/MacOS/launcher.sh"
chmod +x "$C/MacOS/launcher.sh"
codesign --force --deep -s - "$APP"
echo "Updated $APP"
