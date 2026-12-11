# SPDX-License-Identifier: GPL-3.0-or-later
"""Render paired mannequin previews (receiver + giver in shared space)."""

from __future__ import annotations

import math
import os
import sys

import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

from ome_anim_lib import (  # noqa: E402
    BEHIND_DISTANCE,
    FELLATIO_DISTANCE,
    FRONT_DISTANCE,
    HEAD,
    OTHER_ACTIONS,
    PELVIS,
    PoseRig,
)
from render_previews import add_capsule, add_sphere, clear_meshes, import_skeleton  # noqa: E402


def args():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(argv) < 2:
        raise SystemExit("usage: render_pair_previews.py -- <skeleton.hkx> <out_dir> [phase]")
    return argv[0], argv[1], float(argv[2]) if len(argv) > 2 else 0.5


def proxy(rig, parent, male=False, futa=False):
    skin = (0.72, 0.55, 0.42, 1)
    cloth = (0.25, 0.35, 0.5, 1)
    p = lambda n: tuple(rig.arm.pose.bones[n].head)
    add_capsule(p(PELVIS), p("NPC Spine1 [Spn1]"), 10, cloth, "pelvis", parent)
    add_capsule(p("NPC Spine1 [Spn1]"), p("NPC Spine2 [Spn2]"), 11, cloth, "torso", parent)
    add_capsule(p("NPC Spine2 [Spn2]"), p("NPC Neck [Neck]"), 9, cloth, "chest", parent)
    add_capsule(p("NPC Neck [Neck]"), p(HEAD), 5, skin, "neck", parent)
    add_sphere(p(HEAD), 9, skin, "head", parent)
    if not male:
        for s in (-1, 1):
            add_sphere(tuple(rig.body_point("NPC Spine2 [Spn2]", (s * 7.5, 10.0, 95.5))), 6.0, skin, "breast", parent)
    if male or futa:
        add_capsule(tuple(rig.body_point(PELVIS, (0, 8, 74))), tuple(rig.body_point(PELVIS, (0, 19, 76))), 2.2, skin, "penis", parent)
    for s in ("L", "R"):
        ua = f"NPC {s} UpperArm [{'LUar' if s == 'L' else 'RUar'}]"
        fa = f"NPC {s} Forearm [{'LLar' if s == 'L' else 'RLar'}]"
        ha = f"NPC {s} Hand [{'LHnd' if s == 'L' else 'RHnd'}]"
        add_capsule(p(ua), p(fa), 3.5, skin, "uarm", parent)
        add_capsule(p(fa), p(ha), 3.0, skin, "farm", parent)
        add_sphere(p(ha), 3.0, skin, "hand", parent)
        th = f"NPC {s} Thigh [{'LThg' if s == 'L' else 'RThg'}]"
        ca = f"NPC {s} Calf [{'LClf' if s == 'L' else 'RClf'}]"
        ft = f"NPC {s} Foot [{'Lft ' if s == 'L' else 'Rft '}]"
        add_capsule(p(th), p(ca), 4.5, cloth, "thigh", parent)
        add_capsule(p(ca), p(ft), 3.5, skin, "calf", parent)


def render(path, name, camloc, target=(0, 10, 75), scale=190):
    scene = bpy.context.scene
    bpy.ops.object.camera_add(location=camloc)
    cam = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = scale
    cam.rotation_euler = (Vector(target) - Vector(camloc)).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "OBJECT"
    scene.display.shading.show_shadows = True
    scene.render.resolution_x = 768
    scene.render.resolution_y = 768
    if scene.world is None:
        scene.world = bpy.data.worlds.new("World")
    scene.world.color = (0.05, 0.05, 0.06)
    scene.render.filepath = os.path.join(path, name)
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam, do_unlink=True)


def main():
    skel, out_dir, phase = args()
    os.makedirs(out_dir, exist_ok=True)
    arm = import_skeleton(skel)
    recv = PoseRig(arm)
    giver_arm = arm.copy()
    giver_arm.data = arm.data.copy()
    giver_arm.name = "Giver"
    bpy.context.collection.objects.link(giver_arm)
    giver_arm.animation_data_clear()
    giver = PoseRig(giver_arm)

    for name, (recv_fn, giver_fn, frames, kwargs) in OTHER_ACTIONS.items():
        clear_meshes()
        # reset and pose receiver
        recv.reset()
        recv_fn(recv, phase, int(frames * phase) + 1, **kwargs)
        # reset giver and place
        giver.reset()
        giver_fn(giver, phase, int(frames * phase) + 1, **kwargs)
        if name.startswith("OME_MilkOther"):
            giver_arm.location = (0, -BEHIND_DISTANCE, 0)
            giver_arm.rotation_euler = (0, 0, 0)
        else:
            giver_arm.location = (0, FELLATIO_DISTANCE if "Penis" in name or "Male" in name else FRONT_DISTANCE, 0)
            giver_arm.rotation_euler = (0, 0, math.pi)
        bpy.context.view_layer.update()

        male = "Male" in name
        futa = "Futa" in name
        proxy(recv, arm.matrix_world, male=male, futa=futa)
        proxy(giver, giver_arm.matrix_world, male=male, futa=futa)
        # side view is the informative one; 3/4 catches arm intersections
        side = Vector((220, 20, 80))
        render(out_dir, name + "_pair_side.png", side, target=(0, 8, 65), scale=200)
        three_q = Vector((180, 180, 90))
        render(out_dir, name + "_pair_3q.png", three_q, target=(0, 8, 65), scale=200)
        print(
            name,
            "recv head", tuple(round(v, 1) for v in arm.pose.bones[HEAD].head),
            "giver head", tuple(round(v, 1) for v in giver_arm.pose.bones[HEAD].head),
            "recv hands", recv.all_hand_positions(),
            "giver hands", giver.all_hand_positions(),
        )
    print("PAIR_PREVIEWS_DONE", out_dir)


if __name__ == "__main__":
    main()
