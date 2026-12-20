#!/bin/bash
DIR="$(cd "$(dirname "$0")" && pwd)"
DATAPATH="$DIR/../Resources/data"
exec "$DIR/pre2" --datapath="$DATAPATH" --scale=3 --filter=xbr "$@"
