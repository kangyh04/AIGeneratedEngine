# Meadow

`Ground`, `Grass` and `Pebble` (each a `.gltf` with its `.bin`) are demo assets made in this repository with Blender 5.3.1 by the
first script below, following `docs/usage/blender-assets.md`. `Assets/Levels/Meadow.json`, the level of the meadow demo, is made by
the second script with Python 3. They have no outside source and no license of their own. The scripts make the same files each time.

- `Ground`: a square around its origin, facing up.
- `Grass`: a tuft of blades around its origin, narrowing to their tips and leaning out, each with a front and a back of its own.
- `Pebble`: the convex hull of 12 points around its origin, flattened, with flat faces.

Their materials have a base color, no metal and a roughness, without textures.

The level puts the meadow behind the floor of the character course and level with it, all of its game objects inactive: the
ground, a box collider under it, and game objects whose objects (`Scene::MeshInstances`) are tufts of grass that cast no shadows,
pebbles along a winding path, and rocks of `Meshes/Hill/Rock.mesh` with convex mesh colliders, and balls with rigidbodies above
some of the rocks. The numbers, sizes and places are the constants of the script. Each array of vectors has one vector to a line.

The build converts the meshes into `Ground.mesh`, `Grass.mesh` and `Pebble.mesh`, and in Release the level into binary JSON.

To make the files again:

```
blender --background --factory-startup --python make_meadow.py -- <this folder>
python make_meadow_level.py <Assets/Levels/Meadow.json>
```

```python
import math
import random
import sys

import bmesh
import bpy

# Usage: blender --background --factory-startup --python make_meadow.py -- <output folder>
output = sys.argv[sys.argv.index("--") + 1]

GROUND_HALF = 24.0            # A square of 48 m around its origin.
BLADES = 3                    # Of a tuft, turned evenly around its origin.
BLADE_HEIGHT = 0.3
BLADE_WIDTH = 0.04            # At the root; the blade narrows to its tip.
BLADE_LEAN = 0.08             # Of the tip, away from the middle of the tuft.
BLADE_SPREAD = 0.03           # Of the root, away from the middle of the tuft.
PEBBLE_RADIUS = 0.06
PEBBLE_SCALE = (1.0, 0.8, 0.5)  # Blender x, y and z.
PEBBLE_ROUGHNESS = 0.3        # Of the radius, at random for each vertex.
PEBBLE_SEED = 3


def material(name, color, roughness):
    result = bpy.data.materials.new(name)
    result.use_backface_culling = True  # Exported as a material that is not double sided, as the engine draws it.
    shader = result.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (*color, 1.0)
    shader.inputs["Metallic"].default_value = 0.0
    shader.inputs["Roughness"].default_value = roughness
    return result


def add_object(name, vertices, faces, surface):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    mesh.validate()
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
ground = add_object("Ground", [(-GROUND_HALF, -GROUND_HALF, 0.0), (GROUND_HALF, -GROUND_HALF, 0.0), (GROUND_HALF, GROUND_HALF, 0.0),
                               (-GROUND_HALF, GROUND_HALF, 0.0)], [(0, 1, 2, 3)], material("Ground", (0.3, 0.24, 0.15), 0.95))

# Each blade has a front and a back of their own vertices, as the engine draws front faces only.
grass_vertices = []
grass_faces = []
for blade in range(BLADES):
    angle = 2.0 * math.pi * blade / BLADES
    out = (math.cos(angle), math.sin(angle))     # Away from the middle, in Blender x and y.
    side = (-out[1], out[0])                     # Across the blade.
    outline = [(-0.5, 0.0, 0.0), (0.5, 0.0, 0.0), (-0.3, 0.5, 0.35), (0.3, 0.5, 0.35), (0.0, 1.0, 1.0)]  # Across, up, out.
    points = []
    for across, up, lean in outline:
        reach = BLADE_SPREAD + BLADE_LEAN * lean
        points.append((out[0] * reach + side[0] * across * BLADE_WIDTH, out[1] * reach + side[1] * across * BLADE_WIDTH,
                       BLADE_HEIGHT * up))
    for back in (False, True):
        first = len(grass_vertices)
        grass_vertices.extend(points)
        triangles = [(0, 1, 3), (0, 3, 2), (2, 3, 4)]
        for a, b, c in triangles:
            grass_faces.append((first + a, first + c, first + b) if back else (first + a, first + b, first + c))
grass = add_object("Grass", grass_vertices, grass_faces, material("Grass", (0.22, 0.45, 0.12), 0.8))

# The convex hull of the corners of a coarse sphere, each moved in or out at random and the whole flattened.
sphere = bmesh.new()
bmesh.ops.create_icosphere(sphere, subdivisions=1, radius=PEBBLE_RADIUS)
noise = random.Random(PEBBLE_SEED)
bm = bmesh.new()
for vertex in sphere.verts:
    point = vertex.co * (1.0 + PEBBLE_ROUGHNESS * (noise.random() - 0.5))
    bm.verts.new((point.x * PEBBLE_SCALE[0], point.y * PEBBLE_SCALE[1], point.z * PEBBLE_SCALE[2]))
sphere.free()
hull = bmesh.ops.convex_hull(bm, input=bm.verts)
bmesh.ops.delete(bm, geom=hull["geom_interior"] + hull["geom_unused"], context='VERTS')
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
pebble_vertices = [tuple(vertex.co) for vertex in bm.verts]
bm.verts.index_update()
pebble_faces = [tuple(vertex.index for vertex in face.verts) for face in bm.faces]
bm.free()
pebble = add_object("Pebble", pebble_vertices, pebble_faces, material("Pebble", (0.5, 0.48, 0.44), 0.7))

# Faces point up, out of the pebble, and to either side of each blade, one face of each pair to each side.
assert all(polygon.normal.z > 0.0 for polygon in ground.data.polygons)
for polygon in pebble.data.polygons:
    assert polygon.normal.dot(polygon.center) > 0.0
normals = [polygon.normal for polygon in grass.data.polygons]
assert len(normals) == BLADES * 2 * 3
for blade in range(BLADES):
    for triangle in range(3):
        front = normals[blade * 6 + triangle]
        back = normals[blade * 6 + 3 + triangle]
        assert front.dot(back) < -0.99

for target in (ground, grass, pebble):
    export(target)
```

