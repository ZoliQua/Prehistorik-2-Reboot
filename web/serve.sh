#!/bin/bash
# Serves the built web version on http://localhost:8642
cd "$(dirname "$0")/dist" && exec python3 -m http.server 8642 --bind 127.0.0.1
