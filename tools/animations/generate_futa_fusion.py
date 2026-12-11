# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the futa Milk Self fusion clip.

Usage:
    blender -b --python generate_futa_fusion.py -- <skeleton.hkx> <out.hkx>

The clip uses the female milk-extraction base (left breast hand, torso and
breathing) with the male self-masturbation right-arm motion on the futa penis.
It is installed as an OAR replacement for ZaZAnimationPack/ZaZAPCHorFA.hkx,
gated to the OME_MilkMaidFuta faction.
"""

from __future__ import annotations

import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from generate_animations import export_action, import_skeleton, make_action  # noqa: E402
from ome_anim_lib import PoseRig, self_milk_futa_penis  # noqa: E402


def parse_args():
    argv = sys.argv
    argv = argv[argv.index("--") + 1 :] if "--" in argv else []
    if len(argv) < 2:
        raise SystemExit("usage: generate_futa_fusion.py -- <skeleton.hkx> <out.hkx>")
    return argv[0], argv[1]


def main():
    skeleton, out_path = parse_args()
    arm = import_skeleton(skeleton)
    rig = PoseRig(arm)
    action = make_action(arm, rig, "OME_MilkSelf_Futa_Penis", self_milk_futa_penis, 150, {}, step=3)
    export_action(arm, action, out_path, 150, fps=30.0)
    print("FUTA_FUSION_OK", out_path, os.path.getsize(out_path))


if __name__ == "__main__":
    main()
