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


def occlusion_output(tree):
    # The glTF exporter reads ambient occlusion from a group named "glTF Material Output" with an "Occlusion" input.
    group = bpy.data.node_groups.get("glTF Material Output")
    if group is None:
        group = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        group.interface.new_socket("Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
    node = tree.nodes.new("ShaderNodeGroup")
    node.node_tree = group
    return node


# NVIDIA ORCA FBX scenes (Bistro, Emerald Square) pack occlusion / roughness / metalness into the R / G / B
# channels of a "*_Specular" texture. Blender's FBX importer wires that texture to "Specular IOR Level" and
# leaves Metallic at 1, so every exported material was a fully metallic mirror with a constant roughness
# (Bistro's tree trunks rendered like brass). Rewire it as glTF occlusion + metallic-roughness; FBX materials
# without such a texture become dielectric.
if extension == ".fbx":
    packed = plain = 0
    for material in bpy.data.materials:
        if not material.use_nodes:
            continue
        tree = material.node_tree
        bsdf = next((n for n in tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf is None:
            continue
        specular = bsdf.inputs["Specular IOR Level"]
        link = next((l for l in specular.links if l.from_node.type == "TEX_IMAGE" and l.from_node.image
                     and "specular" in l.from_node.image.name.lower()), None)
        if link is None:
            bsdf.inputs["Metallic"].default_value = 0.0
            plain += 1
            continue
        image_node = link.from_node
        tree.links.remove(link)
        specular.default_value = 0.5
        image_node.image.colorspace_settings.name = "Non-Color"
        split = tree.nodes.new("ShaderNodeSeparateColor")
        tree.links.new(image_node.outputs["Color"], split.inputs["Color"])
        tree.links.new(split.outputs["Green"], bsdf.inputs["Roughness"])
        tree.links.new(split.outputs["Blue"], bsdf.inputs["Metallic"])
        tree.links.new(split.outputs["Red"], occlusion_output(tree).inputs["Occlusion"])
        packed += 1
    print("ORCA packed specular materials", packed, "plain", plain)
    # Blender's FBX importer links every base colour texture's alpha to the BSDF Alpha, so the glTF exporter wrote all
    # Bistro / Emerald Square materials as alphaMode BLEND: the engine then alpha-tested every wall and street (non-opaque
    # ray traversal everywhere, no parallax). Keep a cut-out (MASK, Math Round = cutoff 0.5) only when the texture
    # really has transparent texels; otherwise the material is opaque.
    import numpy
    opaque = masked = 0
    for material in bpy.data.materials:
        if not material.use_nodes:
            continue
        tree = material.node_tree
        bsdf = next((n for n in tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf is None or not bsdf.inputs["Alpha"].is_linked:
            continue
        link = bsdf.inputs["Alpha"].links[0]
        source = link.from_socket
        cutout = False
        if link.from_node.type == "TEX_IMAGE" and link.from_node.image and link.from_node.image.channels == 4:
            image = link.from_node.image
            pixels = numpy.empty(len(image.pixels), dtype=numpy.float32)
            image.pixels.foreach_get(pixels)
            alpha = pixels[3::4]
            cutout = alpha.size > 0 and float((alpha < 0.5).mean()) > 0.001
        tree.links.remove(link)
        if cutout:
            clip = tree.nodes.new("ShaderNodeMath")
            clip.operation = "ROUND"
            tree.links.new(source, clip.inputs[0])
            tree.links.new(clip.outputs[0], bsdf.inputs["Alpha"])
            masked += 1
        else:
            bsdf.inputs["Alpha"].default_value = 1.0
            opaque += 1
    print("FBX alpha: opaque", opaque, "cut-out", masked)
    # FBX Visibility = 0 (objects hidden in the source app) imports as hide_viewport, but the glTF exporter still writes
    # them. Zero-Day Measure Seven hides 1708 unscaled helper copies (49 m canisters around the set) that black out the
    # scene. Hidden in the source = not part of the scene.
    hidden = [o for o in bpy.data.objects if o.type == "MESH" and o.hide_viewport]
    for obj in hidden:
        bpy.data.objects.remove(obj, do_unlink=True)
    print("FBX hidden meshes removed:", len(hidden))
    # Some FBX meshes (Zero-Day's emissive accents) have textured materials but no UV layer. Blender shades them at
    # UV (0, 0); the glTF exporter instead writes "texCoord": -1, which is invalid. Give them a zero UV layer.
    no_uv = 0
    for obj in bpy.data.objects:
        if obj.type == "MESH" and not obj.data.uv_layers:
            layer = obj.data.uv_layers.new(name="UVMap")
            layer.data.foreach_set("uv", [0.0] * (2 * len(layer.data)))  # new() may fill per-face 0..1 squares
            no_uv += 1
    print("FBX meshes without UVs given a zero UV layer:", no_uv)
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
