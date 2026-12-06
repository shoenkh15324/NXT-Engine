#!/usr/bin/env python3
"""2-B1 텍스처 fixture를 만든다.

저장소에 커밋된 fixture 바이트가 기준이다. 이 스크립트는 다시 만들 때만 쓴다.
PNG는 zlib 압축 대신 고정 stored-deflate를 써서 Python/zlib 버전과 무관하게
같은 바이트를 만든다. JPEG는 stb_image_write v1.16(quality 95) 출력을 고정
base64로 넣었다.
"""
from __future__ import annotations

import argparse
import base64
import json
import struct
import zlib
from pathlib import Path

JPEG_BASE64 = (
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wCEAAIBAQEBAQIBAQECAgICAgQDAgICAgUEBAMEBgUGBgYFBgYGBwkIBgcJBwYGCAsICQoKCgoKBggLDAsKDAkKCgoBAgICAgICBQMDBQoHBgcKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCv/AABEIAAgACAMBEQACEQEDEQH/xAGiAAABBQEBAQEBAQAAAAAAAAAAAQIDBAUGBwgJCgsQAAIBAwMCBAMFBQQEAAABfQECAwAEEQUSITFBBhNRYQcicRQygZGhCCNCscEVUtHwJDNicoIJChYXGBkaJSYnKCkqNDU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6g4SFhoeIiYqSk5SVlpeYmZqio6Slpqeoqaqys7S1tre4ubrCw8TFxsfIycrS09TV1tfY2drh4uPk5ebn6Onq8fLz9PX29/j5+gEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoLEQACAQIEBAMEBwUEBAABAncAAQIDEQQFITEGEkFRB2FxEyIygQgUQpGhscEJIzNS8BVictEKFiQ04SXxFxgZGiYnKCkqNTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqCg4SFhoeIiYqSk5SVlpeYmZqio6Slpqeoqaqys7S1tre4ubrCw8TFxsfIycrS09TV1tfY2dri4+Tl5ufo6ery8/T19vf4+fr/2gAMAwEAAhEDEQA/ANP/AII8/stf8Nk/8LE/4rr/AIRz/hHP7I/5hn2z7R9o+2/9NY9m3yPfO7tjnXxP+jr/AKjfVP8AhT9t7b2n/Lnktycn/T2V783la3W4vpC8T/8AEzv9mfuf7P8A7P8Abfa9v7T2/sv7tHk5PY/3ubm6W1//2Q=="
)

QUAD_POSITIONS = [(-1.0, -1.0, 0.0), (1.0, -1.0, 0.0), (1.0, 1.0, 0.0), (-1.0, 1.0, 0.0)]
QUAD_UVS = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
QUAD_INDICES = [0, 1, 2, 0, 2, 3]

UV_GRID = [
    [(255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 0, 255)],
    [(0, 255, 255, 255), (255, 0, 255, 255), (255, 255, 255, 255), (0, 0, 0, 255)],
]


