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
import fnmatch
import subprocess
import sys


_RUN = re.compile(r"[A-Za-z0-9]+")
_WORD = re.compile(r"[A-Z]+(?![a-z])|[A-Z][a-z0-9]*|[a-z0-9]+")
_IDENT = re.compile(r"[A-Za-z][A-Za-z0-9]*(?:[_.][A-Za-z][A-Za-z0-9]*)+")


def _candidates(text, span=3, lower=True):
    """Identifier-ish strings present in `text`, for exact-set membership tests.

    Per alphanumeric run: the run, its CamelCase pieces, and joins of adjacent
    pieces within that run (recovers a glued token from `My<T>Codec`). Joins never
    cross a run boundary, so `"Gate%d"` cannot fuse into a token. `_`/`.`-joined
    identifiers are tried too, since `x_y` and `xY` name the same thing.

    `lower=True` is the default identifier-normalized set (case-insensitive
    tokens). `lower=False` preserves case for `cs:` tokens, so a short English
    colliding token stops matching an ordinary lowercase word while a project
    identifier still matches.
    """
    norm = (lambda s: s.lower()) if lower else (lambda s: s)
    out = set()
    for run in _RUN.findall(text):
        parts = [norm(w) for w in _WORD.findall(run)]
        out.add(norm(run))
        out.update(parts)
        for n in range(2, span + 1):
            out.update("".join(parts[i:i + n]) for i in range(len(parts) - n + 1))
    # Identifier chains: join across every '_'/'.' boundary, not just a
    # pair, so a three-part snake_case token or file_name.ext.txt is exposed.
    for ident in _IDENT.findall(text):
        parts = [norm(w) for w in _WORD.findall(ident)]
        out.add(norm(ident).replace("_", "").replace(".", ""))
        out.update(parts)
        for n in range(2, span + 1):
            out.update("".join(parts[i:i + n]) for i in range(len(parts) - n + 1))
    return out


def _path_allowed(rel, allow):
    """True when a glob rule in the allowlist covers this repo-relative path.

    Rules ending in `/**` are directory prefixes; other glob rules use fnmatch.
    Exact `path:line` / `path:0` rules are handled by the caller.
    """
    for rule in allow:
        if rule.endswith("/**"):
            prefix = rule[:-3]
            if rel == prefix or rel.startswith(prefix + "/"):
                return True
        elif "*" in rule or "?" in rule:
            if fnmatch.fnmatch(rel, rule):
                return True
    return False


def _publish_files(root):
    """Yield files in the publish set (git-tracked + untracked-not-ignored)."""
    root = pathlib.Path(root).resolve()
    if (root / ".git").exists():
        out = subprocess.run(
            ["git", "-C", str(root), "ls-files", "--cached", "--others",
             "--exclude-standard"],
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

    tokens = []
    for raw in pathlib.Path(args.tokens).read_text().splitlines():
        raw = raw.strip()
        if not raw:
            continue
        if raw.startswith("cs:"):
            tokens.append((raw[3:], True))
        else:
            tokens.append((raw, False))
    allow = {l.strip() for l in pathlib.Path(args.allow).read_text().splitlines()
             if l.strip()}

    hits = []
    root = pathlib.Path(args.root).resolve()
    for p in _publish_files(root):
        text = _readable_text(p)
        if text is None:
            continue
        rel = p.relative_to(root).as_posix()
        path_ci = _candidates(rel)
        path_cs = _candidates(rel, lower=False)
        for tok, cs in tokens:
            needle = tok if cs else tok.lower()
            pool = path_cs if cs else path_ci
            if needle in pool and not _path_allowed(rel, allow) \
                    and f"{rel}:0" not in allow:
                hits.append((rel, 0, tok, "<path>"))
        for i, line in enumerate(text.splitlines(), 1):
            cands_ci = _candidates(line)
            cands_cs = _candidates(line, lower=False)
            for tok, cs in tokens:
                needle = tok if cs else tok.lower()
                pool = cands_cs if cs else cands_ci
                if needle in pool:
                    key = f"{rel}:{i}"
                    if key not in allow and not _path_allowed(rel, allow):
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
