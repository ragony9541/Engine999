# VRoid VRM 1.0 (a glTF binary) -> engine GLB: Blender's own glTF importer reads it (VRM extensions ignored),
# face shape keys are cut to the engine's 12 morph targets (renamed to the engine defaults: Blink, MouthOpen, ...),
# then GLB export without sparse shape keys. No VRM add-on needed. MToon shading and spring bones are not carried over.
#   copy Model.vrm Model.glb   (the importer picks the format by extension)
#   blender --background --factory-startup --python Tools/VrmToGlb.py -- Model.glb Model_engine.glb
#   E999Converter Model_engine.glb out/Model.E999
import sys, bpy
args = sys.argv[sys.argv.index("--") + 1:]
source, target = args[0], args[1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=source)
KEEP = {"Fcl_EYE_Close": "Blink", "Fcl_MTH_A": "MouthOpen", "Fcl_MTH_I": "MouthI", "Fcl_MTH_U": "MouthU",
        "Fcl_MTH_E": "MouthE", "Fcl_MTH_O": "MouthO", "Fcl_ALL_Joy": "Joy", "Fcl_ALL_Angry": "Angry",
        "Fcl_ALL_Sorrow": "Sorrow", "Fcl_ALL_Fun": "Fun", "Fcl_ALL_Surprised": "Surprised", "Fcl_EYE_Close_L": "BlinkLeft"}
for obj in [o for o in bpy.data.objects if o.type == "MESH"]:
    keys = obj.data.shape_keys
    if not keys:
        continue
    blocks = list(keys.key_blocks)
    reference = keys.reference_key
    names = [b.name for b in blocks if b != reference]
    print("mesh", obj.name, "shape keys", len(names))
    if len(names) <= 12:
        continue
    kept = 0
    for block in blocks:
        if block == reference:
            continue
        if block.name in KEEP and kept < 12:
            block.name = KEEP[block.name]
            kept += 1
        else:
            obj.shape_key_remove(block)
    print("  kept", kept, [b.name for b in obj.data.shape_keys.key_blocks] if obj.data.shape_keys else [])
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
bones = sum(len(o.data.bones) for o in bpy.data.objects if o.type == "ARMATURE")
print("objects", len(meshes), "bones", bones, "nodes", len(bpy.data.objects))
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_animations=False, export_skins=True,
                          export_morph=True, export_morph_normal=True, export_try_sparse_sk=False, export_yup=True, export_image_format="AUTO")
print("exported", target)
