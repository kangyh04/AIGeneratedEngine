# Hill

`Hill`, `Rock`, `Ball` and `Ring` (each a `.gltf` with its `.bin`) are demo assets made in this repository with Blender 5.3.1 by the
script below, following `docs/usage/blender-assets.md`. They have no outside source and no license of their own. The script makes the
same files each time.

- `Hill`: ground of one mesh, 12 m square around its origin in cells of 0.25 m, its edge at -x at the height of the origin. A round
  hill 1 m high (its triangles at most 25 degrees steep), a mound 1 m high with a flat top and faces of 63 degrees and more, a rim
  0.5 m high along the edges at -z, +z and +x that fades out toward the edge at -x, and a bank 0.5 m high along the edge at -x,
  highest 1.25 m in from it. Its faces point up; edges between faces that bend more than 30 degrees are sharp.
- `Rock`: the convex hull of 42 points around its origin, about 0.6 m wide, with flat faces.
- `Ball`: a sphere of radius 0.25 m around its origin.
- `Ring`: a closed ring lying flat around its origin, 1 m from the center to the middle of its tube of radius 0.3 m.

Their materials have a base color, no metal and a roughness, without textures.

The build converts the files into `Hill.mesh`, `Rock.mesh`, `Ball.mesh` and `Ring.mesh`, which are changed from the originals.

To make the files again:

```
blender --background --factory-startup --python make_hill.py -- <this folder>
```