```python
import json
import math
import random
import sys

# Usage: python make_meadow_level.py <output file>
output = sys.argv[1]

ORIGIN = (0.0, -0.51, 42.0)   # Behind the floor of the character course (z to 18) and level with its top.
SEED = 11
FIELD_HALF = 23.0             # Of the square that the objects fill, inside the ground of 48 m.
GRASS = 30000
GRASS_SCALE = (0.7, 1.3)
GRASS_STRETCH = (0.8, 1.4)    # Of the height, besides the scale.
PATH_AMPLITUDE = 4.0          # The path of gravel winds along x by a sine of z.
PATH_WAVELENGTH = 30.0
PATH_HALF_WIDTH = 1.0
PEBBLES = 3000
PEBBLE_SCALE = (0.6, 1.6)
PEBBLE_HEIGHT = 0.01          # Of its origin: the flat pebble sinks a little into the ground.
ROCKS = 40
ROCK_SCALE = (2.0, 4.0)       # The rock is about 0.6 m wide.
ROCK_HEIGHT = 0.12            # Of its origin, times its scale.
ROCK_CLEARANCE = 2.5          # Between a rock and the path, and between rocks.
BALLS = 12
BALL_HEIGHT = 4.0             # Above the rock that it falls onto.
BALL_OFFSET = 0.3             # From the top of the rock, so that it rolls off.


def path_x(z):
    return PATH_AMPLITUDE * math.sin(2.0 * math.pi * z / PATH_WAVELENGTH)


def turn_y(angle):
    return [0.0, round(math.sin(angle / 2.0), 5), 0.0, round(math.cos(angle / 2.0), 5)]


def turn(axis, angle):
    s = math.sin(angle / 2.0)
    return [round(axis[0] * s, 5), round(axis[1] * s, 5), round(axis[2] * s, 5), round(math.cos(angle / 2.0), 5)]


def at(offset):
    return [round(ORIGIN[0] + offset[0], 3), round(ORIGIN[1] + offset[1], 3), round(ORIGIN[2] + offset[2], 3)]


random.seed(SEED)
rocks = []
while len(rocks) < ROCKS:
    x, z = random.uniform(-FIELD_HALF, FIELD_HALF), random.uniform(-FIELD_HALF, FIELD_HALF)
    if abs(x - path_x(z)) < PATH_HALF_WIDTH + ROCK_CLEARANCE or any(math.hypot(x - rx, z - rz) < ROCK_CLEARANCE for rx, rz, _ in rocks):
        continue
    rocks.append((x, z, random.uniform(*ROCK_SCALE)))

grass = []
while len(grass) < GRASS:
    x, z = random.uniform(-FIELD_HALF, FIELD_HALF), random.uniform(-FIELD_HALF, FIELD_HALF)
    if abs(x - path_x(z)) < PATH_HALF_WIDTH:
        continue
    scale = random.uniform(*GRASS_SCALE)
    grass.append(([round(x, 2), 0, round(z, 2)], turn_y(random.uniform(0.0, 2.0 * math.pi)),
                  [round(scale, 2), round(scale * random.uniform(*GRASS_STRETCH), 2), round(scale, 2)]))

pebbles = []
for _ in range(PEBBLES):
    z = random.uniform(-FIELD_HALF, FIELD_HALF)
    x = path_x(z) + random.uniform(-PATH_HALF_WIDTH, PATH_HALF_WIDTH)
    axis = [random.gauss(0.0, 1.0) for _ in range(3)]
    length = math.sqrt(sum(a * a for a in axis))
    scale = round(random.uniform(*PEBBLE_SCALE), 2)
    pebbles.append(([round(x, 2), PEBBLE_HEIGHT, round(z, 2)], turn([a / length for a in axis], random.uniform(0.0, 0.3)),
                    [scale, scale, scale]))

ids = iter(range(1 << 30))
game_objects = []


def add(name, position, components, scale=(1, 1, 1), active=False):
    game_objects.append({
        "id": next(ids), "parent": None,
        "properties": {"Scene::GameObject": {"name": name, "active": active}},
        "transform": {"id": next(ids), "properties": {"Scene::Transform": {"position": at(position), "rotation": [0, 0, 0, 1],
                                                                           "scale": list(scale)}}},
        "components": [{"id": next(ids), "type": kind, "properties": {kind: values} if values is not None else {}}
                       for kind, values in components],
    })


def instances(objects, cast_shadows):
    return ("Scene::MeshInstances", {"positions": [p for p, _, _ in objects], "rotations": [r for _, r, _ in objects],
                                     "scales": [s for _, _, s in objects], "castShadows": cast_shadows})


add("Meadow ground", (0, 0, 0), [("Scene::MeshRenderer", {"mesh": "Meshes/Meadow/Ground.mesh"})])
add("Meadow floor", (0, -0.5, 0), [("Physics::BoxCollider", {"size": [48, 1, 48]})])
add("Meadow grass", (0, 0, 0), [("Scene::MeshRenderer", {"mesh": "Meshes/Meadow/Grass.mesh"}), instances(grass, False)])
add("Meadow gravel", (0, 0, 0), [("Scene::MeshRenderer", {"mesh": "Meshes/Meadow/Pebble.mesh"}), instances(pebbles, True)])
add("Meadow rocks", (0, 0, 0), [
    ("Scene::MeshRenderer", {"mesh": "Meshes/Hill/Rock.mesh"}),
    ("Physics::MeshCollider", {"mesh": "Meshes/Hill/Rock.mesh", "convex": True}),
    instances([([round(x, 2), round(ROCK_HEIGHT * s, 3), round(z, 2)], turn_y(random.uniform(0.0, 2.0 * math.pi)),
                [round(s, 2)] * 3) for x, z, s in rocks], True)])
for i in range(BALLS):
    x, z, s = rocks[i]
    add(f"Meadow ball {i}", (round(x + BALL_OFFSET, 2), round(BALL_HEIGHT + s, 2), round(z, 2)), [
        ("Scene::MeshRenderer", {"mesh": "Meshes/Hill/Ball.mesh"}),
        ("Physics::SphereCollider", {"radius": 0.25}),
        ("Physics::Rigidbody", None)])



# Indented, but for the arrays of vectors: one vector to a line without indentation, which would double the size of the file.
def write(value, indent):
    inner = indent + "  "
    if isinstance(value, dict):
        return "{\n" + ",\n".join(inner + json.dumps(key) + ": " + write(item, inner) for key, item in value.items()) + "\n" + indent + "}"
    if isinstance(value, list) and value and isinstance(value[0], dict):
        return "[\n" + ",\n".join(inner + write(item, inner) for item in value) + "\n" + indent + "]"
    if isinstance(value, list) and value and isinstance(value[0], list):
        return "[\n" + ",\n".join(json.dumps(item, separators=(",", ":")) for item in value) + "\n" + indent + "]"
    return json.dumps(value)


level = {"format": "CustomEngine.Level", "version": 1, "gameObjects": game_objects}
with open(output, "w", encoding="utf-8", newline="\n") as file:
    file.write(write(level, "") + "\n")
```
