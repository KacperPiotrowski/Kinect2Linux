# K2Core integration — first build and recovery gate

This is an isolated opt-in SDK candidate. The existing default legacy
engine, CLI bridges, services, Studio, IPC frame protocol, audio, AI,
and V4L2 conversion are not switched or redesigned by this change.

Engine pin: KacperPiotrowski/K2Core commit
112b2d9df888cf0b6545d317098524c8bca6e4ac (offline and native physical
validation in K2Core #56/#57). Development ABI 0.3.0/SONAME 0.3;
do not replace a 0.2 library under an already-built broker. Earlier
15-FPS WARM RGB anomaly remains a monitored limitation, not a resolved
root cause. No new warm retention policy.

## Offline build

From an isolated SDK worktree:

    bash tools/validate-k2core-integration.sh /path/to/local/K2Core /path/to/new-results-dir

Optional third argument: existing legacy libfreenect2-omp source directory
with its built build-omp/lib/libfreenect2.so, to also validate the rollback
build. No legacy bootstrap, downloads, system install, camera access or
service changes. K2CORE_PROFILE=portable selects baseline CPU ISA;
default simd requires an x86-64-v3 compatible host. Both profiles enable
OpenMP. The script pins the exact engine source, installs it only into
the new results directory, builds the SDK with matching exported CMake
target, runs all registered native tests, checks ELF SONAME and resolved
loader path, and checks hardware-free broker has no engine dependency.
The engine worktree and build outputs remain for later live trials.

Manual CMake selection:

    -DKINECT2_ENABLE_HARDWARE=ON -DKINECT2_ENGINE=k2core
    -DKINECT2_K2CORE_PREFIX=/absolute/private/prefix

Prefix must use CMAKE_INSTALL_LIBDIR=lib; matching freenect2 0.3.0
CONFIG and freenect2::freenect2 target required, no fallback to system
package. Exact version is an ABI guard, not a cryptographic source
pin; the validation runner supplies the exact source SHA. Keep all
outputs separate (CMAKE_RUNTIME_OUTPUT_DIRECTORY). Legacy remains
default; use -DKINECT2_ENGINE=legacy and LIBFREENECT2_DIR to rebuild it.
Never switch binary/library independently.

## Fault handling

The broker control loop owns all native lifecycle operations. Hardware
adapter reads K2Core diagnostics on the control owner only; worker
threads publish an atomic pump failure and never reopen the sensor.
Native reopen_required and transport_degraded are fault observations,
not proof of particular lost frames. On a K2Core fault:
 
- Stop/join pumps; native stop/close and device destruction precede
  listener destruction on faulted paths. A failed stop never authorizes
  restart on that object. The context outlives the device.
- DeviceSession closes faulted handles before releasing its existing
  cooperative USB lock; preserve no automatic hardware work with zero
  subscribers. Failed start and stop close the uncertain native session.
- AutoCapture checks faults before its unchanged-demand early return,
  reports an error and waits two seconds after close before reopening
  if demand remains. New pipeline/context on reopen. Manual mode closes
  faulted handles without autonomously starting them.
- The previous legacy sysfs emergency process-exit guard remains in
  the legacy/stub build. K2Core uses native fault observations and
  tested local drain rather than unconditional broker exit. This is
  not a guarantee of bounded teardown for arbitrary driver failures.
- Additive get_status fields hardware_engine and hardware_fault;
  AutoCapture last_error reports the failure while waiting for retry.
  These do not expose all per-stream K2Core diagnostic counters.
- Native pump validates geometry/format/status before publication and
  returns owned FrameMap on an exception. Existing SDK sequence-gap
  heuristic and IPC protocol remain unchanged; no timestamp forwarding
  or new buffering scheme here. The prior default sensor selection
  remains unchanged; do not infer multi-sensor identity guarantees.

New fake tests cover fault with unchanged subscription, cooldown,
failed reconfiguration, faulted start/stop, and releasing the lock.
Existing native tests remain active. This first gate does not prove
native adapter behavior on actual hardware or continuity of socket
subscribers after an unplug. Live SDK recovery and exact matching of
legacy/K2Core workloads follow after the build gate. The existing V4L2
standby behavior and client buffering need live review, not assumed
zero-latency clearing of previously delivered frames.

No default replacement until isolated actual SDK subscribers, V4L2,
disconnect/recovery, idle release, rollback and performance comparison
are validated. No changes to the earlier K2Core benchmark evidence.
