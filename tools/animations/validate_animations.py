# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate exported HKX clips: import, frame range and loop seam."""

from __future__ import annotations

import glob
import os
import sys

import bpy
from mathutils import Matrix

argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
if len(argv) < 2:
    raise SystemExit("usage: validate_animations.py -- <skeleton.hkx> <hkx_dir>")
skel, folder = argv[0], argv[1]

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.preferences.addon_enable(module="io_scene_nifly")
bpy.ops.import_scene.pynifly_hkx(
    filepath=skel, rename_bones=False, rename_bones_niftools=False, rotate_bones_pretty=False
)
arm = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
bpy.context.view_layer.objects.active = arm
arm.select_set(True)

files = sorted(glob.glob(os.path.join(folder, "*.hkx")))
print("FILES", len(files))
bad = 0
for path in files:
    try:
        bpy.ops.import_scene.pynifly_hkx(
            filepath=path, rename_bones=False, rename_bones_niftools=False, rotate_bones_pretty=False
        )
    except Exception as exc:  # noqa: BLE001
        print("IMPORT_FAIL", os.path.basename(path), repr(exc))
        bad += 1
        continue
    action = arm.animation_data.action if arm.animation_data else None
    if not action:
        print("NO_ACTION", os.path.basename(path))
        bad += 1
        continue
    start = int(bpy.context.scene.frame_start)
    end = int(bpy.context.scene.frame_end)
    bpy.context.scene.frame_set(start)
    bpy.context.view_layer.update()
    first = {pb.name: pb.matrix.copy() for pb in arm.pose.bones}
    bpy.context.scene.frame_set(end)
    bpy.context.view_layer.update()
    worst = 0.0
    worst_bone = ""
    for pb in arm.pose.bones:
        a = first[pb.name]
        b = pb.matrix
        d = max(abs(a[r][c] - b[r][c]) for r in range(4) for c in range(4))
        if d > worst:
            worst = d
            worst_bone = pb.name
    status = "OK" if worst < 0.02 else "SEAM"
    if status != "OK":
        bad += 1
    print(f"{status} {os.path.basename(path)} frames={start}-{end} seam={worst:.5f} bone={worst_bone}")
    if arm.animation_data:
        arm.animation_data.action = None
        bpy.data.actions.remove(action)
print("BAD", bad)
