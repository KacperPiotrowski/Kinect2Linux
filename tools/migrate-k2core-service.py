#!/usr/bin/env python3
"""Activate a benchmark-accepted K2Core broker as the existing user service.

No build, merge, sudo, legacy replacement, service enable/disable, audio
or kernel configuration change. Use --rollback to remove only our override.
This migrates an existing managed V4L2 installation, not a fresh installer.
"""
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import stat
import subprocess
import sys
import tempfile
import time

live = runpy.run_path(str(Path(__file__).with_name("validate-k2core-live.py")))
SDK_PIN, CORE_PIN = live["SDK_PIN"], live["CORE_PIN"]
require, control, free_lock = (live[k] for k in ("require", "control", "free_lock"))
SERVICE = "kinect2-broker.service"
RELEASE_NAME = "k2core-0.3-" + CORE_PIN[:12] + "-" + SDK_PIN[:12]
RELATIVE = ".local/share/kinect2/releases/" + RELEASE_NAME
DROP_TEXT = ("# Managed by Kinect2Linux K2Core migration.\n"
             "[Service]\nExecStart=\n"
             'ExecStart=/usr/bin/bash "%h/' + RELATIVE + '/run-broker"\n')
LAUNCHER = """#!/usr/bin/env bash
set -Eeuo pipefail
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
test -x "$HERE/bin/kinect2-broker-hw"
test -f "$HERE/lib/libfreenect2.so.0.3"
unset LD_PRELOAD
export LD_LIBRARY_PATH="$HERE/lib"
# Match the validated native profile; do not inherit transfer overrides.
for name in $(compgen -v); do
  case "$name" in
    LIBFREENECT2_*|LIBUSB_*|OMP_*|GOMP_*|KMP_*) unset "$name";;
  esac
done
export OMP_NUM_THREADS=4 OMP_DYNAMIC=FALSE OMP_WAIT_POLICY=PASSIVE
export OMP_THREAD_LIMIT=4 OMP_MAX_ACTIVE_LEVELS=1
exec "$HERE/bin/kinect2-broker-hw" --allow-device-control --frame-preview --auto-streams --v4l2-rgb
"""

def ctl(*args, check=True, capture=False):
    return subprocess.run(["systemctl", "--user", *args], check=check,
                          text=True, capture_output=capture)

def prop(name, unit=SERVICE):
    return ctl("show", "-p", name, "--value", unit, capture=True).stdout.strip()

def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()

def verify_benchmark(accepted, log):
    offline = (accepted / "full.log").read_text()
    require("SDK: " + SDK_PIN in offline and "K2Core: " + CORE_PIN + " profile=simd" in offline
            and "===== INTEGRATION OFFLINE COMPLETE =====" in offline, "missing accepted build")
    lines = log.read_text().splitlines()
    require("===== SDK BENCHMARK COMPLETE =====" in lines and
            "===== LEGACY ROLLBACK BUILD PASS =====" in lines, "missing benchmark completion")
    require(sum(line.startswith("TRIAL_PASS ") for line in lines) == 8,
            "incomplete benchmark trials")
    inputs = [json.loads(line[len("BUILD_INPUT "):]) for line in lines if line.startswith("BUILD_INPUT ")]
    summaries = [json.loads(line[len("SUMMARY "):]) for line in lines if line.startswith("SUMMARY ")]
    require(len(inputs) == 1 and len(summaries) == 2
            and {s["workload"] for s in summaries} == {"rgb", "all"}
            and all(s["rate_matched"] and s["client_sequences_clean"] and s["broker_gaps_clean"]
                    for s in summaries), "benchmark acceptance screens not passed")
    record = inputs[0]
    binary = accepted / "bin/kinect2-broker-hw"
    lib = (accepted / "engine-prefix/lib/libfreenect2.so").resolve(strict=True)
    require(record["sdk"] == SDK_PIN and record["core"] == CORE_PIN
            and digest(binary) == record["k2core_binary_sha256"]
            and digest(lib) == record["k2core_sha256"], "accepted binary/library changed")
    return binary, lib, record

def verify_loader(release):
    binary = release / "bin/kinect2-broker-hw"
    lib = release / "lib/libfreenect2.so.0.3"
    env = dict(os.environ, LD_LIBRARY_PATH=str(lib.parent))
    env.pop("LD_PRELOAD", None)
    output = subprocess.check_output(["ldd", str(binary)], env=env, text=True)
    rows = [line.split() for line in output.splitlines() if line.strip().startswith("libfreenect2.so")]
    require("not found" not in output and len(rows) == 1
            and rows[0][:2] == ["libfreenect2.so.0.3", "=>"]
            and Path(rows[0][2]).resolve(strict=True) == lib.resolve(strict=True),
            "release loader did not select installed K2Core")
    soname = subprocess.check_output(["readelf", "-d", str(lib)], text=True)
    require("Library soname: [libfreenect2.so.0.3]" in soname, "wrong SONAME")
    subprocess.run([str(binary), "--help"], env=env, check=True)

