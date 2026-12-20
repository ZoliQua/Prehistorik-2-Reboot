#!/bin/bash
# Builds the level viewer and editor (web/editor) into DIR (default web/dist/editor).
# Only the engine's decoders are compiled; game data is never bundled.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BLUES="$HERE/.."
OUT="${1:-$HERE/dist/editor}"
OPT="${OPT:--O2}"
source "$HOME/emsdk/emsdk_env.sh" >/dev/null 2>&1
mkdir -p "$OUT"
emcc $OPT -std=gnu99 -Wall -Wno-unused-parameter -Wno-sign-compare -I"$BLUES" \
	"$HERE/editor/editor_tool.c" "$BLUES/p2/unpack.c" "$BLUES/p2/staticres.c" "$BLUES/util.c" \
	-sALLOW_MEMORY_GROWTH -sMODULARIZE -sEXPORT_NAME=createPre2Editor \
	-sEXPORTED_FUNCTIONS=_malloc,_free -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,HEAPU8,ccall \
	-sENVIRONMENT=web -lidbfs.js \
	-o "$OUT/editor_wasm.js"
cp "$HERE"/editor/*.{html,js,css} "$OUT/"
echo "Editor built into $OUT"
