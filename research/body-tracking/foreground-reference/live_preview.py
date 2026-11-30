#!/usr/bin/env python3
"""Interactive M2 hardware experiment. One read-only Depth subscription."""
import argparse
import math
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "sdk" / "python"))
from kinect2_linux.frame_client import FrameClient, FrameTimeoutError
from foreground_reference import foreground_states, seeded_region


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--margin-mm", type=float, default=50.0)
    parser.add_argument("--socket", default=None, help="optional frame socket path")
    args = parser.parse_args()
    if not math.isfinite(args.margin_mm) or args.margin_mm < 0:
        parser.error("--margin-mm must be finite and nonnegative")
    try:
        import cv2
        import numpy as np
    except ImportError as exc:
        raise SystemExit("Preview requires NumPy and OpenCV with HighGUI support") from exc

    window = "Kinect2Linux M2 - Depth | Foreground | Seeded region"
    width, height = 512, 424
    baseline = None
    seed = None
    previous_sequence = None
    last_warning = -math.inf

    def click(event, x, y, flags, userdata):
        nonlocal seed
        # Click only in the left, native-resolution depth panel.
        if event == cv2.EVENT_LBUTTONDOWN and 0 <= x < width and 0 <= y < height:
            seed = (x, y)
            print("Seed:", seed, flush=True)

    def open_window():
        try:
            return cv2.getWindowProperty(window, cv2.WND_PROP_VISIBLE) > 0
        except cv2.error:
            return False

    def title(panel, message):
        cv2.putText(panel, message, (10, 23), cv2.FONT_HERSHEY_SIMPLEX,
                    0.55, (255, 255, 255), 1, cv2.LINE_AA)

    # Allow desktop resizing/maximizing; retain the three-panel aspect ratio.
    cv2.namedWindow(window, cv2.WINDOW_NORMAL | cv2.WINDOW_KEEPRATIO | cv2.WINDOW_GUI_NORMAL)
    cv2.resizeWindow(window, 1536, 424)
    try:
        cv2.setMouseCallback(window, click)
        cv2.imshow(window, np.zeros((height, width * 3, 3), dtype=np.uint8))
        print("B: capture empty-scene baseline; click Depth: select region; "
              "R: reset; Q/Esc: quit. No frames saved.", flush=True)
        with FrameClient("depth", socket_path=args.socket, timeout=2) as camera:
            while True:
                key = cv2.waitKey(1) & 0xff
                if key in (27, ord("q"), ord("Q")) or not open_window():
                    break
                if key in (ord("r"), ord("R")):
                    baseline, seed = None, None
                capture_baseline = key in (ord("b"), ord("B"))
                try:
                    frame, _ = camera.receive_latest()
                except FrameTimeoutError:
                    now = time.monotonic()
                    if now - last_warning >= 5:
                        print("No Depth frame in 2s; check broker status / USB.",
                              file=sys.stderr, flush=True)
                        last_warning = now
                    # A gap may indicate a capture restart; require a new baseline.
                    baseline, seed, previous_sequence = None, None, None
                    continue
                with frame:
                    depth = frame.as_numpy(copy=True)
                    sequence = frame.sequence
                if previous_sequence is not None and sequence <= previous_sequence:
                    baseline, seed = None, None
                    print("Sequence reset: capture a new empty baseline.", flush=True)
                previous_sequence = sequence
                if depth.shape != (height, width):
                    raise RuntimeError("unexpected depth dimensions")

                valid = np.isfinite(depth) & (depth >= 450) & (depth <= 4500)
                gray = np.zeros(depth.shape, dtype=np.uint8)
                gray[valid] = (32 + (4500 - depth[valid]) * 223 / 4050).astype(np.uint8)
                left = cv2.cvtColor(gray, cv2.COLOR_GRAY2BGR)
                middle = np.zeros_like(left)
                right = np.zeros_like(left)
                if capture_baseline:
                    baseline = depth.copy()
                    seed = None
                    print(f"Baseline seq={sequence}, valid={int(valid.sum())}/{depth.size}",
                          flush=True)

                if baseline is not None:
                    states = foreground_states(depth.ravel().tolist(),
                                               baseline.ravel().tolist(),
                                               width, height, margin_mm=args.margin_mm)
                    state_image = np.asarray(states, dtype=np.uint8).reshape(depth.shape)
                    middle[state_image == 1] = (0, 200, 0)  # foreground, green
                    middle[state_image == 2] = (0, 165, 255)  # unknown, orange
                    title(middle, f"Foreground: {int((state_image == 1).sum())} px")
                    if seed is not None:
                        mask = seeded_region(states, width, height, seed_xy=seed)
                        if mask is not None:
                            selected = np.asarray(mask, dtype=bool).reshape(depth.shape)
                            right[selected] = (255, 180, 0)
                            title(right, f"Selected: {int(selected.sum())} px")
                        else:
                            title(right, "Seed not foreground")
                        cv2.drawMarker(left, seed, (0, 255, 255),
                                       cv2.MARKER_CROSS, 15, 2)
                    else:
                        title(right, "Click on subject in Depth")
                else:
                    title(middle, "Empty scene: press B")
                    title(right, "No baseline")
                title(left, f"Depth | seq={sequence}")
                if not open_window():
                    break
                cv2.imshow(window, np.concatenate((left, middle, right), axis=1))
    finally:
        cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
