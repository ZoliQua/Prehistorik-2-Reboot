#!/bin/bash
# Builds the browser version of the blues/p2 engine into web/dist.
# Requires emsdk (~/emsdk). Game data is NOT bundled: the player supplies it.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
BLUES="$HERE/.."
MODPLUG="$HERE/third_party/libmodplug/src"
OUT="$HERE/dist"
OBJ="$HERE/build"
source "$HOME/emsdk/emsdk_env.sh" >/dev/null 2>&1
mkdir -p "$OUT" "$OBJ/modplug"

OPT="${OPT:--O2}"

# libmodplug (built once)
if [ ! -f "$OBJ/libmodplug.a" ]; then
	for f in "$MODPLUG"/*.cpp; do
		em++ $OPT -w -DHAVE_STDINT_H -DHAVE_SINF -DHAVE_SETENV -DMODPLUG_BUILD -DMODPLUG_STATIC \
			-I"$MODPLUG" -I"$MODPLUG/libmodplug" -c "$f" -o "$OBJ/modplug/$(basename "$f" .cpp).o" &
	done
	wait
	emar rcs "$OBJ/libmodplug.a" "$OBJ"/modplug/*.o
fi
mkdir -p "$OBJ/include/libmodplug"
cp "$MODPLUG/modplug.h" "$OBJ/include/libmodplug/modplug.h"

SRCS=(
	"$HERE/src/main_web.c" "$HERE/src/sys_web.c"
	"$BLUES/mixer.c" "$BLUES/util.c" "$BLUES/xbr.c" "$BLUES/hd.c"
	"$BLUES"/p2/{bosses,game,level,menu_ext,monsters,resource,screen,sound,staticres,unpack}.c
)

emcc $OPT -std=gnu99 -sDEFAULT_TO_CXX -Wall -Wno-unused-parameter -Wno-sign-compare -DMODPLUG_STATIC \
	-I"$BLUES" -I"$OBJ/include" -sUSE_SDL=2 \
	"${SRCS[@]}" "$OBJ/libmodplug.a" \
	-sASYNCIFY -sASYNCIFY_STACK_SIZE=65536 \
	-sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=33554432 \
	-sINVOKE_RUN=0 -sEXIT_RUNTIME=0 -sMODULARIZE -sEXPORT_NAME=createPre2 \
	-sEXPORTED_FUNCTIONS=_main,_web_key,_web_hex,_web_set_paused,_web_get_paused,_web_quit,_web_debug \
	-sEXPORTED_RUNTIME_METHODS=callMain,FS,IDBFS,HEAPU8 \
	-sENVIRONMENT=web -lidbfs.js \
	-o "$OUT/pre2.js"

cp "$HERE"/shell/* "$OUT"/

# the level viewer and editor (web/editor): the engine's decoders only
mkdir -p "$OUT/editor"
emcc $OPT -std=gnu99 -Wall -Wno-unused-parameter -Wno-sign-compare -I"$BLUES" \
	"$HERE/editor/editor_tool.c" "$BLUES/p2/unpack.c" "$BLUES/p2/staticres.c" "$BLUES/util.c" \
	-sALLOW_MEMORY_GROWTH -sMODULARIZE -sEXPORT_NAME=createPre2Editor \
	-sEXPORTED_FUNCTIONS=_malloc,_free -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,HEAPU8,ccall \
	-sENVIRONMENT=web -lidbfs.js \
	-o "$OUT/editor/editor_wasm.js"
cp "$HERE"/editor/*.{html,js,css} "$OUT/editor/"
echo "Built into $OUT"
