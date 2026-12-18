#!/usr/bin/env python3
"""Builds the character example's knight: a cutout glTF 2.0 model with idle, run and attack.

    python make_knight.py [<output .gltf>]

Writes ../assets/knight.gltf by default: one file, its buffer in a base64 data URI. The knight faces +x and
stands on y = 0, about 2.2 units tall. Its skin has twelve joints; each body part is a mesh node under its
joint (a rigid, cutout part) colored by its material, with no image. The animations turn the joints around
+z and move the hips; their frame events are in `extras.events` ("footstep" in the run, "hit" in the attack).
Needs only Python 3. Running it again gives the same file.
"""

import base64
import json
import math
import struct
import sys
from pathlib import Path

# --- the skeleton ------------------------------------------------------------------------------------------

# (name, parent, rest translation relative to the parent). Parents come first.
JOINTS = [
    ("hips", None, (0.0, 1.0, 0.0)),
    ("thigh.back", "hips", (-0.07, -0.02, 0.0)),
    ("shin.back", "thigh.back", (0.0, -0.46, 0.0)),
    ("thigh.front", "hips", (0.07, -0.02, 0.0)),
    ("shin.front", "thigh.front", (0.0, -0.46, 0.0)),
    ("torso", "hips", (0.0, 0.04, 0.0)),
    ("upper_arm.back", "torso", (-0.04, 0.62, 0.0)),
    ("forearm.back", "upper_arm.back", (0.0, -0.34, 0.0)),
    ("head", "torso", (0.0, 0.74, 0.0)),
    ("upper_arm.front", "torso", (0.04, 0.62, 0.0)),
    ("forearm.front", "upper_arm.front", (0.0, -0.34, 0.0)),
    ("hand.front", "forearm.front", (0.0, -0.3, 0.0)),
]

STEEL = (0.62, 0.66, 0.74, 1.0)
DARK_STEEL = (0.36, 0.39, 0.46, 1.0)
HELMET = (0.78, 0.8, 0.86, 1.0)
VISOR = (0.08, 0.08, 0.1, 1.0)
TABARD = (0.68, 0.14, 0.16, 1.0)
LEATHER = (0.32, 0.2, 0.12, 1.0)


def box(left, bottom, right, top):
    """Two triangles of a rectangle in the joint's space."""
    return [(left, bottom), (right, bottom), (right, top), (left, top)], [0, 1, 2, 0, 2, 3]


def disc(cx, cy, radius, sides=10):
    """A fan of `sides` triangles round (cx, cy)."""
    points = [(cx, cy)] + [(cx + radius * math.cos(2.0 * math.pi * i / sides),
                            cy + radius * math.sin(2.0 * math.pi * i / sides)) for i in range(sides)]
    indices = []
    for i in range(sides):
        indices += [0, 1 + i, 1 + (i + 1) % sides]
    return points, indices


def limb(length, width):
    """A limb hanging from its joint, down -y."""
    return box(-width / 2.0, -length, width / 2.0, 0.02)


# (part name, joint, shape, color), in drawing order inside each joint. The order of the parts in the file is
# the order of the nodes in the scene: hips first, then its children in JOINT order, each with its own parts
# before its children. So the back limbs draw first and the front arm last.
PARTS = {
    "thigh.back": [("thigh.back", limb(0.48, 0.16), DARK_STEEL)],
    "shin.back": [("shin.back", limb(0.46, 0.14), DARK_STEEL), ("boot.back", box(-0.07, -0.5, 0.12, -0.4),
                                                               LEATHER)],
    "thigh.front": [("thigh.front", limb(0.48, 0.16), STEEL)],
    "shin.front": [("shin.front", limb(0.46, 0.14), STEEL), ("boot.front", box(-0.07, -0.5, 0.12, -0.4),
                                                             LEATHER)],
    "torso": [("torso", box(-0.2, -0.08, 0.2, 0.74), TABARD), ("belt", box(-0.21, 0.02, 0.21, 0.1), LEATHER)],
    "upper_arm.back": [("upper_arm.back", limb(0.36, 0.13), DARK_STEEL)],
    "forearm.back": [("forearm.back", limb(0.32, 0.12), DARK_STEEL)],
    "head": [("helmet", disc(0.0, 0.2, 0.22), HELMET), ("visor", box(0.06, 0.16, 0.22, 0.24), VISOR)],
    "upper_arm.front": [("upper_arm.front", limb(0.36, 0.13), STEEL)],
    "forearm.front": [("forearm.front", limb(0.32, 0.12), STEEL)],
    "hand.front": [("hand.front", box(-0.07, -0.12, 0.07, 0.02), LEATHER)],
}