def assert_idle_endpoints(runtime):
    for name in ("kinect2-broker.sock", "kinect2-frames.sock"):
        require(not os.path.lexists(runtime / name), "existing socket: " + str(runtime / name))
    require(free_lock(runtime / "kinect2-sensor.lock"), "sensor lock busy")

def verify_service(release, runtime):
    deadline = time.monotonic() + 15
    last = None
    while time.monotonic() < deadline:
        if prop("ActiveState") == "active":
            pid = int(prop("MainPID"))
            if pid:
                try:
                    state = control(runtime / "kinect2-broker.sock")
                except (OSError, TimeoutError):
                    time.sleep(.25)
                    continue
                last = state
                binary = release / "bin/kinect2-broker-hw"
                lib = release / "lib/libfreenect2.so.0.3"
                require(Path(f"/proc/{pid}/exe").resolve(strict=True) == binary.resolve(strict=True),
                        "service executable does not match release")
                maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
                mapped = {line.split(maxsplit=5)[5] for line in maps
                          if len(line.split(maxsplit=5)) == 6 and "libfreenect2.so" in line}
                require(mapped == {str(lib.resolve(strict=True))}, "service loaded unexpected library")
                require(state["hardware_engine"] == "k2core-0.3", "wrong engine status")
                require(state["v4l2_rgb"]["ready"] and not state["v4l2_rgb"]["last_error"],
                        "V4L2 not ready")
                if (not state["sensor_open"] and not state["streaming"]
                        and not state["frame_preview"]["subscribers"]
                        and not state["v4l2_rgb"]["streaming_clients"]
                        and not state["hardware_fault"]
                        and not state["frame_preview"]["last_error"]
                        and free_lock(runtime / "kinect2-sensor.lock")):
                    print("ACTIVE", json.dumps({"pid": pid, "status": state}, sort_keys=True), flush=True)
                    return
        time.sleep(.25)
    raise RuntimeError("service did not reach idle-ready state: " + str(last))

def verify_legacy_service(home, runtime):
    launcher = (home / ".local/bin/kinect2-broker-run").resolve(strict=True)
    require(launcher.name == "run_broker_service.sh", "unexpected legacy launcher")
    binary = (launcher.parent.parent / "bin/kinect2-broker-hw").resolve(strict=True)
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        if prop("ActiveState") == "active":
            pid = int(prop("MainPID"))
            if pid:
                try:
                    state = control(runtime / "kinect2-broker.sock")
                except OSError:
                    time.sleep(.25)
                    continue
                require(Path(f"/proc/{pid}/exe").resolve(strict=True) == binary,
                        "legacy executable not restored")
                maps = Path(f"/proc/{pid}/maps").read_text()
                require("libfreenect2.so" in maps and "libfreenect2.so.0.3" not in maps,
                        "legacy library not restored")
                require(not state["sensor_open"] and not state["streaming"]
                        and not state["frame_preview"]["subscribers"]
                        and not state["v4l2_rgb"]["streaming_clients"]
                        and state["v4l2_rgb"]["ready"]
                        and free_lock(runtime / "kinect2-sensor.lock"),
                        "legacy service not idle-ready; close all clients and inspect status")
                print("LEGACY", json.dumps({"pid": pid, "status": state}, sort_keys=True), flush=True)
                return
        time.sleep(.25)
    raise RuntimeError("legacy service did not reach running state")

