#!/bin/sh
# Make the public SM64DS DX tree from this checkout's HEAD.
#
#   port/tools/public_export.sh OUT_DIR
#
# OUT_DIR: an empty folder, or the public repository's work tree (its tracked files are replaced; its .git is
# kept). The decompilation's own front files (README, AGENTS, CONTRIBUTING, MERGE) move to docs/decomp/ with their
# relative links fixed (and the decompilation's pull request template with them), the port's front page and contributing guide (port/public/) take their place, and the
# inherited CI workflows and funding file are left out. So are the port's working notes: docs/history and ENHANCEMENTS.md.
set -eu
REPO=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:?usage: public_export.sh OUT_DIR}
[ -d "$OUT" ] || { echo "public_export: $OUT is not a folder" >&2; exit 1; }
OUT=$(cd "$OUT" && pwd)
[ "$OUT" != "$REPO" ] || { echo "public_export: OUT_DIR is this checkout" >&2; exit 1; }
cd "$OUT"
if [ -d .git ]; then git ls-files -z | xargs -0 rm -f; fi
(cd "$REPO" && git archive HEAD) | tar -x
rm -rf .github/workflows .github/FUNDING.yml port/docs/history port/ENHANCEMENTS.md
mkdir -p docs/decomp
for f in README.md AGENTS.md CONTRIBUTING.md MERGE.md; do [ -f "$f" ] && mv "$f" "docs/decomp/$f"; done
[ -f .github/pull_request_template.md ] && mv .github/pull_request_template.md docs/decomp/pull_request_template.md
rmdir .github 2>/dev/null || true
python3 -I - docs/decomp <<'PY'
import os, re, sys
d = sys.argv[1]
moved = {"README.md", "AGENTS.md", "CONTRIBUTING.md", "MERGE.md"}
def fix(m):
    text, target = m.group(1), m.group(2)
    if re.match(r"[a-z]+:|#|/", target) or target.split("#")[0] in moved:
        return m.group(0)
    return "[%s](../../%s)" % (text, target)
for f in moved:
    p = os.path.join(d, f)
    if os.path.exists(p):
        s = open(p, encoding="utf-8").read()
        s = re.sub(r"\[([^\]]*)\]\(([^)\s]+)\)", fix, s)
        s = re.sub(r'(src|href)="(?![a-z]+:|/|#)([^"]+)"', lambda m: '%s="../../%s"' % (m.group(1), m.group(2)), s)
        open(p, "w", encoding="utf-8").write(s)
PY
cp port/public/README.md README.md
cp port/public/CONTRIBUTING.md CONTRIBUTING.md
cp port/public/LICENSE LICENSE
rm -f port/public/README.md port/public/CONTRIBUTING.md   # (they're the front files now; their links only work from the top)
find . -name '._*' -not -path './.git/*' -delete
# The public tree carries the handle, never the name of whoever exports it (their macOS account's full and short name)
FULL=$(id -F 2>/dev/null || true)
for n in "$FULL" "${FULL%% *}" "$(id -un)"; do
  [ -n "$n" ] || continue
  if HITS=$(grep -rIlwi --exclude-dir=.git -e "$n" .); then echo "public_export: your own name is in:" >&2; echo "$HITS" >&2; exit 1; fi
done
echo "public_export: $OUT from $(cd "$REPO" && git rev-parse --short HEAD)"
