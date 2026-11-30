#!/usr/bin/env python3
"""Generate the original procedural M3 glTF test scene (Python standard library only)."""
from __future__ import annotations

import json
import math
import random
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent


def write_png(path: Path, width: int, height: int, pixels: list[tuple[int, int, int]]) -> None:
    """Write an RGB PNG using only the Python standard library."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # PNG filter: None
        for x in range(width):
            raw.extend(pixels[y * width + x])

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    payload = b"\x89PNG\r\n\x1a\n"
    payload += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    payload += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    payload += chunk(b"IEND", b"")
    path.write_bytes(payload)


def make_ground_texture() -> None:
    rng = random.Random(28112026)
    size = 128
    pixels = []
    for y in range(size):
        for x in range(size):
            # Tiled, muted moss-and-earth checker with subtle procedural grain.
            cell_x, cell_y = x // 32, y // 32
            variation = rng.randrange(-11, 12)
            if (cell_x + cell_y) % 2:
                base = (91, 111, 72)
            else:
                base = (111, 119, 77)
            # Fine inset seams make texture repetition legible on the large plane.
            if x % 32 in (0, 1) or y % 32 in (0, 1):
                base = (61, 72, 53)
                variation //= 3
            pixels.append(tuple(max(0, min(255, c + variation)) for c in base))
    write_png(OUT / "m3_ground.png", size, size, pixels)


def make_crate_texture() -> None:
    rng = random.Random(42017)
    size = 128
    pixels = []
    for y in range(size):
        for x in range(size):
            # Broad horizontal timber boards, grain flecks, and restrained seams.
            board = y // 32
            grain = int(9 * math.sin((x * 0.20) + board * 1.4) + 5 * math.sin(x * 0.57 + y * 0.08))
            noise = rng.randrange(-7, 8)
            base = (139, 88, 48) if board % 2 == 0 else (157, 101, 55)
            if y % 32 in (0, 1) or x in (0, 1, 126, 127):
                base = (83, 53, 35)
                grain = noise = 0
            # Occasional darker grain strokes.
            if y % 32 not in (0, 1) and ((x + board * 13) % 47 in (9, 10)):
                grain -= 15
            pixels.append(tuple(max(0, min(255, c + grain + noise)) for c in base))
    write_png(OUT / "m3_crate.png", size, size, pixels)


class BufferBuilder:
    def __init__(self) -> None:
        self.data = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []

    def add(self, values: list, fmt: str, component_type: int, accessor_type: str,
            target: int, *, minimum=None, maximum=None) -> int:
        while len(self.data) % 4:
            self.data.append(0)
        offset = len(self.data)
        packed = struct.pack("<" + fmt * len(values), *values)
        self.data.extend(packed)
        view_index = len(self.views)
        self.views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(packed), "target": target})
        count = len(values) if accessor_type == "SCALAR" else len(values) // {"VEC2": 2, "VEC3": 3, "VEC4": 4}[accessor_type]
        accessor = {"bufferView": view_index, "byteOffset": 0, "componentType": component_type,
                    "count": count, "type": accessor_type}
        if minimum is not None:
            accessor["min"] = minimum
        if maximum is not None:
            accessor["max"] = maximum
        accessor_index = len(self.accessors)
        self.accessors.append(accessor)
        return accessor_index


def create_plane(builder: BufferBuilder) -> dict:
    positions = [-10, 0, -10, 10, 0, -10, 10, 0, 10, -10, 0, 10]
    normals = [0, 1, 0] * 4
    uvs = [0, 0, 8, 0, 8, 8, 0, 8]
    indices = [0, 2, 1, 0, 3, 2]  # counter-clockwise when viewed from above
    return {"attributes": {
                "POSITION": builder.add(positions, "f", 5126, "VEC3", 34962, minimum=[-10, 0, -10], maximum=[10, 0, 10]),
                "NORMAL": builder.add(normals, "f", 5126, "VEC3", 34962),
                "TEXCOORD_0": builder.add(uvs, "f", 5126, "VEC2", 34962, minimum=[0, 0], maximum=[8, 8]),
            }, "indices": builder.add(indices, "H", 5123, "SCALAR", 34963), "material": 0}


def create_box(builder: BufferBuilder) -> dict:
    # Four unique vertices per face preserve hard normals and face-local UVs.
    faces = [
        ((0, 0, 1), [(-.5, -.5, .5), (.5, -.5, .5), (.5, .5, .5), (-.5, .5, .5)]),
        ((0, 0, -1), [(.5, -.5, -.5), (-.5, -.5, -.5), (-.5, .5, -.5), (.5, .5, -.5)]),
        ((1, 0, 0), [(.5, -.5, .5), (.5, -.5, -.5), (.5, .5, -.5), (.5, .5, .5)]),
        ((-1, 0, 0), [(-.5, -.5, -.5), (-.5, -.5, .5), (-.5, .5, .5), (-.5, .5, -.5)]),
        ((0, 1, 0), [(-.5, .5, .5), (.5, .5, .5), (.5, .5, -.5), (-.5, .5, -.5)]),
        ((0, -1, 0), [(-.5, -.5, -.5), (.5, -.5, -.5), (.5, -.5, .5), (-.5, -.5, .5)]),
    ]
    positions, normals, uvs, indices = [], [], [], []
    for face_i, (normal, corners) in enumerate(faces):
        start = len(positions) // 3
        for p in corners:
            positions.extend(p)
            normals.extend(normal)
        # Orient the wood board texture horizontally on every face.
        uvs.extend([0, 0, 1, 0, 1, 1, 0, 1])
        indices.extend([start, start + 1, start + 2, start, start + 2, start + 3])
    return {"attributes": {
                "POSITION": builder.add(positions, "f", 5126, "VEC3", 34962, minimum=[-.5, -.5, -.5], maximum=[.5, .5, .5]),
                "NORMAL": builder.add(normals, "f", 5126, "VEC3", 34962),
                "TEXCOORD_0": builder.add(uvs, "f", 5126, "VEC2", 34962, minimum=[0, 0], maximum=[1, 1]),
            }, "indices": builder.add(indices, "H", 5123, "SCALAR", 34963), "material": 1}


def create_capsule(builder: BufferBuilder) -> dict:
    radius = 0.4
    half_cylinder = 0.5
    hemisphere_segments = 8
    radial_segments = 16
    rings: list[tuple[float, float, float, float]] = []
    for step in range(hemisphere_segments + 1):
        angle = (math.pi * 0.5) * step / hemisphere_segments
        rings.append((half_cylinder + radius * math.cos(angle), radius * math.sin(angle),
                      math.cos(angle), math.sin(angle)))
    for step in range(hemisphere_segments + 1):
        angle = (math.pi * 0.5) + (math.pi * 0.5) * step / hemisphere_segments
        rings.append((-half_cylinder + radius * math.cos(angle), radius * math.sin(angle),
                      math.cos(angle), math.sin(angle)))

    positions, normals, uvs, indices = [], [], [], []
    for ring_index, (y, ring_radius, normal_y, normal_radius) in enumerate(rings):
        for segment in range(radial_segments):
            phi = 2.0 * math.pi * segment / radial_segments
            nx, nz = math.cos(phi), math.sin(phi)
            positions.extend([ring_radius * nx, y, ring_radius * nz])
            normals.extend([normal_radius * nx, normal_y, normal_radius * nz])
            uvs.extend([segment / radial_segments, ring_index / (len(rings) - 1)])

    for ring_index in range(len(rings) - 1):
        for segment in range(radial_segments):
            next_segment = (segment + 1) % radial_segments
            a = ring_index * radial_segments + segment
            b = ring_index * radial_segments + next_segment
            c = (ring_index + 1) * radial_segments + segment
            d = (ring_index + 1) * radial_segments + next_segment
            indices.extend([a, b, c, b, d, c])

    return {"attributes": {
                "POSITION": builder.add(positions, "f", 5126, "VEC3", 34962,
                                        minimum=[-radius, -half_cylinder - radius, -radius],
                                        maximum=[radius, half_cylinder + radius, radius]),
                "NORMAL": builder.add(normals, "f", 5126, "VEC3", 34962),
                "TEXCOORD_0": builder.add(uvs, "f", 5126, "VEC2", 34962,
                                           minimum=[0, 0], maximum=[1, 1]),
            }, "indices": builder.add(indices, "H", 5123, "SCALAR", 34963), "material": 2}


def main() -> None:
    make_ground_texture()
    make_crate_texture()
    builder = BufferBuilder()
    plane = create_plane(builder)
    box = create_box(builder)
    capsule = create_capsule(builder)
    (OUT / "m3_test_scene.bin").write_bytes(builder.data)

    document = {
        "asset": {"version": "2.0", "generator": "generate_m3_test_scene.py (original procedural asset)"},
        "scene": 0,
        "scenes": [{"name": "M3/M5 Physics Test Scene", "nodes": [0, 1, 2]}],
        "nodes": [
            {"name": "Textured Ground", "mesh": 0},
            {"name": "Crate Prototype", "mesh": 1},
            {"name": "Player Capsule", "mesh": 2},
        ],
        "meshes": [{"name": "Ground Plane", "primitives": [plane]},
                   {"name": "Hard-Edged Box Crate", "primitives": [box]},
                   {"name": "Player Capsule", "primitives": [capsule]}],
        "materials": [
            {"name": "Moss and Earth Ground", "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0}, "metallicFactor": 0.0, "roughnessFactor": 0.95}},
            {"name": "Procedural Timber Crate", "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 1}, "metallicFactor": 0.0, "roughnessFactor": 0.82}},
            {"name": "Player Blue", "pbrMetallicRoughness": {
                "baseColorFactor": [0.18, 0.44, 0.88, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.55}},
        ],
        "textures": [{"sampler": 0, "source": 0}, {"sampler": 0, "source": 1}],
        "images": [{"uri": "m3_ground.png", "name": "Procedural Ground Texture"},
                   {"uri": "m3_crate.png", "name": "Procedural Crate Texture"}],
        "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
        "buffers": [{"uri": "m3_test_scene.bin", "byteLength": len(builder.data)}],
        "bufferViews": builder.views,
        "accessors": builder.accessors,
    }
    (OUT / "m3_test_scene.gltf").write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
