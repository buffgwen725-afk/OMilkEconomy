# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate all OMilkEconomy outside-OStim/Pandora HKX animations.

Usage:
    blender -b --python generate_animations.py -- <skeleton.hkx> <out_dir>

The output directory receives one HKX per animation event plus an
animations.json manifest. Run render_previews.py afterwards to produce
contact sheets from the same generator.
"""

from __future__ import annotations

import json
import math
import os
import sys
import time

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from ome_anim_lib import (  # noqa: E402
    BEHIND_DISTANCE,
    FELLATIO_DISTANCE,
    FRONT_DISTANCE,
    OTHER_ACTIONS,
    SELF_ACTIONS,
    PoseRig,
)


def parse_args():
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1 :]
    else:
        argv = []
    if len(argv) < 2:
        raise SystemExit("usage: generate_animations.py -- <skeleton.hkx> <out_dir>")
    return argv[0], argv[1]


def import_skeleton(path: str):
    import bpy

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.preferences.addon_enable(module="io_scene_nifly")
    bpy.ops.import_scene.pynifly_hkx(
        filepath=path,
        rename_bones=False,
        rename_bones_niftools=False,
        rotate_bones_pretty=False,
    )
    arm = next((o for o in bpy.context.scene.objects if o.type == "ARMATURE"), None)
    if not arm:
        raise RuntimeError("skeleton import produced no armature")
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    bpy.context.scene.render.fps = 30
    return arm


def set_bezier(action):
    """Set smooth, non-overshooting interpolation across Blender 5.x actions."""
    try:
        for layer in action.layers:
            for strip in layer.strips:
                for bag in strip.channelbags:
                    for fc in bag.fcurves:
                        for kp in fc.keyframe_points:
                            kp.interpolation = "BEZIER"
                            kp.handle_left_type = "AUTO_CLAMPED"
                            kp.handle_right_type = "AUTO_CLAMPED"
    except Exception as exc:  # noqa: BLE001 - export must not depend on UI API
        print("INTERPOLATION_SKIP", repr(exc))


def make_action(arm, rig, name: str, pose_fn, frames: int, kwargs: dict, step: int = 3):
    import bpy

    scene = bpy.context.scene
    scene.frame_start = 1
    scene.frame_end = frames + 1
    action = bpy.data.actions.new(name)
    action.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = action
    samples = list(range(1, frames + 1, step))
    if samples[-1] != frames + 1:
        samples.append(frames + 1)
    last_contact = None
    for fr in samples:
        # Integer phase uses interval frames, so frame 1 and frames+1 are the
        # same pose and the clip loops without a pop.
        phase = (fr - 1) / float(frames)
        scene.frame_set(fr)
        rig.reset()
        contact = pose_fn(rig, phase, fr, **kwargs)
        if fr in (1, frames // 2 + 1, frames + 1):
            last_contact = (fr, contact, rig.all_hand_positions())
        rig.keyframe(fr)
    set_bezier(action)
    print("ACTION", name, "frames", frames + 1, "samples", len(samples), "contact", last_contact)
    return action


def export_action(arm, action, path: str, frames: int, fps: float = 30.0):
    import bpy

    scene = bpy.context.scene
    arm.animation_data.action = action
    scene.frame_start = 1
    scene.frame_end = frames + 1
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.pynifly_hkx(filepath=path, game="SKYRIM_SE", fps=fps)
    if not os.path.exists(path):
        raise RuntimeError(f"export did not create {path}")
    print("EXPORTED", path, os.path.getsize(path))


def main():
    skeleton, out_dir = parse_args()
    os.makedirs(out_dir, exist_ok=True)
    arm = import_skeleton(skeleton)
    rig = PoseRig(arm)
    manifest = {
        "skeleton": skeleton,
        "fps": 30,
        "placement": {
            "behind": BEHIND_DISTANCE,
            "front": FRONT_DISTANCE,
            "fellatio": FELLATIO_DISTANCE,
            "notes": "Giver stands behind for MilkOther, in front for DrinkOther; actors face each other for front/fellatio.",
        },
        "actions": [],
    }

    total = 0
    started = time.time()
    for name, (fn, frames) in SELF_ACTIONS.items():
        export_fps = 30.0
        step = 3
        if name == "OME_Conversion_Collapse":
            # 20 s at 15 fps halves the baked clip size; the engine uses
            # seconds, not frame count.
            frames = 150
            export_fps = 15.0
            step = 6
            bpy.context.scene.render.fps = 15
        action = make_action(arm, rig, name, fn, frames, {}, step=step)
        path = os.path.join(out_dir, name + ".hkx")
        export_action(arm, action, path, frames, fps=export_fps)
        bpy.context.scene.render.fps = 30
        manifest["actions"].append({
            "event": name,
            "file": name + ".hkx",
            "frames": frames + 1,
            "loop": name != "OME_Conversion_Collapse",
            "actors": 1,
        })
        total += 1

    for name, (recv_fn, giver_fn, frames, kwargs) in OTHER_ACTIONS.items():
        for role, fn in (("Receiver", recv_fn), ("Giver", giver_fn)):
            event = f"{name}_{role}"
            action = make_action(arm, rig, event, fn, frames, kwargs)
            path = os.path.join(out_dir, event + ".hkx")
            export_action(arm, action, path, frames)
            manifest["actions"].append(
                {"event": event, "file": event + ".hkx", "frames": frames + 1, "loop": True, "actors": 2, "role": role, "pair": name}
            )
            total += 1

    with open(os.path.join(out_dir, "animations.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print(f"DONE {total} animations in {time.time()-started:.1f}s -> {out_dir}")


if __name__ == "__main__":
    main()