```python
import math
import random
import sys

import bmesh
import bpy

# Usage: blender --background --factory-startup --python make_hill.py -- <output folder>
output = sys.argv[sys.argv.index("--") + 1]

# The ground, in the x and z of the engine with y up: 12 m square around its origin, its edge at -x at the height of the origin.
HALF = 6.0
CELLS = 48                    # Along each side: 0.25 m.
# A round hill, steepest halfway down at 24 degrees, which the character and the fox walk over.
DOME_X, DOME_Z = -0.5, 1.5
DOME_RADIUS = 3.5
DOME_HEIGHT = 1.0
# A mound with a flat top and faces of 63 degrees, steeper than the character walks up.
MESA_LEFT, MESA_RIGHT = 1.5, 3.5
MESA_BACK, MESA_FRONT = -3.5, -1.5
MESA_HEIGHT = 1.0
MESA_RUN = 0.5
# A rim along the edges at -z, +z and +x, and a bank along the edge at -x, which meets the floor of the character course at the
# height of the origin: they keep in what rolls slowly, and the character walks over them (32 degrees at most, 43 where the bank
# meets the rim in the corners).
RIM_WIDTH = 2.0
RIM_HEIGHT = 0.5
RIM_FADE = 2.0                # The rim fades out toward the edge at -x over this width.
BANK_WIDTH = 2.5              # From the edge at -x; the bank is highest halfway.
BANK_HEIGHT = 0.5

ROCK_RADIUS = 0.3
ROCK_SCALE = (1.0, 0.8, 0.7)  # Blender x, y and z.
ROCK_ROUGHNESS = 0.25         # Of the radius, at random for each vertex.
ROCK_SEED = 7
BALL_RADIUS = 0.25
BALL_SEGMENTS = 32
BALL_RINGS = 16
RING_RADIUS = 1.0             # From the center to the middle of the tube.
RING_TUBE = 0.3
RING_SEGMENTS = 32
RING_TUBE_SEGMENTS = 12


def ease(t):
    t = min(max(t, 0.0), 1.0)
    return 0.5 - 0.5 * math.cos(math.pi * t)


def height(x, z):
    h = 0.0
    r = math.hypot(x - DOME_X, z - DOME_Z)
    if r < DOME_RADIUS:
        h += DOME_HEIGHT * (1.0 - ease(r / DOME_RADIUS))
    inside = min(x - MESA_LEFT, MESA_RIGHT - x, z - MESA_BACK, MESA_FRONT - z)
    h += MESA_HEIGHT * min(max(inside / MESA_RUN, 0.0), 1.0)
    band = max(abs(z) - (HALF - RIM_WIDTH), x - (HALF - RIM_WIDTH), 0.0) / RIM_WIDTH
    h += RIM_HEIGHT * ease(band) * ease((x + HALF) / RIM_FADE)
    bank = (x + HALF) / BANK_WIDTH
    if bank < 1.0:
        h += BANK_HEIGHT * ease(2.0 * bank if bank < 0.5 else 2.0 - 2.0 * bank)
    return h


def material(name, color, roughness):
    result = bpy.data.materials.new(name)
    result.use_backface_culling = True  # Exported as a material that is not double sided, as the engine draws it.
    shader = result.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (*color, 1.0)
    shader.inputs["Metallic"].default_value = 0.0
    shader.inputs["Roughness"].default_value = roughness
    return result


def add_object(name, vertices, faces, surface, smooth):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    mesh.validate()
    if smooth:
        mesh.shade_smooth()
        mesh.set_sharp_from_angle(angle=math.radians(30.0))
    mesh.materials.append(surface)
    result = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(result)
    return result


def export(target):
    bpy.ops.object.select_all(action='DESELECT')
    target.select_set(True)
    bpy.context.view_layer.objects.active = target
    bpy.ops.export_scene.gltf(
        filepath=output + "/" + target.name + ".gltf",
        export_format='GLTF_SEPARATE',
        use_selection=True,
        export_apply=True,
        export_yup=True,
        export_tangents=False,
        export_image_format='AUTO',
        export_animations=False,
        export_skins=False,
    )


bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete()

# Blender's z is up and its y is the -z of the engine; the export turns them into the y and z of glTF.
step = 2.0 * HALF / CELLS
ground_vertices = []
for k in range(CELLS + 1):  # Along Blender y.
    for i in range(CELLS + 1):
        x = -HALF + i * step
        y = -HALF + k * step
        ground_vertices.append((x, y, height(x, -y)))
ground_faces = []
for k in range(CELLS):
    for i in range(CELLS):
        corner = k * (CELLS + 1) + i
        # Counterclockwise seen from above.
        ground_faces.append((corner, corner + 1, corner + CELLS + 2))
        ground_faces.append((corner, corner + CELLS + 2, corner + CELLS + 1))
hill = add_object("Hill", ground_vertices, ground_faces, material("Hill", (0.32, 0.42, 0.2), 0.9), True)
assert all(polygon.normal.z > 0.0 for polygon in hill.data.polygons)

# The convex hull of the corners of a sphere of 42 corners, each moved in or out at random and the whole stretched.
sphere = bmesh.new()
bmesh.ops.create_icosphere(sphere, subdivisions=2, radius=ROCK_RADIUS)
noise = random.Random(ROCK_SEED)
bm = bmesh.new()
for vertex in sphere.verts:
    point = vertex.co * (1.0 + ROCK_ROUGHNESS * (noise.random() - 0.5))
    bm.verts.new((point.x * ROCK_SCALE[0], point.y * ROCK_SCALE[1], point.z * ROCK_SCALE[2]))
sphere.free()
hull = bmesh.ops.convex_hull(bm, input=bm.verts)
bmesh.ops.delete(bm, geom=hull["geom_interior"] + hull["geom_unused"], context='VERTS')
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
rock_vertices = [tuple(vertex.co) for vertex in bm.verts]
bm.verts.index_update()
rock_faces = [tuple(vertex.index for vertex in face.verts) for face in bm.faces]
bm.free()
rock = add_object("Rock", rock_vertices, rock_faces, material("Rock", (0.42, 0.4, 0.37), 0.8), False)

ball_vertices = [(0.0, 0.0, BALL_RADIUS), (0.0, 0.0, -BALL_RADIUS)]
for ring in range(1, BALL_RINGS):
    polar = math.pi * ring / BALL_RINGS
    for segment in range(BALL_SEGMENTS):
        around = 2.0 * math.pi * segment / BALL_SEGMENTS
        ball_vertices.append((BALL_RADIUS * math.sin(polar) * math.cos(around), BALL_RADIUS * math.sin(polar) * math.sin(around),
                              BALL_RADIUS * math.cos(polar)))
ball_faces = []
def ring_vertex(ring, segment):
    return 2 + (ring - 1) * BALL_SEGMENTS + segment % BALL_SEGMENTS
for segment in range(BALL_SEGMENTS):
    ball_faces.append((0, ring_vertex(1, segment), ring_vertex(1, segment + 1)))
    ball_faces.append((1, ring_vertex(BALL_RINGS - 1, segment + 1), ring_vertex(BALL_RINGS - 1, segment)))
    for ring in range(1, BALL_RINGS - 1):
        ball_faces.append((ring_vertex(ring, segment), ring_vertex(ring + 1, segment), ring_vertex(ring + 1, segment + 1),
                           ring_vertex(ring, segment + 1)))
ball = add_object("Ball", ball_vertices, ball_faces, material("Ball", (0.15, 0.35, 0.85), 0.4), True)

ring_vertices = []
for segment in range(RING_SEGMENTS):
    around = 2.0 * math.pi * segment / RING_SEGMENTS
    for tube in range(RING_TUBE_SEGMENTS):
        angle = 2.0 * math.pi * tube / RING_TUBE_SEGMENTS
        reach = RING_RADIUS + RING_TUBE * math.cos(angle)
        ring_vertices.append((reach * math.cos(around), reach * math.sin(around), RING_TUBE * math.sin(angle)))
ring_faces = []
for segment in range(RING_SEGMENTS):
    for tube in range(RING_TUBE_SEGMENTS):
        def at(s, t):
            return (s % RING_SEGMENTS) * RING_TUBE_SEGMENTS + t % RING_TUBE_SEGMENTS
        ring_faces.append((at(segment, tube), at(segment + 1, tube), at(segment + 1, tube + 1), at(segment, tube + 1)))
ring = add_object("Ring", ring_vertices, ring_faces, material("Ring", (0.8, 0.12, 0.1), 0.5), True)

# Faces point out of the closed meshes: the center of each is farther from the middle of the mesh, or of the tube, along its normal.
for polygon in ball.data.polygons:
    assert polygon.normal.dot(polygon.center) > 0.0
for polygon in rock.data.polygons:
    assert polygon.normal.dot(polygon.center) > 0.0
for polygon in ring.data.polygons:
    middle = polygon.center.copy()
    middle.z = 0.0
    middle = middle.normalized() * RING_RADIUS
    assert polygon.normal.dot(polygon.center - middle) > 0.0

for target in (hill, rock, ball, ring):
    export(target)
```
