# SPDX-License-Identifier: GPL-3.0-or-later
"""Render mannequin previews for the OMilkEconomy animation matrix.

Usage:
    blender -b --python render_previews.py -- <skeleton.hkx> <out_dir> [phase]

This is an authoring aid only; no preview assets ship in the FOMOD.
"""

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
    FRONT_DISTANCE,
    HEAD,
    MOUTH,
    OTHER_ACTIONS,
    PELVIS,
    SELF_ACTIONS,
    PoseRig,
)


def args():
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(argv) < 2:
        raise SystemExit("usage: render_previews.py -- <skeleton.hkx> <out_dir> [phase]")
    return argv[0], argv[1], float(argv[2]) if len(argv) > 2 else 0.5


def import_skeleton(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.preferences.addon_enable(module="io_scene_nifly")
    bpy.ops.import_scene.pynifly_hkx(
        filepath=path, rename_bones=False, rename_bones_niftools=False, rotate_bones_pretty=False
    )
    arm = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
    bpy.context.view_layer.objects.active = arm
    arm.select_set(True)
    return arm


def add_capsule(p1, p2, r, color, name, parent_matrix=Matrix.Identity(4)):
    p1 = parent_matrix @ Vector(p1)
    p2 = parent_matrix @ Vector(p2)
    d = p2 - p1
    if d.length < 0.01:
        return
    bpy.ops.mesh.primitive_cylinder_add(vertices=12, radius=r, depth=d.length, location=(p1 + p2) / 2)
    obj = bpy.context.object
    obj.name = name
    obj.rotation_mode = "QUATERNION"
    obj.rotation_quaternion = Vector((0, 0, 1)).rotation_difference(d.normalized())
    obj.color = color
    for p in (p1, p2):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=16, ring_count=8, radius=r, location=p)
        bpy.context.object.color = color


def add_sphere(p, r, color, name="", parent_matrix=Matrix.Identity(4)):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=18, ring_count=10, radius=r, location=parent_matrix @ Vector(p))
    obj = bpy.context.object
    obj.name = name
    obj.color = color


def proxy(rig, male=False, futa=False, parent=Matrix.Identity(4), tag=""):
    skin = (0.72, 0.55, 0.42, 1)
    cloth = (0.25, 0.35, 0.5, 1)
    p = lambda n: tuple(rig.arm.pose.bones[n].head)
    add_capsule(p(PELVIS), p("NPC Spine1 [Spn1]"), 10, cloth, "pelvis" + tag, parent)
    add_capsule(p("NPC Spine1 [Spn1]"), p("NPC Spine2 [Spn2]"), 11, cloth, "torso" + tag, parent)
    add_capsule(p("NPC Spine2 [Spn2]"), p("NPC Neck [Neck]"), 9, cloth, "chest" + tag, parent)
    add_capsule(p("NPC Neck [Neck]"), p(HEAD), 5, skin, "neck" + tag, parent)
    add_sphere(p(HEAD), 9, skin, "head" + tag, parent)
    if not male:
        for s in (-1, 1):
            loc = rig.body_point("NPC Spine2 [Spn2]", (s * 7.5, 10.0, 95.5))
            add_sphere(tuple(loc), 6.0, skin, "breast" + tag, parent)
    if male or futa:
        base = rig.body_point(PELVIS, (0.0, 8.0, 74.0))
        tip = rig.body_point(PELVIS, (0.0, 19.0, 76.0))
        add_capsule(tuple(base), tuple(tip), 2.2, skin, "penis" + tag, parent)
    for s in ("L", "R"):
        ua = f"NPC {s} UpperArm [{'LUar' if s == 'L' else 'RUar'}]"
        fa = f"NPC {s} Forearm [{'LLar' if s == 'L' else 'RLar'}]"
        ha = f"NPC {s} Hand [{'LHnd' if s == 'L' else 'RHnd'}]"
        add_capsule(p(ua), p(fa), 3.5, skin, "uarm" + tag, parent)
        add_capsule(p(fa), p(ha), 3.0, skin, "farm" + tag, parent)
        add_sphere(p(ha), 3.0, skin, "hand" + tag, parent)
        th = f"NPC {s} Thigh [{'LThg' if s == 'L' else 'RThg'}]"
        ca = f"NPC {s} Calf [{'LClf' if s == 'L' else 'RClf'}]"
        ft = f"NPC {s} Foot [{'Lft ' if s == 'L' else 'Rft '}]"
        add_capsule(p(th), p(ca), 4.5, cloth, "thigh" + tag, parent)
        add_capsule(p(ca), p(ft), 3.5, skin, "calf" + tag, parent)


def render(path, name, side=False, cam_y=260):
    scene = bpy.context.scene
    camloc = (260, 0, 75) if side else (0, cam_y, 75)
    bpy.ops.object.camera_add(location=camloc)
    cam = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = 170
    cam.rotation_euler = (Vector((0, 0, 75)) - Vector(camloc)).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "OBJECT"
    scene.display.shading.show_shadows = True
    scene.render.resolution_x = 512
    scene.render.resolution_y = 768
    if scene.world is None:
        scene.world = bpy.data.worlds.new("World")
    scene.world.color = (0.05, 0.05, 0.06)
    scene.render.filepath = os.path.join(path, name)
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam, do_unlink=True)


def clear_meshes():
    for o in list(bpy.context.scene.objects):
        if o.type == "MESH":
            bpy.data.objects.remove(o, do_unlink=True)


def main():
    skel, out_dir, phase = args()
    os.makedirs(out_dir, exist_ok=True)
    arm = import_skeleton(skel)
    rig = PoseRig(arm)
    # Self actions
    for name, spec in SELF_ACTIONS.items():
        fn, frames = spec[:2]
        clear_meshes()
        rig.reset()
        fn(rig, phase, int(frames * phase) + 1)
        male = name in ("OME_MilkSelf_Male", "OME_DrinkSelf_Male")
        futa = "Futa" in name
        proxy(rig, male=male, futa=futa)
        render(out_dir, name + "_front.png")
        render(out_dir, name + "_side.png", side=True)
        mouth = rig.body_point(HEAD, MOUTH)
        print(name, "head", tuple(round(v, 1) for v in arm.pose.bones[HEAD].head), "mouth", tuple(round(v, 1) for v in mouth), "hands", rig.all_hand_positions())
    # Paired previews: receiver at origin, giver placed per family.
    for name, (recv_fn, giver_fn, frames, kwargs) in OTHER_ACTIONS.items():
        clear_meshes()
        rig.reset()
        recv_fn(rig, phase, int(frames * phase) + 1, **kwargs)
        male = "Male" in name
        futa = "Futa" in name
        proxy(rig, male=male, futa=futa, tag="_r")
        # Save receiver mesh by moving it later? Simpler: build giver in a
        # second armature is out of scope for this quick sheet. Render the
        # receiver alone, which is the contact-sensitive role.
        render(out_dir, name + "_Receiver_front.png")
        render(out_dir, name + "_Receiver_side.png", side=True)
        print(name, "receiver head", tuple(round(v, 1) for v in arm.pose.bones[HEAD].head), "hands", rig.all_hand_positions())
    print("PREVIEWS_DONE", out_dir)


if __name__ == "__main__":
    main()
