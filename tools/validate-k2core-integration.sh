#!/usr/bin/env bash
# Build-only integration gate; no sensor access, system install or service changes.
set -Eeuo pipefail
export LC_ALL=C
if [[ $# -lt 2 || $# -gt 3 ]]; then
    echo "Usage: bash tools/validate-k2core-integration.sh LOCAL_K2CORE_REPO NEW_RESULTS_DIR [LEGACY_LIBFREENECT2_DIR]" >&2
    exit 2
fi
SRC=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
CORE=$(realpath -- "$1")
RUN=$(realpath -m -- "$2")
test ! -e "$RUN"
LEGACY=""
if [[ $# == 3 ]]; then LEGACY=$(realpath -- "$3"); fi
umask 077
mkdir -p "$RUN"
exec > >(tee "$RUN/full.log") 2>&1
trap 'rc=$?; echo "FAIL integration at line $LINENO exit=$rc"; exit "$rc"' ERR
FINAL=112b2d9df888cf0b6545d317098524c8bca6e4ac
JOBS=${K2CORE_BUILD_JOBS:-$(nproc)}
[[ "$JOBS" =~ ^[1-9][0-9]*$ ]]
PROFILE=${K2CORE_PROFILE:-simd}
case "$PROFILE" in simd) V3=ON;; portable) V3=OFF;; *) echo "Invalid K2CORE_PROFILE"; exit 2;; esac
unset CFLAGS CXXFLAGS CPPFLAGS LDFLAGS LD_LIBRARY_PATH LD_PRELOAD
export CC=gcc CXX=g++
echo "===== KINECT2LINUX / K2CORE INTEGRATION BUILD ====="
echo "SDK: $(git -C "$SRC" rev-parse HEAD)"
echo "K2Core: $FINAL profile=$PROFILE"
g++ --version
cmake --version
pkg-config --modversion libusb-1.0 libturbojpeg
git -C "$CORE" worktree add --detach "$RUN/engine-source" "$FINAL"
cmake -S "$RUN/engine-source" -B "$RUN/engine-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
    -DCMAKE_INSTALL_PREFIX="$RUN/engine-prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DDEPENDS_DIR=OFF -DK2CORE_ENABLE_OPENMP=ON -DK2CORE_CPU_X86_64_V3="$V3" \
    -DBUILD_EXAMPLES=OFF -DBUILD_OPENNI2_DRIVER=OFF -DBUILD_STREAMER_RECORDER=OFF \
    -DENABLE_OPENGL=OFF -DENABLE_OPENCL=OFF -DENABLE_CUDA=OFF \
    -DENABLE_VAAPI=OFF -DENABLE_TEGRAJPEG=OFF -DENABLE_PROFILING=OFF
cmake --build "$RUN/engine-build" --parallel "$JOBS"
cmake --install "$RUN/engine-build"
readelf -d "$RUN/engine-prefix/lib/libfreenect2.so" | grep -F 'Library soname: [libfreenect2.so.0.3]'
cmake -S "$SRC" -B "$RUN/sdk-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$RUN/bin" \
    -DKINECT2_ENABLE_HARDWARE=ON -DKINECT2_ENGINE=k2core \
    -DKINECT2_K2CORE_PREFIX="$RUN/engine-prefix"
cmake --build "$RUN/sdk-build" --parallel "$JOBS"
ctest --test-dir "$RUN/sdk-build" --output-on-failure --timeout 60
echo "===== CHECK LOADER ====="
ldd "$RUN/bin/kinect2-broker-hw" | tee "$RUN/k2core.ldd"
expected=$(realpath "$RUN/engine-prefix/lib/libfreenect2.so")
actual=$(awk '$1 == "libfreenect2.so.0.3" && $2 == "=>" {print $3}' "$RUN/k2core.ldd")
test -n "$actual"
[[ $(realpath -- "$actual") == "$expected" ]]
if ldd "$RUN/bin/kinect2-broker" | grep -F 'libfreenect2.so'; then
    echo "Hardware-free broker unexpectedly links native engine"; exit 1
fi
"$RUN/bin/kinect2-broker-hw" --help
echo "===== K2CORE SDK BUILD / NATIVE TESTS PASS ====="

if [[ -n "$LEGACY" ]]; then
    echo "===== LEGACY ROLLBACK BUILD ====="
    cmake -S "$SRC" -B "$RUN/legacy-build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$RUN/legacy-bin" \
        -DKINECT2_ENABLE_HARDWARE=ON -DKINECT2_ENGINE=legacy \
        -DLIBFREENECT2_DIR="$LEGACY"
    cmake --build "$RUN/legacy-build" --parallel "$JOBS"
    ctest --test-dir "$RUN/legacy-build" --output-on-failure --timeout 60
    ldd "$RUN/legacy-bin/kinect2-broker-hw" | tee "$RUN/legacy.ldd"
    actual=$(awk '$1 ~ /^libfreenect2\.so/ && $2 == "=>" {print $3}' "$RUN/legacy.ldd")
    test -n "$actual"
    [[ $(realpath -- "$actual") == "$(realpath "$LEGACY/build-omp/lib/libfreenect2.so")" ]]
    "$RUN/legacy-bin/kinect2-broker-hw" --help
    echo "===== LEGACY ROLLBACK BUILD PASS ====="
else
    echo "Legacy rollback build not requested; legacy runtime still pending validation."
fi
echo "===== INTEGRATION OFFLINE COMPLETE ====="
echo "Results: $RUN"
echo "No camera accessed. Next: isolated broker live consumer test."
