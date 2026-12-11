import os
import sys

import bpy

HERE = r"C:\se modding\desarrollo\OMilkEconomy\tools\animations"
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import generate_animations as ga  # noqa: E402
from ome_anim_lib import SELF_ACTIONS  # noqa: E402

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
skeleton, out_dir = argv[0], argv[1]
os.makedirs(out_dir, exist_ok=True)

arm = ga.import_skeleton(skeleton)
rig = ga.PoseRig(arm)
name = "OME_Conversion_Collapse"
fn, frames = SELF_ACTIONS[name]
bpy.context.scene.render.fps = 15
action = ga.make_action(arm, rig, name, fn, 150, {}, step=6)
path = os.path.join(out_dir, name + ".hkx")
ga.export_action(arm, action, path, 150, fps=15.0)
print("REGEN_DONE", path, os.path.getsize(path))
