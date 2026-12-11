# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared Blender-side helpers for OMilkEconomy outside-OStim animations.

The functions here assume a Skyrim SE skeleton imported with PyNifly exactly as
documented in Documentation/flujo animaciones.txt:

    read_factory_settings()
    addon_enable("io_scene_nifly")
    import_scene.pynifly_hkx(path, rename_bones=False,
        rename_bones_niftools=False, rotate_bones_pretty=False)

Coordinates are armature-space centimetres. The character faces +Y and the
ground is Z=0. Hands are solved with a two-bone IK so contact points are
explicit instead of guessed Euler rotations.
"""

from __future__ import annotations

import math
from mathutils import Matrix, Quaternion, Vector


SPINE_CHAIN = [
    "NPC Spine [Spn0]",
    "NPC Spine1 [Spn1]",
    "NPC Spine2 [Spn2]",
    "NPC Neck [Neck]",
]

CHEST = "NPC Spine2 [Spn2]"
PELVIS = "NPC Pelvis [Pelv]"
HEAD = "NPC Head [Head]"

# Rest-space landmarks (armature coordinates, cm). They are converted through
# the current pose of CHEST/PELVIS/HEAD, so they follow a bent torso.
NIPPLE_L = (-7.5, 10.0, 95.5)
NIPPLE_R = (7.5, 10.0, 95.5)
CHEST_CENTER = (0.0, 10.0, 95.5)
CROTCH = (0.0, 12.0, 74.0)
MOUTH = (0.0, 7.0, 113.0)
THIGH_L = (-13.0, 0.0, 60.0)
THIGH_R = (13.0, 0.0, 60.0)

# Actor placement used by the paired animations. These are shared with the C++
# playback code (see AnimationPlayback.cpp / docs).
BEHIND_DISTANCE = 16.0
FRONT_DISTANCE = 32.0
FELLATIO_DISTANCE = 35.0


def _side_name(side: str, left: str, right: str) -> str:
    return left if side == "L" else right


class PoseRig:
    def __init__(self, arm):
        self.arm = arm
        self.bones = {b.name: b for b in arm.data.bones}
        self.head0 = {n: b.head_local.copy() for n, b in self.bones.items()}
        self.rest_rot = {n: b.matrix_local.to_quaternion() for n, b in self.bones.items()}
        self.next = {
            "NPC Spine [Spn0]": "NPC Spine1 [Spn1]",
            "NPC Spine1 [Spn1]": "NPC Spine2 [Spn2]",
            "NPC Spine2 [Spn2]": "NPC Neck [Neck]",
            "NPC Neck [Neck]": "NPC Head [Head]",
        }

    # -- low-level posing -------------------------------------------------
    def reset(self):
        for pb in self.arm.pose.bones:
            pb.matrix_basis = Matrix.Identity(4)
        self.update()

    def update(self):
        import bpy

        bpy.context.view_layer.update()

    def set_world(self, name: str, rot: Quaternion, head: Vector | None = None):
        pb = self.arm.pose.bones[name]
        if head is None:
            head = pb.head.copy()
        pb.matrix = Matrix.Translation(head) @ rot.to_matrix().to_4x4()
        self.update()
        return pb

    def body_map(self, name: str):
        pb = self.arm.pose.bones[name]
        return pb.matrix @ pb.bone.matrix_local.inverted()

    def body_point(self, name: str, rest_point) -> Vector:
        return self.body_map(name) @ Vector(rest_point)

    # -- torso / head -----------------------------------------------------
    def aim_chain(self, angles_deg, twist_deg: float = 0.0):
        """Bend the spine by cumulative forward angles (degrees)."""
        for name, ang in zip(SPINE_CHAIN, angles_deg):
            child = self.next[name]
            pb = self.arm.pose.bones[name]
            base = pb.matrix.to_quaternion()
            ch = self.arm.pose.bones[child]
            cur = ch.head - pb.head
            rest_seg = self.head0[child] - self.head0[name]
            q = Quaternion((1, 0, 0), math.radians(-ang))
            if twist_deg:
                q = Quaternion((0, 0, 1), math.radians(twist_deg)) @ q
            desired = q @ rest_seg
            qa = cur.normalized().rotation_difference(desired.normalized())
            self.set_world(name, qa @ base)

    def orient_head(self, angle_deg: float, twist_deg: float = 0.0, lateral_deg: float = 0.0):
        name = HEAD
        pb = self.arm.pose.bones[name]
        base = pb.matrix.to_quaternion()
        q = Quaternion((1, 0, 0), math.radians(-angle_deg))
        if lateral_deg:
            q = Quaternion((0, 1, 0), math.radians(lateral_deg)) @ q
        if twist_deg:
            q = Quaternion((0, 0, 1), math.radians(twist_deg)) @ q
        self.set_world(name, q @ base)

    def aim_neck_head(self, neck_angle_deg: float, head_angle_deg: float):
        # Neck is part of the spine chain; aim its segment then set the head.
        pb = self.arm.pose.bones["NPC Neck [Neck]"]
        base = pb.matrix.to_quaternion()
        child = self.arm.pose.bones[HEAD]
        cur = child.head - pb.head
        rest_seg = self.head0[HEAD] - self.head0["NPC Neck [Neck]"]
        q = Quaternion((1, 0, 0), math.radians(-neck_angle_deg))
        qa = cur.normalized().rotation_difference((q @ rest_seg).normalized())
        self.set_world("NPC Neck [Neck]", qa @ base)
        self.orient_head(head_angle_deg)

    # -- arms -------------------------------------------------------------
    @staticmethod
    def two_bone_ik(shoulder, wrist, a_len, b_len, pole):
        d = wrist - shoulder
        dist = d.length
        dist = max(abs(a_len - b_len) + 0.01, min(a_len + b_len - 0.01, dist))
        dirv = d.normalized()
        p = pole - dirv * pole.dot(dirv)
        if p.length < 1e-5:
            p = Vector((1, 0, 0)) - dirv * dirv.x
        p.normalize()
        cos_a = (a_len * a_len + dist * dist - b_len * b_len) / (2.0 * a_len * dist)
        cos_a = max(-1.0, min(1.0, cos_a))
        sin_a = math.sqrt(max(0.0, 1.0 - cos_a * cos_a))
        elbow = shoulder + dirv * (a_len * cos_a) + p * (a_len * sin_a)
        return elbow, shoulder + dirv * dist

    def solve_arm(self, side: str, target, pole, hand_dir=None, curl: float = 0.0):
        up = _side_name(side, "NPC L UpperArm [LUar]", "NPC R UpperArm [RUar]")
        fo = _side_name(side, "NPC L Forearm [LLar]", "NPC R Forearm [RLar]")
        ha = _side_name(side, "NPC L Hand [LHnd]", "NPC R Hand [RHnd]")
        S = self.arm.pose.bones[up].head.copy()
        Ebase = self.arm.pose.bones[fo].head.copy()
        Wbase = self.arm.pose.bones[ha].head.copy()
        base_u = self.arm.pose.bones[up].matrix.to_quaternion()
        base_f = self.arm.pose.bones[fo].matrix.to_quaternion()
        base_h = self.arm.pose.bones[ha].matrix.to_quaternion()
        a_len = (Ebase - S).length
        b_len = (Wbase - Ebase).length
        E, W = self.two_bone_ik(S, Vector(target), a_len, b_len, Vector(pole))
        q1 = (Ebase - S).normalized().rotation_difference((E - S).normalized())
        self.set_world(up, q1 @ base_u)
        q2 = (q1 @ (Wbase - Ebase)).normalized().rotation_difference((W - E).normalized())
        self.set_world(fo, q2 @ q1 @ base_f)
        if hand_dir is not None:
            finger = _side_name(side, "NPC L Finger10 [LF10]", "NPC R Finger10 [RF10]")
            f0 = self.head0[finger] - self.head0[ha]
            qh = (q2 @ q1 @ f0).normalized().rotation_difference(Vector(hand_dir).normalized())
            self.set_world(ha, qh @ q2 @ q1 @ base_h)
        else:
            self.set_world(ha, q2 @ q1 @ base_h)
        if curl:
            prefix = "L" if side == "L" else "R"
            for i in range(5):
                for seg in range(3):
                    n = f"NPC {side} Finger{i}{seg} [{prefix}F{i}{seg}]"
                    pb = self.arm.pose.bones.get(n)
                    if pb:
                        pb.rotation_quaternion = Quaternion((1, 0, 0), math.radians(curl))
            self.update()

    # -- legs -------------------------------------------------------------
    def squat(self, depth: float = 18.0, thigh_deg: float | None = None, spread: float = 0.0):
        """Lower the pelvis and fold the legs into a deep squat.

        The pelvis translation is intentional: the feet are re-aimed so the
        body reads as a squat, not as a floating actor. The C++ playback code
        keeps the actor root in place; this is a pose-space crouch.
        """
        # NPC COM is the parent of both the pelvis and the spine, so lowering
        # the COM lowers the whole character. The pelvis alone does not move
        # the torso in this skeleton.
        com = self.arm.pose.bones["NPC COM [COM ]"]
        m = com.matrix.copy()
        m.translation += Vector((0, 0, -depth))
        com.matrix = m
        self.update()
        if thigh_deg is None:
            # Keep the feet near the ground: thigh angle from vertical chosen
            # so the knee drop plus the calf length lands the ankle at rest Z.
            pelvis_z = 68.911 - depth
            c = max(0.0, min(1.0, (pelvis_z - 38.0) / 35.0))
            thigh_deg = math.degrees(math.acos(c))
        for side in ("L", "R"):
            thigh = _side_name(side, "NPC L Thigh [LThg]", "NPC R Thigh [RThg]")
            calf = _side_name(side, "NPC L Calf [LClf]", "NPC R Calf [RClf]")
            foot = _side_name(side, "NPC L Foot [Lft ]", "NPC R Foot [Rft ]")
            q = Quaternion((1, 0, 0), math.radians(thigh_deg))
            self.set_world(thigh, q @ self.rest_rot[thigh])
            self.set_world(calf, self.rest_rot[calf])
            self.set_world(foot, self.rest_rot[foot])
        if spread:
            for side in ("L", "R"):
                thigh = _side_name(side, "NPC L Thigh [LThg]", "NPC R Thigh [RThg]")
                pb = self.arm.pose.bones[thigh]
                sign = -1.0 if side == "L" else 1.0
                self.set_world(thigh, Quaternion((0, 1, 0), math.radians(spread * sign)) @ pb.matrix.to_quaternion())

    # -- keyframing -------------------------------------------------------
    def keyframe(self, frame: int):
        for pb in self.arm.pose.bones:
            pb.keyframe_insert("rotation_quaternion", frame=frame, group=pb.name)
            pb.keyframe_insert("location", frame=frame, group=pb.name)

    def all_hand_positions(self):
        return {
            "L": tuple(round(v, 3) for v in self.arm.pose.bones["NPC L Hand [LHnd]"].head),
            "R": tuple(round(v, 3) for v in self.arm.pose.bones["NPC R Hand [RHnd]"].head),
            "head": tuple(round(v, 3) for v in self.arm.pose.bones[HEAD].head),
        }


# ---------------------------------------------------------------------------
# Pose primitives
# ---------------------------------------------------------------------------


def neutral_body(rig: PoseRig, breathe: float = 0.0, forward: float = 0.0, twist: float = 0.0):
    base = [1.0, 2.0, 3.0, 4.0]
    angles = [a + forward + breathe for a in base]
    rig.aim_chain(angles, twist)
    rig.orient_head(4.0 + forward * 0.5, twist * 0.5)


def self_milk_female(rig: PoseRig, phase: float, frame: int):
    breathe = 1.2 * math.sin(2 * math.pi * phase * 2.0)
    neutral_body(rig, breathe=breathe)
    squeeze = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0 - math.pi / 2)
    for side, sign in (("L", -1), ("R", 1)):
        # Hands cup the breasts from the front; squeeze moves them inward and
        # down while the fingers close.
        x = sign * (8.0 - 2.0 * squeeze)
        y = 11.5 + 1.8 * squeeze
        z = 96.0 - 1.0 * squeeze
        target = rig.body_point(CHEST, (x, y, z))
        pole = Vector((sign, -0.45, -1.0))
        rig.solve_arm(side, target, pole, hand_dir=Vector((-sign * 0.35, -1.0, 0.15)), curl=20 + 35 * squeeze)
    return {"squeeze": squeeze}


def self_milk_futa(rig: PoseRig, phase: float, frame: int):
    breathe = 1.2 * math.sin(2 * math.pi * phase * 2.0)
    neutral_body(rig, breathe=breathe, forward=1.5)
    squeeze = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0 - math.pi / 2)
    target = rig.body_point(CHEST, (-8.0 + 2.0 * squeeze, 11.5 + 1.8 * squeeze, 96.0))
    rig.solve_arm("L", target, Vector((-1, -0.45, -1)), hand_dir=Vector((0, -1, 0.1)), curl=20 + 35 * squeeze)
    stroke = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    c = rig.body_point(PELVIS, (0.0, 10.5 + 5.0 * stroke, 75.0 + 2.0 * stroke))
    rig.solve_arm("R", c, Vector((1, -0.4, -1)), hand_dir=Vector((0, 0.6, -1)), curl=55 + 15 * stroke)
    return {"squeeze": squeeze, "stroke": stroke}


def self_milk_futa_penis(rig: PoseRig, phase: float, frame: int):
    """Fusion of the female milk-extraction clip and the male wank clip.

    The torso, breathing and left breast hand come from self_milk_futa; the
    right arm/hand target, stroke phase and curl come from self_milk_male so
    the hand is on the futa penis instead of the vagina.
    """
    # Use the male wank body lean/target for the right arm: with the upright
    # female torso the arm could not reach down to the shaft and the hand
    # hovered above it. The left breast hand still comes from the female clip.
    breathe = 1.2 * math.sin(2 * math.pi * phase * 2.0)
    # Deeper crouch with a forward lower-back/torso bend; the squat keeps
    # the feet at their rest height.
    neutral_body(rig, breathe=breathe, forward=10.0)
    rig.squat(depth=14.0, spread=4.0)
    squeeze = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0 - math.pi / 2)
    target = rig.body_point(CHEST, (-8.0 + 2.0 * squeeze, 11.5 + 1.8 * squeeze, 96.0))
    rig.solve_arm("L", target, Vector((-1, -0.45, -1)),
        hand_dir=Vector((0, -1, 0.1)), curl=20 + 35 * squeeze)
    stroke = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    # Hand contact around X -6, one unit lower. Let the hand follow the
    # forearm instead of forcing a separate wrist direction, so the wrist is
    # straighter and the pose reads less contorted.
    c = rig.body_point(PELVIS, (0.0, 12.0 + 5.0 * stroke, 72.0 + 2.0 * stroke))
    # Fully open the fingers: no finger-bone curl at all; the wrist keeps
    # following the forearm so it does not drop.
    rig.solve_arm("R", c, Vector((1, -0.35, -1)),
        hand_dir=None, curl=0.0)
    return {"squeeze": squeeze, "stroke": stroke}


def self_milk_male(rig: PoseRig, phase: float, frame: int):
    breathe = 1.0 * math.sin(2 * math.pi * phase * 2.0)
    neutral_body(rig, breathe=breathe, forward=4.0)
    stroke = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    c = rig.body_point(PELVIS, (0.0, 10.5 + 5.5 * stroke, 74.5 + 2.5 * stroke))
    rig.solve_arm("R", c, Vector((1, -0.35, -1)), hand_dir=Vector((0, 0.6, -1)), curl=60 + 20 * stroke)
    # Left hand rests on the thigh; keeps the silhouette readable.
    t = rig.body_point(PELVIS, (-13.0, 0.0, 62.0))
    rig.solve_arm("L", t, Vector((-1, 0.2, -1)), hand_dir=Vector((0, 0, -1)), curl=18)
    return {"stroke": stroke}


def self_drink_female(rig: PoseRig, phase: float, frame: int, futa: bool = False):
    suck = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    # Deep forward fold so the mouth comes down to chest height; the head
    # follows the torso instead of staying upright.
    fold = 36.0
    angles = [10.0 + fold, 22.0 + fold * 1.05, 36.0 + fold * 1.15, 58.0 + 3.0 * suck]
    rig.aim_chain(angles)
    rig.orient_head(2.0 * suck)
    mouth = rig.body_point(HEAD, MOUTH)
    for side, sign, rest_nip in (("L", -1, NIPPLE_L), ("R", 1, NIPPLE_R)):
        # Hands sit under the breasts and lift them toward the mouth; they do
        # not reach up to the face. The small upward travel follows the suck.
        nipple = rig.body_point(CHEST, rest_nip)
        target = nipple + Vector((sign * 0.5, 1.5, -3.5 + 2.5 * suck))
        rig.solve_arm(side, target, Vector((sign, -0.4, -1.0)),
            hand_dir=Vector((0, -0.7, 0.7)), curl=30 + 10 * suck)
    return {"suck": suck, "mouth": tuple(round(v, 1) for v in mouth)}


def self_conversion_collapse(rig: PoseRig, phase: float, frame: int):
    """Conversion collapse: the knees buckle and the body drops like a fall
    (accelerating, with a small impact bounce), then it stays on both knees
    with the hands planted and breathes hard for the rest of the 20 s clip."""
    seconds = max(0.0, min(1.0, phase)) * 10.0
    fall_time = 1.3
    t = min(1.0, seconds / fall_time)
    drop_ease = t * t  # gravity: slow start, fast impact
    impact = max(0.0, seconds - fall_time)
    settle = math.exp(-impact * 7.0) * math.sin(impact * 22.0) * 0.045 if impact > 0.0 else 0.0
    body_ease = min(1.0, drop_ease + settle)

    # Heavy breathing starts after the impact and the small settle.
    breath_time = max(0.0, seconds - (fall_time + 0.4))
    breath_gate = min(1.0, breath_time / 0.6)
    breathe = math.sin(2.0 * math.pi * breath_time / 3.4) * 3.4 * breath_gate

    # Kneel: lower the COM until the knees reach the floor, keep the thighs
    # vertical and fold the shins behind. The knees land at z ~= 0.
    com = rig.arm.pose.bones["NPC COM [COM ]"]
    m = com.matrix.copy()
    m.translation += Vector((0.0, 0.0, -33.5 * body_ease))
    com.matrix = m
    rig.update()
    leg_ease = min(1.0, drop_ease)
    for side in ("L", "R"):
        thigh = _side_name(side, "NPC L Thigh [LThg]", "NPC R Thigh [RThg]")
        calf = _side_name(side, "NPC L Calf [LClf]", "NPC R Calf [RClf]")
        foot = _side_name(side, "NPC L Foot [Lft ]", "NPC R Foot [Rft ]")
        rig.set_world(thigh, rig.rest_rot[thigh])
        rig.set_world(calf, Quaternion((1, 0, 0), math.radians(-90.0 * leg_ease)) @ rig.rest_rot[calf])
        rig.set_world(foot, Quaternion((1, 0, 0), math.radians(-70.0 * leg_ease)) @ rig.rest_rot[foot])

    # Fold the torso forward until the shoulders are low enough to plant the
    # hands, then let the chest rise/fall with the breathing.
    lean = 2.2
    angles = [
        8.0 + 22.0 * lean * body_ease + breathe * 0.3,
        14.0 + 30.0 * lean * body_ease + breathe * 0.5,
        20.0 + 38.0 * lean * body_ease + breathe * 0.7,
        24.0 + 44.0 * lean * body_ease + breathe * 0.6,
    ]
    rig.aim_chain(angles)
    rig.orient_head(35.0 * body_ease + breathe * 1.2)

    # Hands go from the hanging position to flat on the floor in front. The
    # target is kept fixed while the torso breathes, so the arms absorb it.
    for side, sign in (("L", -1), ("R", 1)):
        hand = _side_name(side, "NPC L Hand [LHnd]", "NPC R Hand [RHnd]")
        start = rig.arm.pose.bones[hand].head.copy()
        end = Vector((sign * 15.0, 30.0, 2.0))
        target = start.lerp(end, body_ease)
        rig.solve_arm(side, target, Vector((sign, -0.2, -1.0)),
            hand_dir=Vector((0, 1, -0.2)), curl=25 + 10 * body_ease)
    return {"ease": body_ease, "breathe": breathe}


def self_autofellatio(rig: PoseRig, phase: float, frame: int):
    suck = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    # Seated on the ground with the legs forward and spread, torso curled and
    # the head dropped between the knees so the mouth reaches the penis.
    rig.squat(depth=36.0, thigh_deg=82.0, spread=60.0)
    angles = [30.0, 60.0, 95.0, 130.0 + 2.0 * suck]
    rig.aim_chain(angles)
    rig.orient_head(20.0 + 3.0 * suck)
    mouth = rig.body_point(HEAD, MOUTH)
    tip = rig.body_point(PELVIS, (0.0, 19.0, 76.0))
    guide = tip.lerp(mouth, 0.55 + 0.05 * suck)
    rig.solve_arm("R", guide, Vector((1, -0.2, -1)), hand_dir=Vector((0, 1, 0.3)), curl=45 + 10 * suck)
    # Left hand braces on the ground beside the hip.
    rig.solve_arm("L", Vector((-20.0, 26.0, 4.0)), Vector((-1, 0.1, -1)),
        hand_dir=Vector((0, 0, -1)), curl=20)
    return {"suck": suck, "mouth": tuple(round(v, 1) for v in mouth)}


# ---------------------------------------------------------------------------
# Paired poses (each actor is authored independently)
# ---------------------------------------------------------------------------


def other_milk_receiver(rig: PoseRig, phase: float, frame: int, futa: bool = False, male: bool = False):
    breathe = 1.0 * math.sin(2 * math.pi * phase * 2.0)
    neutral_body(rig, breathe=breathe)
    # Arms are held clear of the giver; receiver braces on own thighs.
    for side, sign in (("L", -1), ("R", 1)):
        t = rig.body_point(PELVIS, (sign * 13.0, 0.0, 62.0))
        rig.solve_arm(side, t, Vector((sign, 0.2, -1)), hand_dir=Vector((0, 0, -1)), curl=15)
    return {"breathe": breathe}


def other_milk_giver(rig: PoseRig, phase: float, frame: int, futa: bool = False, male: bool = False):
    squeeze = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0 - math.pi / 2)
    neutral_body(rig, breathe=0.8 * math.sin(2 * math.pi * phase * 2.0), forward=3.0)
    if male:
        target = Vector((0.0, BEHIND_DISTANCE + 12.0, 75.0 + 2.0 * squeeze))
        rig.solve_arm("R", target, Vector((1, -0.3, -1)), hand_dir=Vector((0, 0.5, -1)), curl=55 + 10 * squeeze)
        rig.solve_arm("L", Vector((-7.0, BEHIND_DISTANCE + 10.0, 96.0)), Vector((-1, -0.3, -1)), hand_dir=Vector((0, -1, 0.1)), curl=20)
        return {"squeeze": squeeze}
    if futa:
        rig.solve_arm("L", Vector((-7.0, BEHIND_DISTANCE + 10.0, 96.0)), Vector((-1, -0.35, -1)), hand_dir=Vector((0, -1, 0.1)), curl=30 + 20 * squeeze)
        rig.solve_arm("R", Vector((0.0, BEHIND_DISTANCE + 12.0, 74.0 + 3.0 * squeeze)), Vector((1, -0.35, -1)), hand_dir=Vector((0, 0.5, -1)), curl=55)
        return {"squeeze": squeeze}
    for side, sign in (("L", -1), ("R", 1)):
        target = Vector((sign * 7.0, BEHIND_DISTANCE + 10.0, 96.0 - 1.5 * squeeze))
        rig.solve_arm(side, target, Vector((sign, -0.4, -1)), hand_dir=Vector((0, -1, 0.1)), curl=20 + 30 * squeeze)
    return {"squeeze": squeeze}


def other_drink_receiver(rig: PoseRig, phase: float, frame: int, futa: bool = False, male: bool = False, penis: bool = False):
    """Receiver of a paired drink: leaning into the giver's chest/crotch."""
    suck = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    if penis:
        # Fellatio: a deep squat with a folded torso puts the mouth at the
        # standing giver's crotch (z ~74) while the giver stays upright.
        rig.squat(depth=18.0, spread=5.0)
        angles = [12 + 1.5 * suck, 30 + 2.0 * suck, 52 + 2.5 * suck, 72 + 2.0 * suck]
        rig.aim_chain(angles)
        rig.orient_head(-12.0 - 4.0 * suck)
        for side, sign in (("L", -1), ("R", 1)):
            # Hands brace on the giver's thighs.
            target = Vector((sign * 14.0, 26.0, 60.0))
            rig.solve_arm(side, target, Vector((sign, -0.2, -1)), hand_dir=Vector((0, 1, 0)), curl=20)
        return {"suck": suck}
    # Nipple drink: torso folds until the mouth is at the giver's lifted breast.
    angles = [10 + 1.5 * suck, 22 + 2.5 * suck, 36 + 3.5 * suck, 52 + 4.0 * suck]
    rig.aim_chain(angles)
    rig.orient_head(0.0 + 2.0 * suck)
    # Hands rest on the giver's waist, out in front.
    for side, sign in (("L", -1), ("R", 1)):
        target = Vector((sign * 10.0, 25.0, 88.0))
        rig.solve_arm(side, target, Vector((sign, -0.4, -1)), hand_dir=Vector((0, 1, 0)), curl=15)
    return {"suck": suck}


