#!/usr/bin/env python3
"""Compare the existing legacy deployment and accepted K2Core SDK broker.
No image retention, system install, V4L2 writer, GUI, or service changes.
"""
import hashlib
import json
import os
from pathlib import Path
import runpy
import stat
import statistics
import subprocess
import sys
import time

live = runpy.run_path(str(Path(__file__).with_name("validate-k2core-live.py")))
Viewer, control, free_lock, require, event = (
    live[key] for key in ("Viewer", "control", "free_lock", "require", "event"))
SDK_PIN, CORE_PIN = live["SDK_PIN"], live["CORE_PIN"]
HZ = os.sysconf("SC_CLK_TCK")

def command(args, env=None):
    return subprocess.check_output(args, text=True, env=env).strip()

def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def linked_engine(binary, env):
    output = command(["ldd", str(binary)], env)
    require("not found" not in output, "unresolved binary dependency")
    rows = [line.split() for line in output.splitlines()
            if line.strip().startswith("libfreenect2.so")]
    require(len(rows) == 1 and rows[0][1] == "=>", "expected exactly one native engine")
    return Path(rows[0][2]).resolve(strict=True), output

def cpu_seconds(pid):
    fields = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    return (int(fields[11]) + int(fields[12])) / HZ

def memory(pid):
    vals = {}
    for line in Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines():
        key, sep, value = line.partition(":")
        if sep and key in ("Rss", "Pss"):
            vals[key] = int(value.split()[0])
    require(set(vals) == {"Rss", "Pss"}, "missing memory measurements")
    return vals

def frame_stats(viewer, start, end):
    rows = viewer.window(start, end)
    require(len(rows) >= 3, viewer.name + ": no sustained delivery")
    gaps = duplicates = backward = time_backward = 0
    intervals = []
    for (p, t), (q, u) in zip(rows, rows[1:]):
        delta = (q-p) & 0xffffffff
        if not delta:
            duplicates += 1
        elif delta >= 0x80000000:
            backward += 1
        else:
            gaps += delta-1
        time_backward += u < t
        intervals.append((u-t)/1000)
    return dict(count=len(rows), fps=len(rows)*1e6/(end-start),
                gaps=gaps, duplicate=duplicates, backward=backward,
                host_time_backward=time_backward, max_interval_ms=max(intervals))

