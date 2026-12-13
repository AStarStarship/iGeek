# Copyright AStarship <https://astarship.net>.
"""``python -m igeek`` entry point.

Implemented: ``list`` (enumerates worlds from ``Worlds/``).
Milestone M3: ``eval`` / ``bench`` / ``serve`` (need the compiled zero-copy C
ABI bridge; see Docs/iGeekDesign.07.md). They report "not yet implemented"
rather than fabricating output.
"""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
WORLDS = ROOT / "Worlds"
# Worlds without a C++ Gym (viewer-only demos, per Draft 7 §2).
VIEWER_DEMO = {"ExoArena", "Car", "Bando"}


def cmd_list(_args):
    if not WORLDS.is_dir():
        print(f"no Worlds/ directory under {ROOT}", file=sys.stderr)
        return 1
    names = sorted(p.name for p in WORLDS.iterdir()
                   if p.is_dir() and not p.name.startswith("_")
                   and p.name != "__pycache__")
    print("iGeek worlds:")
    for n in names:
        tag = "  [ViewerDemo]" if n in VIEWER_DEMO else ""
        print(f"  {n}{tag}")
    return 0


def _not_yet(cmd):
    print(f"'{cmd}' is part of the v1.0 M3 milestone and needs the compiled "
          f"zero-copy C ABI bridge; it is not implemented yet.", file=sys.stderr)
    return 2


def main(argv=None):
    ap = argparse.ArgumentParser(prog="python -m igeek")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="list worlds discovered from Worlds/")
    for name in ("eval", "bench", "serve"):
        sub.add_parser(name, help=f"{name} (v1.0 M3 \u2014 not yet implemented)")
    args = ap.parse_args(argv)
    if args.cmd == "list":
        return cmd_list(args)
    return _not_yet(args.cmd)


if __name__ == "__main__":
    sys.exit(main())
