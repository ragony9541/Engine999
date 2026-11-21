# VRoid VRM 1.0 (a glTF binary) -> engine GLB: Blender's own glTF importer reads it (VRM extensions ignored),
# face shape keys are cut to the engine's 12 morph targets (renamed to the engine defaults: Blink, MouthOpen, ...),
# then GLB export without sparse shape keys. No VRM add-on needed. MToon shading and spring bones are not carried over.
#   copy Model.vrm Model.glb   (the importer picks the format by extension)
#   blender --background --factory-startup --python Tools/VrmToGlb.py -- Model.glb Model_engine.glb
#   E999Converter Model_engine.glb out/Model.E999
# --stocking adds a 'Stocking' part: the body's leg faces below mid-thigh, copied 4 mm outwards with a dark fabric
# material and the same skin weights, for cloth.attach(..., part:) demos (the stocking pulled off the leg).
import sys, bpy, bmesh
args = sys.argv[sys.argv.index("--") + 1:]
source, target = args[0], args[1]
stocking = "--stocking" in args[2:]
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
if stocking:
    armature = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    LEG = ("UpperLeg", "LowerLeg", "Foot", "Toe")
    def leg_groups(o):
        return {g.index for g in o.vertex_groups if any(k in g.name for k in LEG)}
    def leg_count(o):
        found = leg_groups(o)
        return sum(1 for v in o.data.vertices if sum(g.weight for g in v.groups if g.group in found) >= 0.9)
    body = max((o for o in bpy.data.objects if o.type == "MESH"), key=leg_count)  # every VRoid mesh lists all bones
    groups = leg_groups(body)
    uppers = [b for b in armature.data.bones if "UpperLeg" in b.name]
    hip = max((armature.matrix_world @ b.head_local).z for b in uppers)
    knee = max((armature.matrix_world @ b.head_local).z for b in armature.data.bones if "LowerLeg" in b.name)
    top = knee + (hip - knee) * 0.45
    world = body.matrix_world
    def leg(v):
        return sum(g.weight for g in v.groups if g.group in groups) >= 0.9 and (world @ v.co).z < top
    inside = [leg(v) for v in body.data.vertices]
    # bare-skin leg faces only (VRoid bodies carry the shoes and bottoms in the same mesh)
    skin = {i for i, m in enumerate(body.data.materials) if m and "SKIN" in m.name.upper()}
    keep = [(not skin or p.material_index in skin) and all(inside[i] for i in p.vertices) for p in body.data.polygons]
    print("stocking faces", sum(keep), "of", len(keep), "below z", round(top, 3))
    if not any(keep):
        raise SystemExit("No leg faces found for --stocking")
    part = body.copy()
    part.data = body.data.copy()
    part.name = part.data.name = "Stocking"
    bpy.context.scene.collection.objects.link(part)
    if part.data.shape_keys:
        part.shape_key_clear()
    mesh = bmesh.new()
    mesh.from_mesh(part.data)
    mesh.faces.ensure_lookup_table()
    bmesh.ops.delete(mesh, geom=[f for f, k in zip(mesh.faces, keep) if not k], context="FACES")
    bmesh.ops.remove_doubles(mesh, verts=mesh.verts, dist=0.0005)
    mesh.normal_update()
    for v in mesh.verts:
        v.co += v.normal * 0.004
    mesh.to_mesh(part.data)
    mesh.free()
    fabric = bpy.data.materials.new("Stocking")
    fabric.use_nodes = True
    shader = fabric.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (0.025, 0.025, 0.03, 1)
    shader.inputs["Roughness"].default_value = 0.5
    part.data.materials.clear()
    part.data.materials.append(fabric)
    for polygon in part.data.polygons:
        polygon.material_index = 0
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
bones = sum(len(o.data.bones) for o in bpy.data.objects if o.type == "ARMATURE")
print("objects", len(meshes), "bones", bones, "nodes", len(bpy.data.objects))
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_animations=False, export_skins=True,
                          export_morph=True, export_morph_normal=True, export_try_sparse_sk=False, export_yup=True, export_image_format="AUTO")
print("exported", target)
