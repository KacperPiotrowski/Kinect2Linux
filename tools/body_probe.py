#!/usr/bin/env python3
"""Local single-frame diagnostic. No raw image or geometry is uploaded."""
import argparse
import base64
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import time
import zlib
from xml.sax.saxutils import escape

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


def png_bytes(width, height, rows, color_type=2):
    """Minimal lossless PNG encoder, using only Python's standard library."""
    def chunk(kind, payload):
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload) & 0xffffffff))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"".join(b"\0" + row for row in rows), 6)) +
            chunk(b"IEND", b""))


def bgrx_png(raw, width=1920, height=1080):
    if len(raw) != width * height * 4:
        raise ValueError("invalid RGB buffer")
    rows = []
    for y in range(height):
        src = raw[y*width*4:(y+1)*width*4]
        rgb = bytearray(width*3)
        rgb[0::3], rgb[1::3], rgb[2::3] = src[2::4], src[1::4], src[0::4]
        rows.append(bytes(rgb))
    return png_bytes(width, height, rows)


def capture_pair():
    """Closest observed publication times after warmup, not exposure sync."""
    best = None
    with FrameClient("rgb", timeout=15) as rgb, FrameClient("xyz", timeout=15) as xyz:
        for i in range(30):
            rf, _ = rgb.receive_latest()
            with rf:
                xf, _ = xyz.receive_latest()
                with xf:
                    delta = abs(rf.host_time_us - xf.host_time_us)
                    if i >= 20 and (best is None or delta < best[0]):
                        best = (delta, xf.mapping[:], xf.sequence, rf.mapping[:],
                                rf.sequence, xf.host_time_us, rf.host_time_us)
    delta, raw, seq, color, rgb_seq, xt, rt = best
    return raw, seq, bgrx_png(color), {
        "xyz_sequence": seq, "rgb_sequence": rgb_seq,
        "xyz_host_time_us": xt, "rgb_host_time_us": rt,
        "publication_delta_ms": delta / 1000,
        "hardware_synchronized": False,
    }


def dot(a, b):
    return sum(x*y for x,y in zip(a,b))


def unit(v):
    n = math.sqrt(dot(v,v))
    return tuple(x/n for x in v)


