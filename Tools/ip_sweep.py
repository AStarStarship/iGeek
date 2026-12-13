#!/usr/bin/env python3
# Copyright AStarship <https://astarship.net>.
"""Token-list + allowlist IP sweep for the publish set.

Scans what a commit would publish — the files git reports as tracked or
untracked-but-not-ignored (`git ls-files -co --exclude-standard`) — falling back
to a tree walk when the root is not a git repo. Binary files are skipped: an IP
token sweep targets source text, not images, traces, or containers.

Whole-identifier matching (case-insensitive). Each line and each relative path is
cut into alphanumeric runs; a run is then split on CamelCase transitions and the
pieces rejoined within that run (up to trigrams), so `foo_<t>_bar`, `My<T>Codec`
and a filename `<t>_tmp.txt` all match token `<t>`, while `MUSEUM`-style or
`amuse`-style words do not, and pieces of *different* runs (say `Gate` and `d`
in `"Gate%d"`) are never fused into a false token. Identifiers written with `_`
or `.` are additionally tried joined. Reports 'path:line: token: line_text'
('path:0' for a filename hit). Do not spell a token literally in a docstring or
comment inside the scanned tree: the sweep will flag it, correctly.
Occurrences listed in an external allowlist ('path:line' per line) are ignored.
Token and allowlist files are external (gitignored, outside the scanned root) so no
token value ever enters the tree.

Usage:
    python3 Tools/ip_sweep.py --tokens <ext_tokens> --allow <ext_allow> .
Exit: 0 = clean, 1 = unallowlisted hit(s).
"""
import argparse
import pathlib
import re
import subprocess
import sys


_RUN = re.compile(r"[A-Za-z0-9]+")
_WORD = re.compile(r"[A-Z]+(?![a-z])|[A-Z][a-z0-9]*|[a-z0-9]+")


def _candidates(text, span=3):
    """Identifier-ish strings present in `text`, for exact-set membership tests.

    Per alphanumeric run: the run, its CamelCase pieces, and joins of adjacent
    pieces within that run (recovers a glued token from `My<T>Codec`). Joins never
    cross a run boundary, so `"Gate%d"` cannot fuse into a token. `_`/`.`-joined
    identifiers are tried too, since `x_y` and `xY` name the same thing.
    """
    out = set()
    for run in _RUN.findall(text):
        parts = [w.lower() for w in _WORD.findall(run)]
        out.add(run.lower())
        out.update(parts)
        for n in range(2, span + 1):
            out.update("".join(parts[i:i + n]) for i in range(len(parts) - n + 1))
    out.update((a + b).lower() for a, b in
               re.findall(r"([A-Za-z][A-Za-z0-9]*)[_.]([A-Za-z][A-Za-z0-9]*)", text))
    return out


def _publish_files(root):
    """Yield files in the publish set (git-tracked + untracked-not-ignored)."""
    root = pathlib.Path(root).resolve()
    if (root / ".git").exists():
        out = subprocess.run(
            ["git", "-C", str(root), "ls-files", "-co", "--exclude-standard"],
            capture_output=True, text=True, check=True).stdout
        for rel in out.splitlines():
            p = root / rel
            if p.is_file():
                yield p
    else:
        for p in root.rglob("*"):
            if p.is_file() and ".git" not in p.parts:
                yield p


def _readable_text(path):
    """Return decoded text, or None for binary/unreadable files."""
    try:
        raw = path.read_bytes()
    except Exception:
        return None
    if b"\x00" in raw:           # binary: image / trace / container — not a source target
        return None
    return raw.decode("utf-8", "replace")


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--tokens", required=True, help="external file, one token/line")
    ap.add_argument("--allow", required=True, help="external allowlist, 'path:line' per line")
    ap.add_argument("root", help="repo root to scan")
    args = ap.parse_args(argv)

    tokens = [t.strip() for t in pathlib.Path(args.tokens).read_text().splitlines()
              if t.strip()]
    allow = {l.strip() for l in pathlib.Path(args.allow).read_text().splitlines()
             if l.strip()}

    hits = []
    root = pathlib.Path(args.root).resolve()
    for p in _publish_files(root):
        text = _readable_text(p)
        if text is None:
            continue
        rel = p.relative_to(root).as_posix()
        path_hit = _candidates(rel)
        for tok in tokens:
            if tok.casefold() in path_hit and f"{rel}:0" not in allow:
                hits.append((rel, 0, tok, "<path>"))
        for i, line in enumerate(text.splitlines(), 1):
            cands = _candidates(line)
            for tok in tokens:
                if tok.casefold() in cands:
                    key = f"{rel}:{i}"
                    if key not in allow:
                        hits.append((rel, i, tok, line.strip()))

    for rel, line, tok, text in hits:
        print(f"{rel}:{line}: {tok}: {text}")
    if hits:
        print(f"{len(hits)} unallowlisted hit(s)", file=sys.stderr)
        return 1
    print("IP sweep clean: zero unallowlisted hits")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
