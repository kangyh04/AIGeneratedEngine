# Capsule

`Capsule.gltf` and `Capsule.bin` are a demo asset made in this repository with Blender 5.3.1 by the script below, following
`docs/usage/blender-assets.md`. They have no outside source and no license of their own.

The capsule matches a `Physics::CharacterController` with the default radius 0.4 m and height 1.8 m: a cylinder of 1 m between two
half spheres of 0.4 m, 32 segments around the y axis and 8 rings from the equator to each pole, centered on the origin like the
controller on its game object. Its material has the base color (0.9, 0.45, 0.1), no metal and the roughness 0.5, without textures.

The build converts the files into `Capsule.mesh`, which is changed from the originals.

To make the files again:

```
blender --background --factory-startup --python make_capsule.py -- <this folder>
```

```python
import math
import sys

import bmesh
import bpy

# Usage: blender --background --factory-startup --python make_capsule.py -- <output folder>
output = sys.argv[sys.argv.index("--") + 1]

RADIUS = 0.4          # CharacterController::radius
HALF_CYLINDER = 0.5   # CharacterController::height / 2 - radius
SEGMENTS = 32         # Around the axis.
RINGS = 8             # From the equator to a pole of each half sphere.

bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete()

# Blender's z is up; the export turns it into the y of glTF.
vertices = []
rings = []
for top, sign in ((True, 1.0), (False, -1.0)):
    for ring in range(RINGS):  # From the equator toward the pole, without the pole.
        angle = (ring / RINGS) * (math.pi / 2.0)
        rings.append(len(vertices))
        for segment in range(SEGMENTS):
            around = 2.0 * math.pi * segment / SEGMENTS
            vertices.append((RADIUS * math.cos(angle) * math.cos(around), RADIUS * math.cos(angle) * math.sin(around),
                             sign * (HALF_CYLINDER + RADIUS * math.sin(angle))))
top_pole = len(vertices)
vertices.append((0.0, 0.0, HALF_CYLINDER + RADIUS))
bottom_pole = len(vertices)
vertices.append((0.0, 0.0, -HALF_CYLINDER - RADIUS))

faces = []
def band(lower, upper):
    for segment in range(SEGMENTS):
        following = (segment + 1) % SEGMENTS
        faces.append((lower + segment, lower + following, upper + following, upper + segment))

top_rings = rings[:RINGS]
bottom_rings = rings[RINGS:]
for ring in range(RINGS - 1):
    band(top_rings[ring], top_rings[ring + 1])
    band(bottom_rings[ring + 1], bottom_rings[ring])
band(bottom_rings[0], top_rings[0])  # The cylinder.
for segment in range(SEGMENTS):
    following = (segment + 1) % SEGMENTS
    faces.append((top_rings[-1] + segment, top_rings[-1] + following, top_pole))
    faces.append((bottom_rings[-1] + following, bottom_rings[-1] + segment, bottom_pole))

mesh = bpy.data.meshes.new("Capsule")
mesh.from_pydata(vertices, [], faces)
bm = bmesh.new()
bm.from_mesh(mesh)
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
bm.to_mesh(mesh)
bm.free()
mesh.shade_smooth()

material = bpy.data.materials.new("Capsule")
material.use_backface_culling = True  # Exported as a material that is not double sided, as the engine draws it.
shader = material.node_tree.nodes["Principled BSDF"]
shader.inputs["Base Color"].default_value = (0.9, 0.45, 0.1, 1.0)
shader.inputs["Metallic"].default_value = 0.0
shader.inputs["Roughness"].default_value = 0.5
mesh.materials.append(material)

capsule = bpy.data.objects.new("Capsule", mesh)
bpy.context.collection.objects.link(capsule)
bpy.ops.object.select_all(action='DESELECT')
capsule.select_set(True)
bpy.context.view_layer.objects.active = capsule

bpy.ops.export_scene.gltf(
    filepath=output + "/Capsule.gltf",
    export_format='GLTF_SEPARATE',
    use_selection=True,
    export_apply=True,
    export_yup=True,
    export_tangents=False,
    export_image_format='AUTO',
    export_animations=False,
    export_skins=False,
)
```