# --- the animations ----------------------------------------------------------------------------------------

# name: (duration, {joint: [(time, degrees around +z)]}, hips translation keys or None, events)
ANIMATIONS = {
    "idle": (1.6, {
        "torso": [(0.0, 0.0), (0.8, 2.0), (1.6, 0.0)],
        "head": [(0.0, 0.0), (0.8, -3.0), (1.6, 0.0)],
        "upper_arm.front": [(0.0, 4.0), (0.8, 7.0), (1.6, 4.0)],
        "upper_arm.back": [(0.0, -4.0), (0.8, -7.0), (1.6, -4.0)],
        "forearm.front": [(0.0, 15.0), (1.6, 15.0)],
        "forearm.back": [(0.0, 10.0), (1.6, 10.0)],
    }, [(0.0, (0.0, 1.0, 0.0)), (0.8, (0.0, 0.97, 0.0)), (1.6, (0.0, 1.0, 0.0))], []),
    "run": (0.64, {
        "torso": [(0.0, -8.0), (0.64, -8.0)],
        "thigh.front": [(0.0, 35.0), (0.32, -35.0), (0.64, 35.0)],
        "thigh.back": [(0.0, -35.0), (0.32, 35.0), (0.64, -35.0)],
        "shin.front": [(0.0, -10.0), (0.16, -20.0), (0.32, -15.0), (0.48, -70.0), (0.64, -10.0)],
        "shin.back": [(0.0, -15.0), (0.16, -70.0), (0.32, -10.0), (0.48, -20.0), (0.64, -15.0)],
        "upper_arm.front": [(0.0, -30.0), (0.32, 30.0), (0.64, -30.0)],
        "upper_arm.back": [(0.0, 30.0), (0.32, -30.0), (0.64, 30.0)],
        "forearm.front": [(0.0, 50.0), (0.64, 50.0)],
        "forearm.back": [(0.0, 50.0), (0.64, 50.0)],
    }, [(0.0, (0.0, 0.97, 0.0)), (0.16, (0.0, 1.03, 0.0)), (0.32, (0.0, 0.97, 0.0)), (0.48, (0.0, 1.03, 0.0)),
        (0.64, (0.0, 0.97, 0.0))], [(0.16, "footstep"), (0.48, "footstep")]),
    "attack": (0.56, {
        # Up behind the head, then an overhead chop that ends forward and down; the shorter way round.
        "upper_arm.front": [(0.0, 0.0), (0.18, -160.0), (0.28, 60.0), (0.56, 0.0)],
        "forearm.front": [(0.0, 15.0), (0.18, 40.0), (0.28, 0.0), (0.56, 15.0)],
        "torso": [(0.0, 0.0), (0.18, 6.0), (0.28, -12.0), (0.56, 0.0)],
        "upper_arm.back": [(0.0, -4.0), (0.18, 20.0), (0.28, -30.0), (0.56, -4.0)],
        "thigh.front": [(0.0, 0.0), (0.28, 20.0), (0.56, 0.0)],
        "thigh.back": [(0.0, 0.0), (0.28, -15.0), (0.56, 0.0)],
    }, None, [(0.28, "hit")]),
}

# --- writing glTF ------------------------------------------------------------------------------------------


def quat_z(degrees):
    """The rotation around +z, as glTF's x, y, z, w."""
    half = math.radians(degrees) / 2.0
    return [0.0, 0.0, math.sin(half), math.cos(half)]


class Buffer:
    """One buffer with a view and an accessor per array, each view aligned to 4 bytes."""

    def __init__(self):
        self.data = bytearray()
        self.views = []
        self.accessors = []

    def add(self, values, component, kind, count, target=None, bounds=False):
        while len(self.data) % 4:
            self.data.append(0)
        fmt = {5126: "f", 5123: "H"}[component]
        raw = struct.pack("<" + fmt * len(values), *values)
        view = {"buffer": 0, "byteOffset": len(self.data), "byteLength": len(raw)}
        if target is not None:
            view["target"] = target
        self.views.append(view)
        self.data += raw
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": count, "type": kind}
        if bounds:
            width = len(values) // count
            accessor["min"] = [min(values[i::width]) for i in range(width)]
            accessor["max"] = [max(values[i::width]) for i in range(width)]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def rest_matrices():
    """Each joint's rest transform in the model's space: translations only, so a column-major translation."""
    world = {}
    for name, parent, (x, y, z) in JOINTS:
        px, py, pz = world[parent] if parent else (0.0, 0.0, 0.0)
        world[name] = (px + x, py + y, pz + z)
    return world


