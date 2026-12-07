"""Build blend_files/polyhaven_test.blend from CC0 Poly Haven models.

Run: /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup -P tools/create_polyhaven_fixture.py

Downloads 1k glTF bundles into blend_files/polyhaven/ (cached), imports them, and
rewires each material so every map feeds the Principled BSDF directly, because the
live-link exporter only follows a direct Image Texture -> socket link.
"""
import json
import os
import urllib.request

import bpy
from mathutils import Vector

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(REPO, "blend_files", "polyhaven")
OUT = os.path.join(REPO, "blend_files", "polyhaven_test.blend")
RES = "1k"
UA = {"User-Agent": "live-link-fixture-script"}

# Chosen for material coverage: polished metal, brass, smooth dielectric, mixed props.
ASSETS = [
    "ornate_mirror_01",
    "brass_goblets",
    "marble_bust_01",
    "vintage_video_camera",
    "boombox",
]


def fetch(url, dest):
    if os.path.exists(dest):
        return dest
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with urllib.request.urlopen(urllib.request.Request(url, headers=UA)) as r:
        data = r.read()
    with open(dest + ".part", "wb") as f:
        f.write(data)
    os.replace(dest + ".part", dest)
    return dest


def all_urls(node):
    """Every file URL anywhere in a Poly Haven /files listing."""
    if isinstance(node, dict):
        if "url" in node:
            yield node["url"]
        for v in node.values():
            yield from all_urls(v)


def download_asset(asset):
    files = json.loads(urllib.request.urlopen(
        urllib.request.Request(f"https://api.polyhaven.com/files/{asset}", headers=UA)).read())
    adir = os.path.join(CACHE, asset)
    gltf = files["gltf"][RES]["gltf"]
    for rel, entry in gltf["include"].items():
        fetch(entry["url"], os.path.join(adir, rel))
    gltf_path = fetch(gltf["url"], os.path.join(adir, os.path.basename(gltf["url"])))

    # The glTF packs rough/metal into channels of one texture ("arm", or a lone
    # "rough"); fetch the standalone maps so each can link straight into the BSDF.
    # Poly Haven spells them rough|roughness and metal|metallic depending on asset.
    by_name = {os.path.basename(u): u for u in all_urls(files)}
    for rel in gltf["include"]:
        if not rel.startswith("textures/"):
            continue
        prefix, kind, _ = os.path.basename(rel).rsplit("_", 2)
        if kind not in ("arm", "rough"):
            continue
        for canonical, spellings in (("rough", ("rough", "roughness")), ("metal", ("metal", "metallic"))):
            for spelling in spellings:
                url = by_name.get(f"{prefix}_{spelling}_{RES}.jpg")
                if url:
                    fetch(url, os.path.join(adir, "textures", f"{prefix}_{canonical}_{RES}.jpg"))
                    break
    return gltf_path


def image_node(nodes, path, non_color):
    node = nodes.new("ShaderNodeTexImage")
    node.image = bpy.data.images.load(path, check_existing=True)
    if non_color:
        node.image.colorspace_settings.name = "Non-Color"
    return node


def rewire(material, tex_dir):
    """Replace the importer's Separate Color (arm) wiring with direct rough/metal links."""
    nt = material.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return
    bsdf.name = "Principled BSDF"  # exporter looks the node up by this exact name

    # Importer wiring: Image -> Separate Color -> Roughness; find that source image.
    rough_in = bsdf.inputs["Roughness"]
    sep = rough_in.links[0].from_node if rough_in.is_linked else None
    if sep is None or sep.type != "SEPARATE_COLOR" or not sep.inputs[0].is_linked:
        return
    src = os.path.basename(sep.inputs[0].links[0].from_node.image.filepath)
    prefix = src.rsplit("_", 2)[0]
    for kind, socket in (("rough", "Roughness"), ("metal", "Metallic")):
        path = os.path.join(tex_dir, f"{prefix}_{kind}_{RES}.jpg")
        for link in list(bsdf.inputs[socket].links):
            nt.links.remove(link)
        if os.path.exists(path):
            nt.links.new(image_node(nt.nodes, path, True).outputs["Color"], bsdf.inputs[socket])
        elif kind == "metal":
            bsdf.inputs[socket].default_value = 0.0


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene

    x = 0.0
    for asset in ASSETS:
        gltf_path = download_asset(asset)
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=gltf_path)
        new = [o for o in bpy.data.objects if o not in before]
        roots = [o for o in new if o.parent is None]

        for mat in {s.material for o in new for s in getattr(o, "material_slots", []) if s.material}:
            rewire(mat, os.path.join(os.path.dirname(gltf_path), "textures"))

        # Lay assets out left-to-right using their world-space bounds.
        bpy.context.view_layer.update()
        xs = [(o.matrix_world @ Vector(c)).x
              for o in new if o.type == "MESH" for c in o.bound_box]
        width = max(xs) - min(xs)
        for r in roots:
            r.location.x += x - min(xs)
        x += width + 0.3

    bpy.ops.mesh.primitive_plane_add(size=1, location=(x / 2 - 0.15, 0, 0))
    ground = bpy.context.object
    ground.name = "Ground"
    ground.scale = (x + 2, 4, 1)
    gmat = bpy.data.materials.new("Ground")
    gmat.use_nodes = True
    gmat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.18, 0.18, 0.18, 1)
    gmat.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.8
    ground.data.materials.append(gmat)

    bpy.ops.object.light_add(type="SUN", rotation=(0.8, 0.2, 0.6))
    bpy.context.object.data.energy = 4.0

    bpy.ops.object.camera_add(location=(x / 2, -5.5, 1.4), rotation=(1.38, 0, 0))
    scene.camera = bpy.context.object

    # The game follows Blender's 3D viewport, not scene.camera: save every 3D view
    # looking through the camera's pose.
    cam = scene.camera
    bpy.context.view_layer.update()
    focus = 4.0
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == "VIEW_3D":
                r3d = area.spaces.active.region_3d
                r3d.view_perspective = "PERSP"
                r3d.view_rotation = cam.matrix_world.to_quaternion()
                r3d.view_distance = focus
                r3d.view_location = cam.matrix_world @ Vector((0, 0, -focus))

    # Flat gray world so metals have something to reflect in Blender's viewport.
    scene.world = bpy.data.worlds.new("World")
    scene.world.color = (0.4, 0.4, 0.4)

    bpy.ops.file.pack_all()  # importer packs its images; keep the .blend self-contained
    bpy.ops.wm.save_as_mainfile(filepath=OUT, relative_remap=True)
    print("Saved", OUT)


if __name__ == "__main__":
    main()
