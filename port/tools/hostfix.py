#!/usr/bin/env python3
"""Host-only source fixes, applied to a build-tree copy (src/ is never edited).

Some promoted translation units merge several former one-function files, each
of which kept its own block-scope `extern` for a global -- with a type or
language linkage the others do not share. mwccarm accepts that; a standard C++
compiler rejects the second declaration. Editing src/ would put those files'
byte match at risk, so the host compiles a copy in which each later
declaration becomes an alias bound to the same symbol by asm label, plus a
block-scope reference under the original name: the function body is unchanged
and touches the same object.

Each patch names the exact original line; a mismatch (upstream changed the
file) fails the build instead of silently patching the wrong thing.

    python port/tools/hostfix.py <repo-relative src> <out>
"""
import pathlib
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]

# path -> [(1-based line, exact original text (stripped), replacement)]
PATCHES = {
    "src/game/actors/d_a_coin.cpp": [
        (417, "extern signed char gCurrentSublevel;",
         'extern signed char hostfix_sublevel_417 __asm__("gCurrentSublevel"); '
         "signed char &gCurrentSublevel = hostfix_sublevel_417;"),
        (833, "extern Matrix4x3 IDENTITY_MATRIX4X3;",
         'extern Matrix4x3 hostfix_identity_833 __asm__("IDENTITY_MATRIX4X3"); '
         "Matrix4x3 &IDENTITY_MATRIX4X3 = hostfix_identity_833;"),
        (838, "extern FileEntry* data_ov002_020ff06c[];",
         'extern void *hostfix_ff06c_838[] __asm__("data_ov002_020ff06c"); '   # FileEntry is block-local:
         "FileEntry **const data_ov002_020ff06c = (FileEntry **)hostfix_ff06c_838;"),  # no linkage of its own
        (839, "extern FileEntry* data_ov002_020ff060[];",
         'extern void *hostfix_ff060_839[] __asm__("data_ov002_020ff060"); '
         "FileEntry **const data_ov002_020ff060 = (FileEntry **)hostfix_ff060_839;"),
        (840, "extern void* data_ov002_0210d9a8;",
         'extern void *hostfix_d9a8_840 __asm__("data_ov002_0210d9a8"); '
         "void *&data_ov002_0210d9a8 = hostfix_d9a8_840;"),
    ],
}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    rel, out = sys.argv[1], pathlib.Path(sys.argv[2])
    lines = (REPO / rel).read_text().splitlines(keepends=True)
    for n, want, repl in PATCHES.get(rel, []):
        have = lines[n - 1].strip()
        if have != want:
            sys.exit(f"hostfix: {rel}:{n} is now {have!r}, expected {want!r} -- update port/tools/hostfix.py")
        indent = lines[n - 1][: len(lines[n - 1]) - len(lines[n - 1].lstrip())]
        lines[n - 1] = f"{indent}{repl}  /* hostfix: was `{want}` */\n"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(f'#line 1 "{REPO / rel}"\n' + "".join(lines))


if __name__ == "__main__":
    main()
