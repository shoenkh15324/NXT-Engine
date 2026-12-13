#!/usr/bin/env python3
"""두 PPM(P6) 캡처를 채널 허용 오차로 비교한다 (3-D0-2).

종료 코드: 0=일치, 1=불일치, 2=사용법/입력 오류.
"""
import sys


def read_ppm(path):
    with open(path, "rb") as handle:
        data = handle.read()
    tokens = []
    index = 0
    while len(tokens) < 4:
        while index < len(data) and chr(data[index]).isspace():
            index += 1
        if index < len(data) and data[index:index + 1] == b"#":
            while index < len(data) and data[index:index + 1] != b"\n":
                index += 1
            continue
        start = index
        while index < len(data) and not chr(data[index]).isspace():
            index += 1
        tokens.append(data[start:index])
    if tokens[0] != b"P6" or int(tokens[3]) != 255:
        raise ValueError(f"unsupported PPM: {path}")
    width, height = int(tokens[1]), int(tokens[2])
    pixels = data[index + 1:index + 1 + width * height * 3]
    if len(pixels) != width * height * 3:
        raise ValueError(f"truncated PPM: {path}")
    return width, height, pixels


def main(argv):
    if len(argv) < 3:
        print("usage: compare_frames.py <a.ppm> <b.ppm> [--tolerance N] [--max-diff-ratio R]", file=sys.stderr)
        return 2
    tolerance = 0
    max_ratio = 0.0
    args = argv[3:]
    while args:
        if args[0] == "--tolerance" and len(args) >= 2:
            tolerance = int(args[1])
            args = args[2:]
        elif args[0] == "--max-diff-ratio" and len(args) >= 2:
            max_ratio = float(args[1])
            args = args[2:]
        else:
            print(f"unknown argument: {args[0]}", file=sys.stderr)
            return 2

    width_a, height_a, pixels_a = read_ppm(argv[1])
    width_b, height_b, pixels_b = read_ppm(argv[2])
    if (width_a, height_a) != (width_b, height_b):
        print(f"size mismatch: {width_a}x{height_a} vs {width_b}x{height_b}")
        return 1

    diff_pixels = 0
    max_diff = 0
    for index in range(0, len(pixels_a), 3):
        local = max(abs(pixels_a[index + c] - pixels_b[index + c]) for c in range(3))
        max_diff = max(max_diff, local)
        if local > tolerance:
            diff_pixels += 1
    total = width_a * height_a
    ratio = diff_pixels / total if total else 0.0
    print(f"maxDiff={max_diff} diffPixels={diff_pixels}/{total} ratio={ratio:.6f} tolerance={tolerance}")
    return 0 if ratio <= max_ratio else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))