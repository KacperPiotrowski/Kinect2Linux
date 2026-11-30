#!/usr/bin/env python3
"""Local single-frame diagnostic. No raw image or geometry is uploaded."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from kinect2_linux.frame_client import FrameClient


def write_svg(path, raw, result):
    points = list(struct.iter_unpack("<fff", raw))
    component = [points[i] for i in result["component_pixels"]]
    joints = result["joints"]
    visible = [j["position_m"] for j in joints if j["position_m"] is not None]
    extent = component + visible
    if extent:
        xmin, xmax = min(p[0] for p in extent), max(p[0] for p in extent)
        ymin, ymax = min(p[1] for p in extent), max(p[1] for p in extent)
    else:
        xmin, xmax, ymin, ymax = -1, 1, -1, 1
    scale = min(660 / max(xmax-xmin, .1), 660 / max(ymax-ymin, .1))

    def xy(p):
        return (360 + (p[0]-(xmin+xmax)/2)*scale,
                410 + (p[1]-(ymin+ymax)/2)*scale)

    lines = ['<svg xmlns="http://www.w3.org/2000/svg" width="720" height="800" viewBox="0 0 720 800">',
             '<rect width="720" height="800" fill="#121821"/>',
             '<g font-family="sans-serif" fill="#eee">',
             '<text x="20" y="28" font-size="18">Kinect2Linux — experimental pose candidate</text>',
             '<text x="20" y="51" font-size="13">XY orthographic projection; not verified tracking</text>',
             f'<text x="20" y="72" font-size="13">Component: {len(component)} points; candidates: {result["candidate_count"]}; joints: {result["active_joints"]}</text>',
             '</g>']
    # Display-only sampling; native solver receives all points.
    for p in component[::max(1, len(component)//18000)]:
        x, y = xy(p)
        lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="1" fill="#8496ac" opacity=".6"/>')
    for i, j in enumerate(joints):
        p = j["position_m"]
        parent = joints[j["parent"]]["position_m"]
        if p is None or parent is None or i == j["parent"]:
            continue
        x,y = xy(p)
        a,b = xy(parent)
        lines.append(f'<path d="M {a:.2f} {b:.2f} L {x:.2f} {y:.2f}" stroke="#fbbf24" stroke-width="2.5" fill="none"/>')
    for j in joints:
        if j["position_m"] is None:
            continue
        x,y = xy(j["position_m"])
        lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="4" fill="#fbbf24"/>')
        lines.append(f'<text x="{x+6:.2f}" y="{y-5:.2f}" font-family="sans-serif" font-size="10" fill="#fff">{j["name"]}</text>')
    # Keep raw selected surface extrema distinct from inferred joint centers.
    for label, pixel in zip(("head", "hand_left", "hand_right", "foot_left", "foot_right"),
                            result.get("endpoint_pixels", [])):
        if pixel is None:
            continue
        x, y = xy(points[pixel])
        lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="6" stroke="#38bdf8" stroke-width="1.5" fill="none"><title>Surface extremum: {label}</title></circle>')
    lines.append('<text x="20" y="790" font-family="sans-serif" font-size="12" fill="#38bdf8">Cyan rings: selected raw surface extrema; yellow: inferred joints</text>')
    lines.append('</svg>')
    path.write_text("\n".join(lines), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--near", type=float, default=1.2)
    parser.add_argument("--far", type=float, default=3.0)
    parser.add_argument("--height", type=float, default=1.75)
    parser.add_argument("--half-width", type=float, default=.65)
    parser.add_argument("--delay", type=int, default=15)
    parser.add_argument("--standing-front", action="store_true", help="explicit standing, facing camera, arms down and uncrossed test")
    parser.add_argument("--floor-reference", type=Path, help="previous raw XYZ frame with visible floor; camera must not have moved")
    parser.add_argument("--input", type=Path, help="replay a locally saved raw XYZ frame")
    parser.add_argument("--save-frame", type=Path, help="optional local raw XYZ capture; may contain private geometry")
    parser.add_argument("--output", type=Path, default=Path.home() / "kinect2-body-probe.svg")
    args = parser.parse_args()
    if not (.45 <= args.near < args.far <= 4.5 and .5 <= args.height <= 2.5 and .2 <= args.half_width <= 2.5 and 0 <= args.delay <= 120):
        parser.error("depth bounds or height outside supported range")
    if args.output.exists():
        parser.error("output already exists; choose a different --output path")
    exe = ROOT / "bin" / "kinect2-body-probe"
    if not exe.is_file():
        parser.error("build the kinect2-body-probe CMake target first")
    if args.save_frame and (args.save_frame.exists() or args.save_frame.resolve() == args.output.resolve()):
        parser.error("choose a new, distinct --save-frame path")
    if args.input:
        raw = args.input.read_bytes()
        if len(raw) != 512*424*12:
            parser.error("invalid raw XYZ frame size")
        seq = "replay"
    else:
        for seconds in range(args.delay, 0, -1):
            print(f"Capture starts in {seconds} s", flush=True)
            time.sleep(1)
        with FrameClient("xyz", timeout=15) as camera:
            for _ in range(30):
                with camera.receive() as frame:
                    raw = frame.mapping[:]
                    seq = frame.sequence
    if args.save_frame:
        with args.save_frame.open("xb") as file:
            file.write(raw)
    print(f"XYZ frame {seq}; running native CPU initialization...", flush=True)
    command = [str(exe), str(args.near), str(args.far), str(args.height), str(args.half_width),
               "standing-front" if args.standing_front else "general"]
    if args.floor_reference:
        command.append(str(args.floor_reference))
    completed = subprocess.run(command, input=raw, stdout=subprocess.PIPE, check=True)
    result = json.loads(completed.stdout)
    write_svg(args.output, raw, result)
    print(json.dumps({k:v for k,v in result.items() if k not in ("component_pixels","joints")}, indent=2))
    if not result["floor_found"]:
        print("Floor not found: pose intentionally withheld. Check sensor framing.")
    if result["floor_source"] == "reference":
        print("Using floor from reference: valid only with stationary camera.")
    print("Local diagnostic:", args.output)
    print("This is an unverified candidate, not an accepted tracking state.")


if __name__ == "__main__":
    main()
