#!/bin/bash
DIR="$(cd "$(dirname "$0")" && pwd)"
DATAPATH="$DIR/../Resources/data"
# open -a "Prehistorik 2" --args --editor: only the level editor
if [ "${1:-}" = "--editor" ]; then
	exec "$DIR/pre2-editor" --datapath="$DATAPATH"
fi
exec "$DIR/pre2" --datapath="$DATAPATH" --scale=3 --filter=xbr "$@"
