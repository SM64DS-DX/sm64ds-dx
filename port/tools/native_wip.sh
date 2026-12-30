#!/bin/sh
# The port copies not committed yet (conversions still under way), as SM64DS_NATIVE_SKIP wants them:
#   SM64DS_NATIVE_SKIP=$(port/tools/native_wip.sh) port/game/app/build.sh
cd "$(dirname "$0")/../.." && git ls-files --others --exclude-standard port/game/native/src | sed 's|^port/game/native/||' | paste -sd, -
