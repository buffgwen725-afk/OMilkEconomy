# SPDX-License-Identifier: GPL-3.0-or-later
"""Export a neutral two-frame HKX used by the Pandora default state."""

from __future__ import annotations

import os
import sys

import bpy
from mathutils import Matrix

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from ome_anim_lib import PoseRig  # noqa: E402


def main():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(argv) < 2:
        raise SystemExit("usage: generate_default.py -- <skeleton.hkx> <out.hkx>")
    skeleton, out = argv[0], argv[1]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.preferences.addon_enable(module="io_scene_nifly")
    bpy.ops.import_scene.pynifly_hkx(
        filepath=skeleton, rename_bones=False, rename_bones_niftools=False, rotate_bones_pretty=False
    )
    arm = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.context.scene.render.fps = 30
    bpy.context.scene.frame_start = 1
    bpy.context.scene.frame_end = 2
    arm.animation_data_create()
    action = bpy.data.actions.new("OME_Default")
    arm.animation_data.action = action
    rig = PoseRig(arm)
    for frame in (1, 2):
        bpy.context.scene.frame_set(frame)
        rig.reset()
        rig.keyframe(frame)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    bpy.ops.export_scene.pynifly_hkx(filepath=out, game="SKYRIM_SE", fps=30.0)
    print("EXPORTED", out, os.path.getsize(out))


if __name__ == "__main__":
    main()