def trial(binary, engine, workload, index, runtime, env, out):
    lock = runtime / "kinect2-sensor.lock"
    frame = runtime / "kinect2-frames.sock"
    ctl = runtime / f"k2bench-{os.getpid()}.sock"
    for path in (frame, ctl, runtime / "kinect2-broker.sock"):
        require(not os.path.lexists(path), "stop existing broker; socket exists: " + str(path))
    require(free_lock(lock), "sensor lock busy")
    kinds = "R" if workload == "rgb" else "RID"
    viewers = []
    label = f"{index:02d}-{workload}-{engine}"
    event("TRIAL", trial_label=label)
    with (out / (label + ".broker.log")).open("w") as log:
        proc = subprocess.Popen([str(binary), "--socket", str(ctl),
                                 "--allow-device-control", "--frame-preview", "--auto-streams"],
                                env=env, stdout=log, stderr=subprocess.STDOUT)
        def status():
            require(proc.poll() is None, "broker exited")
            s = control(ctl)
            require(s["hardware_engine"] == engine, "unexpected hardware engine")
            for v in viewers:
                v.snapshot()
            return s
        def wait(predicate, label):
            deadline = time.monotonic() + 25
            last = None
            while time.monotonic() < deadline:
                try:
                    last = status()
                except (FileNotFoundError, ConnectionRefusedError, TimeoutError):
                    time.sleep(.1)
                    continue
                if predicate(last):
                    return last
                time.sleep(.1)
            event("TIMEOUT", phase=label, status=last)
            raise RuntimeError("timeout " + label)
        def active(s):
            return (s["sensor_open"] and s["streaming"]
                    and s["selected"] == {"rgb": True, "ir_depth": workload == "all"}
                    and s["frame_preview"]["subscribers"] == len(kinds)
                    and not s["frame_preview"]["last_error"] and not s["hardware_fault"]
                    and s["usb_detection"]["scan_ok"] and s["usb_detection"]["device_count"] == 1)
        def idle(s):
            return not s["sensor_open"] and not s["streaming"] and s["frame_preview"]["subscribers"] == 0
        try:
            wait(idle, "initial idle")
            for kind in kinds:
                viewers.append(Viewer(frame, kind, kind))
            wait(active, "streaming")
            time.sleep(5)
            before = status()
            require(active(before), "state changed during warmup")
            require(not free_lock(lock), "active sensor lock missing")
            m0 = memory(proc.pid)
            c0 = cpu_seconds(proc.pid)
            begin = time.monotonic_ns() // 1000
            time.sleep(10)
            m1 = memory(proc.pid)
            time.sleep(10)
            end = time.monotonic_ns() // 1000
            c1 = cpu_seconds(proc.pid)
            m2 = memory(proc.pid)
            time.sleep(.2)
            after = status()
            require(active(after), "state changed during measurement")
            stats = {v.name: frame_stats(v, begin, end) for v in viewers}
            deltas = {key: after["frame_counts"][key] - before["frame_counts"][key]
                      for key in before["frame_counts"]}
            gaps = {key: after["sequence_gaps"][key] - before["sequence_gaps"][key]
                    for key in before["sequence_gaps"]}
            duration = (end-begin)/1e6
            result = dict(trial=index, engine=engine, workload=workload,
                          duration_s=duration, cpu_s=c1-c0,
                          cpu_pct=(c1-c0)*100/duration,
                          rss_kib=statistics.median(m["Rss"] for m in (m0,m1,m2)),
                          pss_kib=statistics.median(m["Pss"] for m in (m0,m1,m2)),
                          memory_samples=[m0,m1,m2], clients=stats,
                          broker_delta=deltas, broker_gap_delta=gaps,
                          before=before["frame_counts"], after=after["frame_counts"])
            event("MEASURE", **result)
            while viewers:
                viewers.pop().close()
            wait(idle, "last client release")
            require(free_lock(lock), "idle sensor lock held")
        finally:
            while viewers:
                viewers.pop().close()
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=20)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
                    raise RuntimeError("own test broker killed after shutdown timeout")
            require(proc.returncode == 0, "broker exit " + str(proc.returncode))
    require(not os.path.lexists(frame) and not os.path.lexists(ctl), "endpoints not cleaned up")
    require(free_lock(lock), "sensor lock held after shutdown")
    event("TRIAL_PASS", trial_label=label)
    return result

