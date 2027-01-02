#!/usr/bin/env python3
"""6-C4 데이터셋 측정용 스윕 파일을 만든다.

저장소 fixture와 분리해 빌드 디렉터리에 결정적 파일을 생성한다. 각 파일은
nxt-dataset v1 헤더 + raw3/CSV 페이로드이며, 데이터 크기·포맷 측정에 쓴다.
"""
from __future__ import annotations

import argparse
import array
import hashlib
import json
import sys
from pathlib import Path


def header(fmt: str, dims: tuple[int, int, int], scalar: str) -> bytes:
    width, height, depth = dims
    lines = [
        "nxt-dataset 1",
        f"format={fmt}",
        f"dims={width},{height},{depth}",
        f"scalar={scalar}",
        "spacing=1,1,1",
        "unit=m",
        "axes=xyz",
        "transfer=blue-red",
        "",
        "",
    ]
    return "\n".join(lines).encode("ascii")


def raw_payload(dims: tuple[int, int, int], scalar: str) -> bytes:
    width, height, depth = dims
    count = width * height * depth
    if scalar == "uint8":
        block = bytes((index * 37 + 11) & 0xFF for index in range(1024))
        return (block * ((count + len(block) - 1) // len(block)))[:count]
    if scalar == "float32":
        values = array.array("f", (((index * 37) % 1000) / 999.0 for index in range(count)))
        if sys.byteorder != "little":
            values.byteswap()
        return values.tobytes()
    raise ValueError(f"unsupported scalar: {scalar}")


def write_raw(path: Path, dims: tuple[int, int, int], scalar: str) -> None:
    path.write_bytes(header("raw3", dims, scalar) + raw_payload(dims, scalar))


def write_csv(path: Path, dims: tuple[int, int, int]) -> None:
    width, height, depth = dims
    parts = [header("csv", dims, "uint8").decode("ascii")]
    for z in range(depth):
        for y in range(height):
            row = ",".join(str((x * 3 + y * 5 + z * 7) & 0xFF) for x in range(width))
            parts.append(row + "\n")
    path.write_text("".join(parts), encoding="ascii")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", default="build/gcc/dataset-sweep", help="output directory")
    args = parser.parse_args()

    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)

    specs = [
        ("sweep_8_raw.raw", (8, 8, 8), "float32", "raw3"),
        ("sweep_32_raw.raw", (32, 32, 32), "float32", "raw3"),
        ("sweep_64_raw.raw", (64, 64, 64), "float32", "raw3"),
        ("sweep_128_raw.raw", (128, 128, 128), "float32", "raw3"),
        ("sweep_256_uint8.raw", (256, 256, 256), "uint8", "raw3"),
        ("sweep_32_csv.csv", (32, 32, 32), "uint8", "csv"),
    ]

    manifest = []
    for name, dims, scalar, fmt in specs:
        path = output / name
        if fmt == "raw3":
            write_raw(path, dims, scalar)
        else:
            write_csv(path, dims)
        data = path.read_bytes()
        digest = hashlib.blake2b(data, digest_size=8).hexdigest()
        entry = {
            "file": name,
            "format": fmt,
            "dims": list(dims),
            "scalar": scalar,
            "fileBytes": len(data),
            "decodedBytes": dims[0] * dims[1] * dims[2] * 4,
            "blake2b8": digest,
        }
        manifest.append(entry)
        print(json.dumps(entry, ensure_ascii=False))

    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