def cross(a,b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def write_comparison(path, raw, result, rgb_png, pairing):
    """Independent RGB reference, XYZ-grid depth/mask, metric front and side."""
    points = list(struct.iter_unpack("<fff", raw))
    selected = set(result["component_pixels"])
    component = [points[i] for i in result["component_pixels"]]
    joints = result["joints"]
    positions = [j["position_m"] for j in joints if j["position_m"] is not None]
    floor = result.get("floor_up")
    up = unit(floor) if floor else (0,-1,0)
    right = unit(tuple((1 if i==0 else 0)-up[0]*up[i] for i in range(3)))
    forward = unit(cross(up,right))
    offset = result["camera_height_m"] if floor else 0
    def coords(p):
        return dot(right,p), dot(forward,p), dot(up,p)+offset
    extent = [coords(p) for p in component + positions] or [(0,0,0),(1,1,1)]
    lows = [min(p[i] for p in extent) for i in range(3)]
    highs = [max(p[i] for p in extent) for i in range(3)]
    if floor:
        lows[2] = min(lows[2],0)
        highs[2] = max(highs[2],0)
    scale = min(620/max(highs[0]-lows[0],highs[1]-lows[1],.1),
                620/max(highs[2]-lows[2],.1))
    # Depth is taken from the same calibrated XYZ grid, not a separately
    # published raw depth frame. Dim unselected points and color the mask.
    depth_rows=[]
    for y in range(424):
        row=bytearray()
        for x in range(512):
            i=y*512+x
            z=points[i][2]
            if not math.isfinite(z) or not .45<=z<=4.5:
                row.extend((0,0,0))
            else:
                level=round(40+190*(4.5-z)/4.05)
                row.extend((level//3,level,level//2) if i in selected else
                           (level//2,level//2,level//2))
        depth_rows.append(bytes(row))
    depth=png_bytes(512,424,depth_rows)
    lines=['<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="1440" height="1280" viewBox="0 0 1440 1280">',
           '<rect width="1440" height="1280" fill="#121821"/>']
    def label(x,y,t,size=16,color="#eee"):
        lines.append(f'<text x="{x}" y="{y}" font-family="sans-serif" font-size="{size}" fill="{color}">{escape(str(t))}</text>')
    def image(x,y,w,h,png):
        encoded=base64.b64encode(png).decode("ascii")
        lines.append(f'<image x="{x}" y="{y}" width="{w}" height="{h}" preserveAspectRatio="xMidYMid meet" xlink:href="data:image/png;base64,{encoded}"/>')
    label(20,25,"Kinect2Linux — diagnostic reference, not verified anatomical tracking",19)
    if pairing:
        label(20,47,f"RGB / XYZ broker publication difference: {pairing['publication_delta_ms']:.2f} ms (not exposure synchronization)",14)
    else:
        label(20,47,"RGB reference: timing unknown; not hardware synchronized",14)
    label(20,77,"RGB — unregistered reference only")
    label(740,77,"XYZ-grid depth + selected component (green)")
    image(20,90,680,360,rgb_png)
    image(740,90,680,360,depth)
    for axis,origin,title in ((0,0,"Front — horizontal / height"),(1,720,"Side — forward / height")):
        label(origin+20,485,title)
        def project(p):
            c=coords(p)
            return (origin+360+(c[axis]-(lows[axis]+highs[axis])/2)*scale,
                    820-(c[2]-(lows[2]+highs[2])/2)*scale)
        if floor:
            fy=820+(lows[2]+highs[2])/2*scale
            lines.append(f'<path d="M {origin+20} {fy:.2f} H {origin+700}" stroke="#38bdf8" stroke-dasharray="6 4"/>')
            label(origin+22,fy-5,"Floor: 0 m",12,"#38bdf8")
        for p in component[::max(1,len(component)//18000)]:
            x,y=project(p)
            lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="0.9" fill="#8496ac" opacity=".6"/>')
        for i,j in enumerate(joints):
            p=j["position_m"]
            parent=joints[j["parent"]]["position_m"]
            if p is None or parent is None or i==j["parent"]:
                continue
            x,y=project(p); a,b=project(parent)
            lines.append(f'<path d="M {a:.2f} {b:.2f} L {x:.2f} {y:.2f}" stroke="#fbbf24" stroke-width="2.5" fill="none"/>')
        for j in joints:
            p=j["position_m"]
            if p is None:
                continue
            x,y=project(p)
            lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="4" fill="#fbbf24"/>')
            label(x+6,y-5,j["name"],10)
        for pixel in result.get("endpoint_pixels",[]):
            if pixel is not None:
                x,y=project(points[pixel])
                lines.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="6" stroke="#38bdf8" fill="none"/>')
    label(20,1165,"Both metric views use the same scale. Yellow: inferred joints; cyan: surface extrema.",14)
    by_name={j["name"]:j for j in joints}
    for idx,n in enumerate(("spine_base","hip_left","hip_right","shoulder_left","shoulder_right","head")):
        h=by_name.get(n,{}).get("height_above_floor_m")
        label(20+(idx%3)*475,1195+(idx//3)*25,f"{n}: "+("unavailable" if h is None else f"{h:.3f} m above floor"),14)
    label(20,1260,"RGB is not geometrically registered to the depth camera. Joint heights are estimates.",13)
    lines.append('</svg>')
    with path.open("x", encoding="utf-8") as file:
        file.write("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--near", type=float, default=1.2)
    parser.add_argument("--far", type=float, default=3.0)
    parser.add_argument("--height", type=float, default=1.75)
    parser.add_argument("--half-width", type=float, default=.65)
    parser.add_argument("--delay", type=int, default=15)
    parser.add_argument("--standing-front", action="store_true", help="explicit standing, facing camera, arms down and uncrossed test")
    parser.add_argument("--pelvis-sections", action="store_true", help="estimate pelvis from separated-leg sections; requires --level-torso")
    parser.add_argument("--level-torso", action="store_true", help="controlled upright comparison; requires --standing-front")
    parser.add_argument("--floor-reference", type=Path, help="previous raw XYZ frame with visible floor; camera must not have moved")
    parser.add_argument("--input", type=Path, help="replay a locally saved raw XYZ frame")
    parser.add_argument("--rgb", action="store_true", help="capture RGB reference during live XYZ capture")
    parser.add_argument("--rgb-reference", type=Path, help="previous PNG reference for replay; timing unknown")
    parser.add_argument("--save-rgb", type=Path, help="save local RGB PNG for replay")
    parser.add_argument("--save-frame", type=Path, help="optional local raw XYZ capture; may contain private geometry")
    parser.add_argument("--output", type=Path, default=Path.home() / "kinect2-body-probe.svg")
    args = parser.parse_args()
    if not (.45 <= args.near < args.far <= 4.5 and .5 <= args.height <= 2.5 and .2 <= args.half_width <= 2.5 and 0 <= args.delay <= 120):
        parser.error("depth bounds or height outside supported range")
    if args.pelvis_sections and not args.level_torso:
        parser.error('--pelvis-sections requires --level-torso')
    if args.level_torso and not args.standing_front:
        parser.error('--level-torso requires --standing-front')
    if args.output.exists():
        parser.error("output already exists; choose a different --output path")
    exe = ROOT / "bin" / "kinect2-body-probe"
    if not exe.is_file():
        parser.error("build the kinect2-body-probe CMake target first")
    if args.save_frame and (args.save_frame.exists() or args.save_frame.resolve() == args.output.resolve()):
        parser.error("choose a new, distinct --save-frame path")
    if args.rgb and args.input:
        parser.error("--rgb needs live capture; use --rgb-reference for replay")
    if args.rgb_reference and (not args.input or args.rgb):
        parser.error("--rgb-reference requires --input")
    if args.save_rgb and not args.rgb:
        parser.error("--save-rgb requires --rgb")
    outputs=[p.resolve() for p in (args.output,args.save_frame,args.save_rgb) if p]
    if len(set(outputs))!=len(outputs) or any(p.exists() for p in outputs):
        parser.error("output paths must be distinct and new")
    rgb_png, pairing = None, None
    if args.input:
        raw = args.input.read_bytes()
        if len(raw) != 512*424*12:
            parser.error("invalid raw XYZ frame size")
        seq = "replay"
        if args.rgb_reference:
            rgb_png = args.rgb_reference.read_bytes()
            if not rgb_png.startswith(b"\x89PNG\r\n\x1a\n"):
                parser.error("RGB reference must be PNG")
    else:
        for seconds in range(args.delay, 0, -1):
            print(f"Capture starts in {seconds} s", flush=True)
            time.sleep(1)
        if args.rgb:
            raw, seq, rgb_png, pairing = capture_pair()
        else:
            with FrameClient("xyz", timeout=15) as camera:
                for _ in range(30):
                    with camera.receive() as frame:
                        raw = frame.mapping[:]
                        seq = frame.sequence
    if args.save_rgb:
        with args.save_rgb.open("xb") as file:
            file.write(rgb_png)
    if args.save_frame:
        with args.save_frame.open("xb") as file:
            file.write(raw)
    print(f"XYZ frame {seq}; running native CPU initialization...", flush=True)
    command = [str(exe), str(args.near), str(args.far), str(args.height), str(args.half_width),
               ("standing-front-sections" if args.pelvis_sections else "standing-front-level" if args.level_torso else "standing-front") if args.standing_front else "general"]
    if args.floor_reference:
        command.append(str(args.floor_reference))
    completed = subprocess.run(command, input=raw, stdout=subprocess.PIPE, check=True)
    result = json.loads(completed.stdout)
    if rgb_png is None:
        write_svg(args.output, raw, result)
    else:
        write_comparison(args.output, raw, result, rgb_png, pairing)
    result["rgb_pairing"] = pairing
    result["joint_heights_m"] = {j["name"]: j.get("height_above_floor_m") for j in result["joints"]}
    if pairing and pairing["publication_delta_ms"] > 80:
        print("Warning: RGB and XYZ publication times differ by more than 80 ms.")
    print(json.dumps({k:v for k,v in result.items() if k not in ("component_pixels","joints")}, indent=2))
    if args.pelvis_sections and not result.get("pelvis_from_sections"):
        print("No selected pelvis supported by sections; prior model retained if a pose exists.")
    if not result["floor_found"]:
        print("Floor not found: pose intentionally withheld. Check sensor framing.")
    if result["floor_source"] == "reference":
        print("Using floor from reference: valid only with stationary camera.")
    print("Local diagnostic:", args.output)
    print("This is an unverified candidate, not an accepted tracking state.")


if __name__ == "__main__":
    main()