def main():
    require(len(sys.argv) in (5, 6),
            "usage: benchmark-k2core-sdk.py OFFLINE_RESULTS LEGACY_SDK_ROOT LEGACY_SOURCE NEW_RESULTS [VALIDATED_LEGACY_RESULTS]")
    reuse = Path(sys.argv[5]).resolve(strict=True) if len(sys.argv) == 6 else None
    accepted, original, legacy = (Path(arg).resolve(strict=True) for arg in sys.argv[1:4])
    out = Path(sys.argv[4]).resolve()
    os.umask(0o077)
    out.mkdir(mode=0o700, exist_ok=False)
    source = Path(__file__).resolve().parents[1]
    require(not command(["git", "-C", str(source), "diff", "--name-only", SDK_PIN, "HEAD",
                         "--", "CMakeLists.txt", "core", "src", "workers", "tests/native"]),
            "SDK source differs from accepted revision")
    require(not command(["git", "-C", str(source), "status", "--porcelain"]),
            "benchmark source worktree must be clean")
    offline = (accepted / "full.log").read_text()
    require("SDK: " + SDK_PIN in offline and "K2Core: " + CORE_PIN + " profile=simd" in offline
            and "===== INTEGRATION OFFLINE COMPLETE =====" in offline, "missing accepted build")
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    info = runtime.lstat()
    require(runtime.is_absolute() and stat.S_ISDIR(info.st_mode) and info.st_uid == os.geteuid()
            and not info.st_mode & 0o077, "unsafe runtime dir")
    for path in (runtime / "kinect2-broker.sock", runtime / "kinect2-frames.sock"):
        require(not os.path.lexists(path), "close Studio/Firefox and stop broker first: " + str(path))
    require(free_lock(runtime / "kinect2-sensor.lock"), "sensor lock busy")
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(("OMP_", "GOMP_", "KMP_", "LIBFREENECT2_", "LIBUSB_")) or key in (
            "LD_LIBRARY_PATH", "LD_PRELOAD", "CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS"):
            env.pop(key)
    env.update(LC_ALL="C", CC="gcc", CXX="g++", OMP_NUM_THREADS="4", OMP_DYNAMIC="FALSE",
               OMP_WAIT_POLICY="PASSIVE", OMP_THREAD_LIMIT="4", OMP_MAX_ACTIVE_LEVELS="1")
    expected = (legacy / "build-omp/lib/libfreenect2.so").resolve(strict=True)
    old_lib, old_ldd = linked_engine(original / "bin/kinect2-broker-hw", env)
    require(old_lib == expected, "legacy source path does not match original broker ldd")
    require(".so.0.3" not in old_ldd, "original broker is not legacy")
    new = accepted / "bin/kinect2-broker-hw"
    new_lib, new_ldd = linked_engine(new, env)
    require(new_lib == (accepted / "engine-prefix/lib/libfreenect2.so").resolve(strict=True)
            and "libfreenect2.so.0.3 =>" in new_ldd, "wrong K2Core library")
    event("BUILD_INPUT", sdk=SDK_PIN, core=CORE_PIN, legacy_source=str(legacy),
          legacy_library=str(expected), legacy_sha256=digest(expected),
          k2core_sha256=digest(new_lib), k2core_binary_sha256=digest(new))
    (out / "original.ldd").write_text(old_ldd+"\n")
    (out / "k2core.ldd").write_text(new_ldd+"\n")
    cache = legacy / "build-omp/CMakeCache.txt"
    if cache.exists():
        keys = ("CMAKE_BUILD_TYPE:", "CMAKE_CXX_FLAGS:", "CMAKE_CXX_FLAGS_RELEASE:",
                "CMAKE_CXX_COMPILER:", "CMAKE_SHARED_LINKER_FLAGS:", "ENABLE_", "BUILD_SHARED_LIBS:")
        (out / "legacy-build-flags.txt").write_text("\n".join(
            line for line in cache.read_text().splitlines() if line.startswith(keys))+"\n")
    if reuse is not None:
        previous = (reuse.parent / "full.log").read_text()
        require("===== LEGACY ROLLBACK BUILD PASS =====" in previous,
                "previous rollback validation not found")
        inputs = [json.loads(line[len("BUILD_INPUT "):])
                  for line in previous.splitlines() if line.startswith("BUILD_INPUT ")]
        require(len(inputs) == 1, "expected exactly one previous build record")
        prior = inputs[0]
        require(prior["sdk"] == SDK_PIN and prior["core"] == CORE_PIN
                and prior["legacy_sha256"] == digest(expected)
                and prior["k2core_sha256"] == digest(new_lib)
                and prior["k2core_binary_sha256"] == digest(new),
                "previous build provenance changed")
        cache_text = (reuse / "legacy-build/CMakeCache.txt").read_text()
        settings = dict((line.split(":", 1)[0], line.split("=", 1)[1])
                        for line in cache_text.splitlines()
                        if line and not line.startswith(("#", "//")) and ":" in line and "=" in line)
        require(settings.get("KINECT2_ENGINE") == "legacy"
                and settings.get("KINECT2_ENABLE_HARDWARE") == "ON"
                and settings.get("CMAKE_BUILD_TYPE") == "Release"
                and Path(settings["LIBFREENECT2_DIR"]).resolve(strict=True) == legacy
                and Path(settings["CMAKE_RUNTIME_OUTPUT_DIRECTORY"]).resolve(strict=True)
                    == reuse / "legacy-bin", "previous build configuration differs")
        old_source = settings["CMAKE_HOME_DIRECTORY"]
        require(not command(["git", "-C", old_source, "diff", "--name-only", SDK_PIN, "HEAD",
                             "--", "CMakeLists.txt", "core", "src", "workers", "tests/native"])
                and not command(["git", "-C", old_source, "status", "--porcelain"]),
                "previous source differs from accepted SDK")
        old = reuse / "legacy-bin/kinect2-broker-hw"
        require(old.is_file(), "missing validated legacy executable")
        event("REUSE_LEGACY", results=str(reuse), binary_sha256=digest(old))
    else:
        # Only rebuild SDK against the exact existing legacy library, not K2Core.
        subprocess.run(["cmake", "-S", str(source), "-B", str(out/"legacy-build"), "-G", "Ninja",
                        "-DCMAKE_BUILD_TYPE=Release", "-DKINECT2_ENABLE_HARDWARE=ON",
                        "-DKINECT2_ENGINE=legacy", "-DLIBFREENECT2_DIR="+str(legacy),
                        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY="+str(out/"legacy-bin")], env=env, check=True)
        subprocess.run(["cmake", "--build", str(out/"legacy-build"), "--parallel", "4"], env=env, check=True)
        subprocess.run(["ctest", "--test-dir", str(out/"legacy-build"), "--output-on-failure",
                        "--timeout", "60"], env=env, check=True)
        old = out/"legacy-bin/kinect2-broker-hw"
    actual, ldd = linked_engine(old, env)
    require(actual == expected, "rebuilt legacy SDK links wrong engine")
    (out/"legacy.ldd").write_text(ldd+"\n")
    subprocess.run([str(old), "--help"], env=env, check=True)
    print("===== LEGACY ROLLBACK BUILD PASS =====", flush=True)
    print("Keep camera, lighting and scene unchanged. No USB unplug during benchmark.", flush=True)
    binaries = {"legacy": old, "k2core-0.3": new}
    results = []
    with (out/"metrics.jsonl").open("w") as metrics:
        for workload in ("rgb", "all"):
            for engine in ("legacy", "k2core-0.3", "k2core-0.3", "legacy"):
                row = trial(binaries[engine], engine, workload, len(results)+1, runtime, env, out)
                results.append(row)
                metrics.write(json.dumps(row, sort_keys=True)+"\n")
                metrics.flush()
                time.sleep(2)
    for workload in ("rgb", "all"):
        groups = {engine: [r for r in results if r["engine"] == engine and r["workload"] == workload]
                  for engine in binaries}
        medians = {engine: {key: statistics.median(r[key] for r in rows)
                            for key in ("cpu_pct", "cpu_s", "rss_kib", "pss_kib")}
                   for engine, rows in groups.items()}
        # Throughput screen only: no exposure or pixel equivalence measurement.
        streams = ("R",) if workload == "rgb" else ("R","I","D")
        rate_matched = all(max(r["clients"][k]["fps"] for r in results if r["workload"] == workload)
                           / min(r["clients"][k]["fps"] for r in results if r["workload"] == workload)
                           <= 1.02 for k in streams)
        clean = all(not any(v[field] for field in ("gaps","duplicate","backward","host_time_backward"))
                    for r in results if r["workload"] == workload for v in r["clients"].values())
        broker_clean = all(all(v == 0 for v in r["broker_gap_delta"].values())
                           for r in results if r["workload"] == workload)
        event("SUMMARY", workload=workload, medians=medians,
              rate_matched=rate_matched, client_sequences_clean=clean, broker_gaps_clean=broker_clean,
              relative_change_pct={key: 100*(medians["k2core-0.3"][key]/medians["legacy"][key]-1)
                                   for key in ("cpu_pct","rss_kib","pss_kib")})
    print("===== SDK BENCHMARK COMPLETE =====", flush=True)

if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("FAIL:", exc, file=sys.stderr, flush=True)
        sys.exit(1)
