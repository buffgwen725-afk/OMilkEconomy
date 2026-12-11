# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the female and male Milk Self loop-only clips.

Usage:
    blender -b --python generate_milk_self_loops.py -- <skeleton.hkx> <out_dir>

These clips start already in the extraction pose (no get-into-position or
squat transition) so the per-bottle loop can restart them without repeating
the setup. Installed as OAR replacements for the female/male Milk Self events.
"""

from __future__ import annotations

import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from generate_animations import export_action, import_skeleton, make_action  # noqa: E402
from ome_anim_lib import PoseRig, self_milk_female, self_milk_male  # noqa: E402


def parse_args():
    argv = sys.argv
    argv = argv[argv.index("--") + 1:] if "--" in argv else []
    if len(argv) < 2:
        raise SystemExit("usage: generate_milk_self_loops.py -- <skeleton.hkx> <out_dir>")
    return argv[0], argv[1]


def main():
    skeleton, out_dir = parse_args()
    os.makedirs(out_dir, exist_ok=True)
    arm = import_skeleton(skeleton)
    rig = PoseRig(arm)

    clips = [
        ("OME_MilkSelf_Female", self_milk_female),
        ("OME_MilkSelf_Male", self_milk_male),
    ]
    for name, fn in clips:
        action = make_action(arm, rig, name, fn, 150, {}, step=3)
        path = os.path.join(out_dir, name + ".hkx")
        export_action(arm, action, path, 150, fps=30.0)
        print("MILK_SELF_LOOP_OK", path, os.path.getsize(path))


if __name__ == "__main__":
    main()