def build():
    buffer = Buffer()
    names = [name for name, _, _ in JOINTS]
    nodes = []
    for name, _, translation in JOINTS:
        nodes.append({"name": name, "translation": list(translation), "children": []})
    for name, parent, _ in JOINTS:
        if parent:
            nodes[names.index(parent)]["children"].append(names.index(name))

    materials, meshes = [], []
    material_of = {}
    for joint_name, _, _ in JOINTS:
        parts = PARTS.get(joint_name, [])
        part_nodes = []
        for part_name, (points, indices), color in parts:
            if color not in material_of:
                material_of[color] = len(materials)
                materials.append({"name": f"color {len(materials)}",
                                  "pbrMetallicRoughness": {"baseColorFactor": list(color)}})
            positions = [c for (x, y) in points for c in (x, y, 0.0)]
            xs, ys = [p[0] for p in points], [p[1] for p in points]
            uvs = [c for (x, y) in points for c in ((x - min(xs)) / (max(xs) - min(xs)),
                                                    (max(ys) - y) / (max(ys) - min(ys)))]
            primitive = {
                "attributes": {
                    "POSITION": buffer.add(positions, 5126, "VEC3", len(points), 34962, bounds=True),
                    "TEXCOORD_0": buffer.add(uvs, 5126, "VEC2", len(points), 34962),
                },
                "indices": buffer.add(indices, 5123, "SCALAR", len(indices), 34963),
                "material": material_of[color],
            }
            meshes.append({"name": part_name, "primitives": [primitive]})
            nodes.append({"name": part_name, "mesh": len(meshes) - 1})
            part_nodes.append(len(nodes) - 1)
        # A joint's own parts come before its child joints, so they draw under the limbs that hang from it.
        joint_node = nodes[names.index(joint_name)]
        joint_node["children"] = part_nodes + joint_node["children"]
    for node in nodes:
        if node.get("children") == []:
            del node["children"]

    world = rest_matrices()
    inverse_binds = []
    for name in names:
        x, y, z = world[name]
        inverse_binds += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1]
    skin = {"name": "knight", "joints": list(range(len(names))),
            "inverseBindMatrices": buffer.add([float(v) for v in inverse_binds], 5126, "MAT4", len(names))}

    animations = []
    for animation_name, (duration, rotations, hips, events) in ANIMATIONS.items():
        samplers, channels = [], []
        for joint_name, keys in rotations.items():
            times = [t for t, _ in keys]
            values = [c for _, degrees in keys for c in quat_z(degrees)]
            samplers.append({"input": buffer.add(times, 5126, "SCALAR", len(times), bounds=True),
                             "output": buffer.add(values, 5126, "VEC4", len(times)), "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1,
                             "target": {"node": names.index(joint_name), "path": "rotation"}})
        if hips:
            times = [t for t, _ in hips]
            values = [c for _, v in hips for c in v]
            samplers.append({"input": buffer.add(times, 5126, "SCALAR", len(times), bounds=True),
                             "output": buffer.add(values, 5126, "VEC3", len(times)), "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": 0, "path": "translation"}})
        # Every animation ends at its duration, so a loop wraps there.
        assert all(keys[-1][0] == duration for keys in rotations.values()), animation_name
        animation = {"name": animation_name, "samplers": samplers, "channels": channels}
        if events:
            animation["extras"] = {"events": [{"t": t, "name": name} for t, name in events]}
        animations.append(animation)

    while len(buffer.data) % 4:
        buffer.data.append(0)
    uri = "data:application/octet-stream;base64," + base64.b64encode(bytes(buffer.data)).decode("ascii")
    return {
        "asset": {"version": "2.0", "generator": "teserra examples/character/art_source/make_knight.py"},
        "scene": 0,
        "scenes": [{"name": "knight", "nodes": [0]}],
        "nodes": nodes,
        "skins": [skin],
        "meshes": meshes,
        "materials": materials,
        "animations": animations,
        "buffers": [{"byteLength": len(buffer.data), "uri": uri}],
        "bufferViews": buffer.views,
        "accessors": buffer.accessors,
    }


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "assets/knight.gltf"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(build(), indent=1) + "\n", encoding="utf-8")
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