def other_drink_giver(rig: PoseRig, phase: float, frame: int, futa: bool = False, male: bool = False, penis: bool = False):
    suck = 0.5 + 0.5 * math.sin(2 * math.pi * phase * 2.0)
    if penis:
        # Standing giver; one hand on the receiver's head, one at own hip.
        neutral_body(rig, breathe=0.7 * math.sin(2 * math.pi * phase * 2.0), forward=2.0)
        target = Vector((0.0, FELLATIO_DISTANCE - 27.0, 84.0 + 1.0 * suck))
        rig.solve_arm("R", target, Vector((1, -0.2, -1)), hand_dir=Vector((0, -1, 0)), curl=12)
        rig.solve_arm("L", rig.body_point(PELVIS, (-12.0, 2.0, 64.0)), Vector((-1, 0.2, -1)), hand_dir=Vector((0, 0, -1)), curl=15)
        return {"suck": suck}
    # Nipple drink: hold the breast up with one hand, cradle the receiver's head
    # with the other. Breast target is in the giver's local space.
    neutral_body(rig, breathe=0.7 * math.sin(2 * math.pi * phase * 2.0), forward=-1.0)
    rig.solve_arm("R", Vector((6.0, 12.0, 99.0 + 1.0 * suck)), Vector((1, -0.4, -1)), hand_dir=Vector((0, -1, 0.2)), curl=18)
    rig.solve_arm("L", Vector((-3.0, FRONT_DISTANCE - 21.0, 108.0)), Vector((-1, -0.2, -1)), hand_dir=Vector((0, -1, 0)), curl=10)
    return {"suck": suck}


SELF_ACTIONS = {
    "OME_DrinkSelf_Female": (self_drink_female, 150),
    "OME_DrinkSelf_Futa_Nipple": (self_drink_female, 150),
}

# action: (function, frames, kwargs)
OTHER_ACTIONS = {
    "OME_DrinkOther_Female": (other_drink_receiver, other_drink_giver, 150, {}),
    "OME_DrinkOther_Futa_Nipple": (other_drink_receiver, other_drink_giver, 150, {"futa": True}),
}