def _png_chunk(kind: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(kind + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", crc)


def _stored_deflate(raw: bytes) -> bytes:
    out = bytearray(b"\x78\x01")
    offset = 0
    while True:
        block = raw[offset : offset + 65535]
        offset += len(block)
        final = 1 if offset >= len(raw) else 0
        out.append(final)
        out += struct.pack("<HH", len(block), len(block) ^ 0xFFFF)
        out += block
        if final:
            break
    out += struct.pack(">I", zlib.adler32(raw) & 0xFFFFFFFF)
    return bytes(out)


def png_rgba(width: int, height: int, rows: list[list[tuple[int, int, int, int]]]) -> bytes:
    assert len(rows) == height
    assert all(len(row) == width for row in rows)
    raw = b"".join(b"\x00" + b"".join(bytes(pixel) for pixel in row) for row in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", _stored_deflate(raw))
        + _png_chunk(b"IEND", b"")
    )


def quad_geometry() -> bytes:
    positions = struct.pack("<12f", *[value for point in QUAD_POSITIONS for value in point])
    uvs = struct.pack("<8f", *[value for uv in QUAD_UVS for value in uv])
    indices = struct.pack("<6H", *QUAD_INDICES)
    return positions + uvs + indices


def quad_json(material: dict, image: dict, buffer_uri: str | None, buffer_length: int) -> dict:
    return {
        "asset": {"version": "2.0", "generator": "NXT 2-B1 texture fixture generator"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "quad", "mesh": 0}],
        "meshes": [{"name": "quad", "primitives": [
            {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2, "material": 0, "mode": 4}
        ]}],
        "materials": [material],
        "buffers": [{"byteLength": buffer_length, **({"uri": buffer_uri} if buffer_uri else {})}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": 48, "target": 34962},
            {"buffer": 0, "byteOffset": 48, "byteLength": 32, "target": 34962},
            {"buffer": 0, "byteOffset": 80, "byteLength": 12, "target": 34963},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3",
             "min": [-1.0, -1.0, 0.0], "max": [1.0, 1.0, 0.0]},
            {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC2"},
            {"bufferView": 2, "componentType": 5123, "count": 6, "type": "SCALAR"},
        ],
        "images": [image],
        "samplers": [{}],
        "textures": [{"source": 0, "sampler": 0}],
    }


def base_material() -> dict:
    return {
        "name": "base",
        "pbrMetallicRoughness": {
            "baseColorFactor": [1.0, 1.0, 1.0, 1.0],
            "metallicFactor": 0.0,
            "roughnessFactor": 1.0,
            "baseColorTexture": {"index": 0},
        },
    }


def textured_material() -> dict:
    return base_material()


def untextured_material() -> dict:
    material = base_material()
    del material["pbrMetallicRoughness"]["baseColorTexture"]
    return material


def glb_bytes(document: dict, binary: bytes) -> bytes:
    json_bytes = json.dumps(document, indent=2).encode("utf-8")
    json_bytes += b" " * ((4 - len(json_bytes) % 4) % 4)
    binary += b"\x00" * ((4 - len(binary) % 4) % 4)
    total = 12 + 8 + len(json_bytes) + 8 + len(binary)
    return (
        struct.pack("<III", 0x46546C67, 2, total)
        + struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
        + struct.pack("<II", len(binary), 0x004E4942) + binary
    )


def fnv1a64(data: bytes) -> int:
    value = 0xCBF29CE484222325
    for byte in data:
        value ^= byte
        value = (value * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    root = args.root

    texture_dir = root / "tests" / "fixtures" / "texture"
    gltf_dir = root / "tests" / "fixtures" / "gltf"

    png = png_rgba(4, 2, UV_GRID)
    jpg = base64.b64decode(JPEG_BASE64)
    geometry = quad_geometry()
    oversized = png_rgba(4096, 1, [[(255, 0, 0, 255)] * 4096])

    write(texture_dir / "uv_grid.png", png)
    write(texture_dir / "uv_grid.jpg", jpg)
    write(texture_dir / "uv_quad.bin", geometry)
    write(texture_dir / "corrupt.png", b"\x89PNG\r\n\x1a\n" + b"\x00" * 8)
    write(texture_dir / "oversized.png", oversized)
    write(texture_dir / "texture.dds", b"DDS " + b"\x00" * 12)

    data_uri_png = "data:image/png;base64," + base64.b64encode(png).decode("ascii")
    data_uri_wrong = "data:image/jpeg;base64," + base64.b64encode(png).decode("ascii")

    def gltf_document(material: dict, image: dict) -> dict:
        return quad_json(material, image, "uv_quad.bin", len(geometry))

    documents = {
        "uv_quad.gltf": gltf_document(textured_material(), {"uri": "uv_grid.png"}),
        "uv_quad_data_uri.gltf": gltf_document(textured_material(), {"uri": data_uri_png}),
        "uv_quad_mime_mismatch.gltf": gltf_document(textured_material(), {"uri": data_uri_wrong}),
        "uv_quad_jpeg.gltf": gltf_document(textured_material(), {"uri": "uv_grid.jpg"}),
        "corrupt_png.gltf": gltf_document(textured_material(), {"uri": "corrupt.png"}),
        "oversized_png.gltf": gltf_document(textured_material(), {"uri": "oversized.png"}),
        "unsupported_image.gltf": gltf_document(textured_material(), {"uri": "texture.dds"}),
        "missing_image.gltf": gltf_document(textured_material(), {"uri": "missing.png"}),
        "untextured_quad.gltf": gltf_document(untextured_material(), {"uri": "uv_grid.png"}),
    }
    del documents["untextured_quad.gltf"]["textures"]
    del documents["untextured_quad.gltf"]["images"]
    del documents["untextured_quad.gltf"]["samplers"]

    for name, document in documents.items():
        write(texture_dir / name, (json.dumps(document, indent=2) + "\n").encode("utf-8"))

    glb_doc = quad_json(textured_material(), {"bufferView": 3, "mimeType": "image/png"}, None, 0)
    binary = geometry + png
    glb_doc["buffers"] = [{"byteLength": len(binary)}]
    glb_doc["bufferViews"].append({"buffer": 0, "byteOffset": len(geometry), "byteLength": len(png)})
    write(texture_dir / "uv_quad_buffer_view.glb", glb_bytes(glb_doc, binary))

    normal_doc = gltf_document(textured_material(), {"uri": "white.png"})
    del normal_doc["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"]
    normal_doc["materials"][0]["normalTexture"] = {"index": 0}
    write(gltf_dir / "unsupported_texture_reference.gltf",
          (json.dumps(normal_doc, indent=2) + "\n").encode("utf-8"))

    rows = []
    for path in sorted(texture_dir.iterdir()):
        if not path.is_file():
            continue
        data = path.read_bytes()
        rows.append((path.relative_to(root).as_posix(), len(data), fnv1a64(data)))
    normal_path = gltf_dir / "unsupported_texture_reference.gltf"
    rows.append((normal_path.relative_to(root).as_posix(), normal_path.stat().st_size,
                 fnv1a64(normal_path.read_bytes())))

    for name, size, digest in rows:
        print(f"{name} {size} 0x{digest:016x}")


if __name__ == "__main__":
    main()
