# Converts a large test scene (glTF / FBX) into one self-contained GLB for E999Converter.
#   blender --background --factory-startup --python Tools/BlenderToGlb.py -- <input> <output.glb> [max texture size, default 2048]
# Used for the free benchmark scenes in out/testassets (Intel Sponza, Amazon Lumberyard Bistro).
import sys, os, bpy

args = sys.argv[sys.argv.index("--") + 1:]
source, target = os.path.abspath(args[0]), os.path.abspath(args[1])
limit = int(args[2]) if len(args) > 2 else 2048
bpy.ops.wm.read_factory_settings(use_empty=True)
extension = os.path.splitext(source)[1].lower()
if extension in (".gltf", ".glb"):
    bpy.ops.import_scene.gltf(filepath=source)
elif extension == ".fbx":
    bpy.ops.import_scene.fbx(filepath=source)
else:
    raise SystemExit("Unsupported input: " + source)
# Textures above the limit are halved until they fit (4K sources would make multi-GB GLBs).
for image in bpy.data.images:
    if image.size[0] > limit or image.size[1] > limit:
        scale = limit / max(image.size[0], image.size[1])
        image.scale(max(1, int(image.size[0] * scale)), max(1, int(image.size[1] * scale)))
# Embedded images: Blender packs every texture it loaded (including DDS) so the GLB is self-contained.
try:
    bpy.ops.file.pack_all()
except RuntimeError as error:
    print("pack_all:", error)
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
triangles = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in meshes)
print("objects", len(meshes), "triangles", triangles, "images", len(bpy.data.images))
os.makedirs(os.path.dirname(target), exist_ok=True)
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_image_format="AUTO", export_apply=True, export_yup=True)
print("exported", target, os.path.getsize(target) // (1024 * 1024), "MB")
