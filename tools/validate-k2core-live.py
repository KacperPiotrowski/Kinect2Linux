#!/usr/bin/env python3
"""Live SDK IPC gate using already validated K2Core broker; no images saved."""
import array
from collections import deque
import fcntl
import json
import os
from pathlib import Path
import socket
import stat
import struct
import subprocess
import sys
import threading
import time

HEADER = struct.Struct("!4sBBHIIIIQ")
GEOMETRY = {"R": (1, 1920, 1080), "I": (2, 512, 424), "D": (3, 512, 424)}
SDK_PIN = "173c85af04ff82b5f2ba66062cfc036aa77f43a0"
CORE_PIN = "112b2d9df888cf0b6545d317098524c8bca6e4ac"

def require(ok, message):
    if not ok:
        raise RuntimeError(message)

def event(label, **data):
    print(label, json.dumps(data, sort_keys=True), flush=True)

def exact(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        require(chunk, "control socket closed")
        data.extend(chunk)
    return bytes(data)

class Viewer:
    def __init__(self, path, kind, name):
        self.kind, self.name = kind, name
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.stop_event = threading.Event()
        self.lock = threading.Lock()
        self.count = 0
        self.records = deque(maxlen=20000)
        self.failure = None
        try:
            self.sock.settimeout(4)
            self.sock.connect(str(path))
            self.sock.sendall(kind.encode("ascii"))
            require(self.sock.recv(1) == b"K", "subscription rejected")
            self.sock.settimeout(0.25)
            self.thread = threading.Thread(target=self.receive, name=name)
            self.thread.start()
        except BaseException:
            self.sock.close()
            raise

    def receive(self):
        itemsize = array.array("i").itemsize
        seals = fcntl.F_SEAL_WRITE | fcntl.F_SEAL_GROW | fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_SEAL
        try:
            while not self.stop_event.is_set():
                try:
                    data, ancillary, flags, _ = self.sock.recvmsg(
                        HEADER.size, socket.CMSG_SPACE(itemsize),
                        socket.MSG_CMSG_CLOEXEC)
                except socket.timeout:
                    continue
                fds = []
                try:
                    for level, kind, payload in ancillary:
                        if level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS:
                            items = array.array("i")
                            items.frombytes(payload[:len(payload) // itemsize * itemsize])
                            fds.extend(items)
                    require(data, self.name + ": peer closed existing subscription")
                    require(not flags & (socket.MSG_TRUNC | socket.MSG_CTRUNC), "truncated frame")
                    require(len(data) == HEADER.size and len(fds) == 1, "invalid header or descriptor")
                    magic, kind, bpp, reserved, width, height, size, seq, stamp = HEADER.unpack(data)
                    require(magic == b"K2F1" and bpp == 4 and reserved == 0, "invalid wire metadata")
                    require((kind, width, height) == GEOMETRY[self.kind], "wrong stream geometry")
                    require(size == width * height * 4, "wrong frame extent")
                    fd = fds[0]
                    require(os.fstat(fd).st_size == size, "wrong memfd size")
                    require(fcntl.fcntl(fd, fcntl.F_GET_SEALS) & seals == seals, "unsealed frame")
                    # Read only one sample, never save scene data.
                    require(len(os.pread(fd, 4, size // 2 // 4 * 4)) == 4, "unreadable frame")
                    with self.lock:
                        self.count += 1
                        self.records.append((seq, stamp))
                finally:
                    for fd in fds:
                        os.close(fd)
        except Exception as exc:
            with self.lock:
                self.failure = str(exc)

    def snapshot(self):
        with self.lock:
            require(self.failure is None, self.name + ": " + str(self.failure))
            return self.count

    def window(self, begin, end):
        with self.lock:
            require(self.failure is None, self.name + ": " + str(self.failure))
            return [(seq, stamp) for seq, stamp in self.records if begin <= stamp < end]

    def close(self):
        self.stop_event.set()
        self.thread.join(timeout=3)
        require(not self.thread.is_alive(), "viewer thread did not finish")
        self.sock.close()

def control(path):
    body = json.dumps({"protocol_version": 1, "request_id": 1,
                       "op": "get_status", "params": {}}).encode()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(6)
        sock.connect(str(path))
        sock.sendall(struct.pack("!I", len(body)) + body)
        size, = struct.unpack("!I", exact(sock, 4))
        require(0 < size <= 1024 * 1024, "invalid control response size")
        reply = json.loads(exact(sock, size))
        require(reply.get("ok") is True and reply.get("request_id") == 1, "invalid control response")
        return reply["result"]

def free_lock(path):
    if not path.exists():
        require(not path.is_symlink(), "unsafe lock symlink")
        return True
    fd = os.open(path, os.O_RDWR | os.O_CLOEXEC | os.O_NOFOLLOW)
    try:
        info = os.fstat(fd)
        require(stat.S_ISREG(info.st_mode) and info.st_uid == os.geteuid()
                and info.st_nlink == 1 and not info.st_mode & 0o022, "unsafe sensor lock")
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        fcntl.flock(fd, fcntl.LOCK_UN)
        return True
    finally:
        os.close(fd)

def main():
    require(len(sys.argv) in (3, 4), "usage: python3 tools/validate-k2core-live.py EXISTING_OFFLINE_RESULTS NEW_LIVE_RESULTS [all|recovery]")
    mode = sys.argv[3] if len(sys.argv) == 4 else "all"
    require(mode in ("all", "recovery"), "invalid test mode")
    require(sys.stdin.isatty(), "run interactively in terminal")
    run = Path(sys.argv[1]).resolve(strict=True)
    out = Path(sys.argv[2]).resolve()
    os.umask(0o077)
    out.mkdir(mode=0o700, parents=False, exist_ok=False)
    offline = (run / "full.log").read_text()
    require("SDK: " + SDK_PIN in offline and "K2Core: " + CORE_PIN + " profile=simd" in offline
            and "===== INTEGRATION OFFLINE COMPLETE =====" in offline,
            "expected validated SIMD offline build not found")
    broker = run / "bin/kinect2-broker-hw"
    require(broker.is_file(), "missing validated broker")
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    info = runtime.lstat()
    require(runtime.is_absolute() and stat.S_ISDIR(info.st_mode)
            and info.st_uid == os.geteuid() and not info.st_mode & 0o077, "unsafe runtime dir")
    frame_path = runtime / "kinect2-frames.sock"
    lock_path = runtime / "kinect2-sensor.lock"
    ctl_path = runtime / ("k2core-test-" + str(os.getpid()) + ".sock")
    # Keep the actual shared runtime directory and lock. No alternate lock
    # namespace and never remove sockets belonging to an existing broker.
    for path in (frame_path, ctl_path, runtime / "kinect2-broker.sock"):
        require(not os.path.lexists(path), "stop existing broker; socket exists: " + str(path))
    require(free_lock(lock_path), "sensor lock busy")
    env = os.environ.copy()
    for key in ("LD_LIBRARY_PATH", "LD_PRELOAD", "LIBFREENECT2_PIPELINE",
                "LIBFREENECT2_RGB_TRANSFER_SIZE", "LIBFREENECT2_RGB_TRANSFERS",
                "LIBFREENECT2_IR_PACKETS", "LIBFREENECT2_IR_TRANSFERS",
                "LIBFREENECT2_LOGGER_LEVEL", "LIBUSB_DEBUG", "KMP_AFFINITY",
                "GOMP_CPU_AFFINITY", "GOMP_SPINCOUNT", "OMP_PROC_BIND",
                "OMP_PLACES", "OMP_SCHEDULE"):
        env.pop(key, None)
    env.update(LC_ALL="C", OMP_NUM_THREADS="4", OMP_DYNAMIC="FALSE",
               OMP_WAIT_POLICY="PASSIVE", OMP_THREAD_LIMIT="4", OMP_MAX_ACTIVE_LEVELS="1")
    linked = subprocess.check_output(["ldd", str(broker)], env=env, text=True)
    (out / "loader.log").write_text(linked)
    libs = [line.split()[2] for line in linked.splitlines()
            if line.split()[:2] == ["libfreenect2.so.0.3", "=>"]]
    require(len(libs) == 1 and Path(libs[0]).resolve(strict=True) ==
            (run / "engine-prefix/lib/libfreenect2.so").resolve(strict=True), "wrong runtime engine")
    viewers = []
    with (out / "broker.log").open("w") as log:
        proc = subprocess.Popen([str(broker), "--socket", str(ctl_path),
                                 "--allow-device-control", "--frame-preview", "--auto-streams"],
                                env=env, stdout=log, stderr=subprocess.STDOUT)
        event("BROKER", pid=proc.pid, engine=CORE_PIN, sdk=SDK_PIN, run=str(run), mode=mode)

        def status():
            require(proc.poll() is None, "broker exited during live test")
            state = control(ctl_path)
            require(state["hardware_engine"] == "k2core-0.3", "wrong hardware engine")
            for v in viewers:
                v.snapshot()
            return state

        def wait_state(label, predicate, seconds=20):
            deadline = time.monotonic() + seconds
            last = None
            next_log = 0.0
            while time.monotonic() < deadline:
                require(proc.poll() is None, "broker exited waiting for " + label)
                try:
                    state = status()
                except (FileNotFoundError, ConnectionRefusedError, socket.timeout):
                    time.sleep(0.1)
                    continue
                last = state
                if predicate(state):
                    event("STATE " + label, status=state)
                    return state
                if label in ("usb_lost", "replug") and time.monotonic() >= next_log:
                    event("WAIT " + label, usb=state["usb_detection"],
                          opened=state["sensor_open"], streaming=state["streaming"],
                          fault=state["hardware_fault"], preview=state["frame_preview"],
                          frame_counts=state["frame_counts"])
                    next_log = time.monotonic() + 1
                time.sleep(0.1)
            event("TIMEOUT " + label, last_status=last)
            raise RuntimeError("timed out waiting for " + label)

        def selected(state, rgb, depth, count):
            return (state["sensor_open"] and state["streaming"]
                    and state["selected"] == {"rgb": rgb, "ir_depth": depth}
                    and state["frame_preview"]["subscribers"] == count
                    and not state["hardware_fault"] and not state["frame_preview"]["last_error"])

        def add(kind, name):
            v = Viewer(frame_path, kind, name)
            viewers.append(v)
            return v

        def drop(v):
            v.close()
            viewers.remove(v)

        def measure(label, rgb, depth, seconds=10):
            wait_state(label, lambda s: selected(s, rgb, depth, len(viewers)))
            # Exclude startup/reconfiguration gaps from steady window.
            time.sleep(2)
            before = status()
            require(selected(before, rgb, depth, len(viewers)), "unexpected state before measurement")
            begin = time.monotonic_ns() // 1000
            time.sleep(seconds)
            end = time.monotonic_ns() // 1000
            time.sleep(0.2)  # allow in-flight packets to be read
            after = status()
            require(selected(after, rgb, depth, len(viewers)), "unexpected state after measurement")
            result = {}
            windows = {}
            for v in viewers:
                rows = v.window(begin, end)
                require(len(rows) >= 3, v.name + ": no sustained frame delivery")
                gaps = duplicates = backward = time_backward = 0
                intervals = []
                for (p, t), (q, u) in zip(rows, rows[1:]):
                    delta = (q - p) & 0xffffffff
                    if delta == 0:
                        duplicates += 1
                    elif delta >= 0x80000000:
                        backward += 1
                    else:
                        gaps += delta - 1
                    time_backward += u < t
                    intervals.append((u - t) / 1000)
                result[v.name] = {"count": len(rows), "fps": len(rows) * 1e6 / (end - begin),
                                  "gaps": gaps, "duplicate": duplicates, "backward": backward,
                                  "host_time_backward": time_backward,
                                  "max_interval_ms": max(intervals)}
                windows[v.name] = set(rows)
                require(not duplicates and not backward and not time_backward,
                        v.name + ": unexpected ordering in stable phase")
            overlap = len(windows["rgb1"] & windows["rgb2"]) if "rgb2" in windows and "rgb1" in windows else None
            if overlap is not None:
                require(overlap > 0, "RGB clients did not receive any shared frame")
            event("MEASURE " + label, clients=result, shared_rgb_frames=overlap,
                  seconds=(end-begin)/1e6, before=before["frame_counts"], after=after["frame_counts"],
                  broker_sequence_gaps=after["sequence_gaps"])
            # Gaps remain reported observations, not silent passes.
            require(not free_lock(lock_path), "streaming broker did not hold sensor lock")

        try:
            wait_state("idle", lambda s: not s["sensor_open"] and not s["streaming"]
                       and s["frame_preview"]["subscribers"] == 0)
            require(free_lock(lock_path), "idle sensor lock held")
            if mode == "all":
                r1 = add("R", "rgb1")
                measure("rgb_single", True, False)
                r2 = add("R", "rgb2")
                measure("rgb_two", True, False, 5)
                ir = add("I", "ir")
                dep = add("D", "depth")
                measure("all_four", True, True)
                drop(r2)
                measure("all_three", True, True, 5)
                drop(ir)
                drop(dep)
                measure("rgb_after_depth_removed", True, False, 5)
                ir = add("I", "ir")
                dep = add("D", "depth")
                measure("all_before_disconnect", True, True, 5)
            else:
                r1 = add("R", "rgb1")
                ir = add("I", "ir")
                dep = add("D", "depth")
                measure("recovery_baseline", True, True, 5)

            state = status()
            require(state["usb_detection"]["scan_ok"] and
                    state["usb_detection"]["device_count"] == 1,
                    "recovery test requires exactly one detected Kinect before unplug")
            print("GOTOWY DO ODLACZENIA? Przygotuj dostep do wtyczki USB. Nacisnij Enter, gdy bedziesz gotowy. Test jeszcze nie odlicza czasu.", flush=True)
            require(input() == "", "operator aborted")
            require(selected(status(), True, True, 3), "unexpected state before unplug")
            print("UNPLUG NOW: odlacz tylko USB danych Kinecta, zostaw zasilanie. Dopiero PO ODLACZENIU nacisnij Enter. Nie podlaczaj do nastepnego komunikatu.", flush=True)
            require(input() == "", "operator aborted")
            event("OPERATOR_CONFIRMED_UNPLUG", pid=proc.pid)
            wait_state("usb_lost", lambda s: not s["sensor_open"] and not s["streaming"]
                       and s["frame_preview"]["subscribers"] == 3
                       and bool(s["frame_preview"]["last_error"])
                       and s["usb_detection"]["scan_ok"]
                       and s["usb_detection"]["device_count"] == 0, 45)
            require(free_lock(lock_path), "faulted session retained lock")
            time.sleep(3)
            state = status()
            require(not state["sensor_open"] and state["frame_preview"]["subscribers"] == 3
                    and state["usb_detection"]["scan_ok"]
                    and state["usb_detection"]["device_count"] == 0,
                    "subscriptions lost, sensor still open or USB absence not confirmed")
            event("OFFLINE_CLIENTS_PRESERVED", pid=proc.pid, status=state)
            print("Podlacz ten sam Kinect do tego samego portu USB, nacisnij Enter.", flush=True)
            require(input() == "", "operator aborted")
            wait_state("replug", lambda s: selected(s, True, True, 3)
                       and s["usb_detection"]["scan_ok"]
                       and s["usb_detection"]["device_count"] == 1, 40)
            measure("all_after_replug_same_sockets", True, True)
            event("RECOVERY", pid=proc.pid, clients=[v.name for v in viewers])
            drop(r1)
            measure("depth_only", False, True, 5)
            drop(ir)
            drop(dep)
            wait_state("idle_after_last_client", lambda s: not s["sensor_open"]
                       and not s["streaming"] and s["frame_preview"]["subscribers"] == 0)
            require(free_lock(lock_path), "last client did not release sensor lock")
            event("PASS live SDK IPC and USB recovery", pid=proc.pid)
        finally:
            for v in viewers[:]:
                v.close()
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=20)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
                    raise RuntimeError("broker graceful shutdown timed out; own test process killed, inspect hardware before retry")
            require(proc.returncode == 0, "broker exit status " + str(proc.returncode))
    require(not os.path.lexists(frame_path) and not os.path.lexists(ctl_path),
            "test endpoints not removed")
    require(free_lock(lock_path), "sensor lock held after exit")
    print("===== SDK LIVE IPC COMPLETE =====", flush=True)

if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("FAIL:", exc, file=sys.stderr, flush=True)
        sys.exit(1)