def main():
    if len(sys.argv) == 2 and sys.argv[1] in ("-h", "--help"):
        print("Usage: migrate-k2core-service.py --activate OFFLINE_RESULTS BENCHMARK_FULL_LOG")
        print("       migrate-k2core-service.py --rollback")
        return
    require((len(sys.argv) == 4 and sys.argv[1] == "--activate") or
            (len(sys.argv) == 2 and sys.argv[1] == "--rollback"), "invalid arguments; use --help")
    require(os.geteuid() != 0, "run as regular desktop user")
    os.umask(0o077)
    home = Path.home()
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    info = runtime.lstat()
    require(runtime.is_absolute() and stat.S_ISDIR(info.st_mode)
            and info.st_uid == os.geteuid() and not info.st_mode & 0o077,
            "unsafe runtime directory")
    unit = home / ".config/systemd/user" / SERVICE
    require(unit.is_file() and not unit.is_symlink() and
            "# Managed by Kinect2-Linux broker installer." in unit.read_text().splitlines(),
            "expected existing managed broker unit")
    require(Path(prop("FragmentPath")).resolve(strict=True) == unit.resolve(strict=True),
            "unexpected service unit fragment")
    drop_dir = unit.parent / (SERVICE + ".d")
    drop = drop_dir / "90-k2core-release.conf"
    require(not drop_dir.is_symlink() and not drop.is_symlink(), "symlinked override")
    release = home / RELATIVE
    if sys.argv[1] == "--rollback":
        require(drop.is_file() and drop.read_text() == DROP_TEXT, "no matching managed override")
        ctl("stop", SERVICE)
        assert_idle_endpoints(runtime)
        drop.unlink()
        ctl("daemon-reload")
        ctl("start", SERVICE)
        verify_legacy_service(home, runtime)
        print("===== LEGACY SERVICE RESTORED =====", flush=True)
        return
    require(not os.path.lexists(drop), "migration override already exists; use --rollback if needed")
    require(prop("ActiveState") in ("inactive", "failed"), "close clients and stop current broker")
    require(prop("ActiveState", "kinect2-rgb-webcam.service") in ("inactive", "failed"),
            "standalone legacy RGB service must be stopped")
    require("kinect2-broker-run" in prop("ExecStart"), "unexpected current service command")
    launcher = (home / ".local/bin/kinect2-broker-run").resolve(strict=True)
    require(launcher.name == "run_broker_service.sh"
            and (launcher.parent.parent / "bin/kinect2-broker-hw").is_file(),
            "missing original broker for rollback")
    require("KINECT2_BROKER_V4L2=1" in prop("Environment").split(),
            "expected original V4L2-enabled service configuration")
    print("Existing service enablement:", prop("UnitFileState"), flush=True)
    require(Path("/dev/video11").is_char_device()
            and Path("/sys/class/video4linux/video11/name").read_text().strip() == "Kinect v2 RGB",
            "expected existing Kinect v2 RGB V4L2 device")
    assert_idle_endpoints(runtime)
    binary, lib, record = verify_benchmark(Path(sys.argv[2]).resolve(strict=True),
                                           Path(sys.argv[3]).resolve(strict=True))
    require(not release.is_symlink(), "symlinked release")
    release.parent.mkdir(parents=True, exist_ok=True)
    if not release.exists():
        stage = Path(tempfile.mkdtemp(prefix=".k2core-stage-", dir=release.parent))
        try:
            (stage / "bin").mkdir()
            (stage / "lib").mkdir()
            shutil.copy2(binary, stage / "bin/kinect2-broker-hw")
            shutil.copy2(lib, stage / "lib/libfreenect2.so.0.3")
            (stage / "run-broker").write_text(LAUNCHER)
            (stage / "run-broker").chmod(0o700)
            (stage / "manifest.json").write_text(json.dumps(record, sort_keys=True, indent=2)+"\n")
            verify_loader(stage)
            stage.rename(release)
        finally:
            if stage.exists():
                shutil.rmtree(stage)
    require(digest(release / "bin/kinect2-broker-hw") == record["k2core_binary_sha256"]
            and digest(release / "lib/libfreenect2.so.0.3") == record["k2core_sha256"]
            and (release / "run-broker").read_text() == LAUNCHER, "existing release differs")
    verify_loader(release)
    drop_dir.mkdir(exist_ok=True)
    with drop.open("x") as f:
        f.write(DROP_TEXT)
    try:
        ctl("daemon-reload")
        require(str(release / "run-broker") in prop("ExecStart"),
                "service override not selected")
        ctl("reset-failed", SERVICE, check=False)
        ctl("start", SERVICE)
        verify_service(release, runtime)
    except BaseException:
        ctl("stop", SERVICE, check=False)
        if drop.is_file() and drop.read_text() == DROP_TEXT:
            drop.unlink()
        ctl("daemon-reload", check=False)
        print("Activation failed; removed managed override. Old service configuration restored, "
              "service left stopped. Inspect journal before starting legacy.", file=sys.stderr, flush=True)
        raise
    print("Release:", release, flush=True)
    print("===== K2CORE SERVICE ACTIVE / IDLE PASS =====", flush=True)

if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print("FAIL:", exc, file=sys.stderr, flush=True)
        sys.exit(1)
