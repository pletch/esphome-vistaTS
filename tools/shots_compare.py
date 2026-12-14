#!/usr/bin/env python3
# Copyright (C) 2026 Tim Pletcher
#
# This file is part of esphome-vistaTS.
#
# Licensed under the GNU Lesser General Public License v2.1.
# See COPYING.LESSER in the project root for details.
"""Screenshot regression check for the simulator.

Runs sim/vista-ts-shots.yaml headless and compares every screen with the pictures in sim/shots/,
so a change that moves, hides or recolours something on a screen it wasn't meant to touch shows up.

  tools/shots_compare.py check            run the shots, compare with sim/shots/, exit 1 on a difference
  tools/shots_compare.py check --update   the same, then make the new pictures the reference
  tools/shots_compare.py compare A B      compare two folders of pictures already taken

For each changed screen a picture is written next to the new shots with the changed pixels in
magenta, so the difference is easy to find. Needs Pillow (pip install pillow).

The shots run uses a fixed clock (vista_ts_sim fixed_time), so time of day doesn't show up as a
difference. A few pixels are allowed (--tolerance) for the bits that still depend on how fast the
machine is, such as the panel-lost timer.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

try:
    from PIL import Image, ImageChops
except ImportError:
    sys.exit("Needs Pillow: pip install pillow")

ROOT = Path(__file__).resolve().parent.parent
SHOTS_YAML = ROOT / "sim" / "vista-ts-shots.yaml"
REFERENCE = ROOT / "sim" / "shots"
# A channel must differ by more than this to count: anti-aliasing noise stays out.
CHANNEL_THRESHOLD = 24
# Areas left out of the comparison because the simulator fills them from a live timer, not the
# script: which display message the bus log caught depends on the machine's timing.
# (left, top, right, bottom), per screen.
MASKS = {
    # The live log and the frame/poll counters move with timing.
    "22-tools-bus.png": [(292, 184, 984, 472), (292, 86, 808, 170)],
}


def take_shots(esphome: str, out: Path) -> None:
    """Runs the headless shots into `out` (BMP), then converts them to PNG."""
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, ESPHOME_SNAPSHOT_DIR=str(out))
    log = out / "run.log"
    print(f"Taking shots into {out} (log: {log}) ...", flush=True)
    with log.open("w") as f:
        r = subprocess.run(
            [esphome, "run", str(SHOTS_YAML), "--no-logs"], env=env, stdout=f, stderr=subprocess.STDOUT, check=False
        )
    if r.returncode != 0:
        sys.exit(f"The shots run failed (exit {r.returncode}); see {log}")
    for bmp in sorted(out.glob("*.bmp")):
        Image.open(bmp).convert("RGB").save(bmp.with_suffix(".png"), optimize=True)
        bmp.unlink()


def changed_pixels(a: Image.Image, b: Image.Image, name: str):
    """Mask of pixels that differ, and how many."""
    diff = ImageChops.difference(a, b)
    channels = [c.point(lambda v: 255 if v > CHANNEL_THRESHOLD else 0) for c in diff.split()]
    mask = ImageChops.lighter(ImageChops.lighter(channels[0], channels[1]), channels[2])
    for box in MASKS.get(name, []):
        mask.paste(0, box)
    count = mask.histogram()[255]
    return mask, count


def compare(ref: Path, new: Path, tolerance: int) -> bool:
    """Prints a line per screen that differs; True when everything matches."""
    ref_names = {p.name for p in ref.glob("*.png")}
    new_names = {p.name for p in new.glob("*.png") if not p.name.endswith(".diff.png")}
    ok = True
    for name in sorted(ref_names - new_names):
        print(f"  missing  {name}")
        ok = False
    for name in sorted(new_names - ref_names):
        print(f"  new      {name}")
        ok = False
    same = 0
    for name in sorted(ref_names & new_names):
        a = Image.open(ref / name).convert("RGB")
        b = Image.open(new / name).convert("RGB")
        if a.size != b.size:
            print(f"  size     {name}: {a.size} -> {b.size}")
            ok = False
            continue
        mask, count = changed_pixels(a, b, name)
        if count <= tolerance:
            same += 1
            continue
        ok = False
        box = mask.getbbox()
        # The new picture, darkened, with the changed pixels in magenta.
        marked = Image.blend(b, Image.new("RGB", b.size, (0, 0, 0)), 0.55)
        marked.paste((255, 0, 255), mask=mask)
        out = new / name.replace(".png", ".diff.png")
        marked.save(out)
        print(f"  changed  {name}: {count} px in {box} -> {out}")
    print(f"{same} of {len(ref_names | new_names)} screens unchanged")
    return ok


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check", help="take the shots and compare them with sim/shots/")
    c.add_argument("--esphome", default="esphome", help="the esphome command (default: esphome)")
    c.add_argument("--out", type=Path, help="where to put the new shots (default: a temporary folder)")
    c.add_argument("--tolerance", type=int, default=40, help="changed pixels allowed per screen (default 40)")
    c.add_argument("--update", action="store_true", help="make the new shots the reference afterwards")
    m = sub.add_parser("compare", help="compare two folders of PNG shots")
    m.add_argument("reference", type=Path)
    m.add_argument("new", type=Path)
    m.add_argument("--tolerance", type=int, default=40)
    args = ap.parse_args()

    if args.cmd == "compare":
        sys.exit(0 if compare(args.reference, args.new, args.tolerance) else 1)

    out = args.out or Path(tempfile.mkdtemp(prefix="vista-ts-shots-"))
    if out.exists() and any(out.iterdir()):
        sys.exit(f"{out} is not empty: snapshots never overwrite, so give an empty or new folder")
    take_shots(args.esphome, out)
    if args.update:
        if REFERENCE.exists():
            shutil.rmtree(REFERENCE)
        REFERENCE.mkdir(parents=True)
        for p in sorted(out.glob("*.png")):
            shutil.copy2(p, REFERENCE / p.name)
        print(f"Reference updated: {len(list(REFERENCE.glob('*.png')))} screens in {REFERENCE}")
        return
    if not REFERENCE.exists():
        sys.exit(f"No reference pictures yet: run with --update first (new shots are in {out})")
    sys.exit(0 if compare(REFERENCE, out, args.tolerance) else 1)


if __name__ == "__main__":
    main()
