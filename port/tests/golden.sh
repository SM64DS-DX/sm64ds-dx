#!/bin/zsh
# Golden replay test: runs recorded replays through a build and compares every shot and the
# audio with a reference, byte for byte. Commands and options: golden.py (or golden.sh help).
exec python3 "${0:A:h}/golden.py" "$@"
