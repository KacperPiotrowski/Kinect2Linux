# Migrate an existing user service to the accepted K2Core release

K2Core 0.3 is ABI-incompatible with the old native library. Do not copy
a new .so over a legacy library, or replace the old broker in place.

This tool migrates the maintainer's existing managed, V4L2-enabled
user service after the offline, hardware IPC, Studio/Firefox and
balanced SDK benchmark gates. It is not a new-user installer.
The SDK and K2Core PR stacks remain draft until reviewed; their default
branch build/install paths are not switched by this operation.

Close all camera clients, stop the test broker and stop the existing
kinect2-broker.service if active. Leave the loopback device and audio
services alone. The standalone RGB service must be stopped, as before.

    python3 tools/migrate-k2core-service.py --activate OFFLINE_RESULTS BENCHMARK_FULL_LOG

The benchmark log must show all eight completed trials, the accepted
source pins and library/binary hashes, and matching/clean throughput
screens. The tool copies the actual accepted executable and ABI 0.3
shared object into a versioned private release directory under
~/.local/share/kinect2/releases. It verifies the relocated loader path
and original SHA-256 values, creates a dedicated launcher with the
validated four-thread passive OpenMP profile, then creates only
90-k2core-release.conf in the existing user unit's drop-in directory.
The managed unit, original launcher, legacy binary/library, enablement
state and other drop-ins remain intact. No sudo, build or downloads.

Activation starts the same named service and checks its actual
MainPID executable and mapped library, K2Core status, V4L2 readiness,
zero subscriptions and idle USB lock. It refuses to overwrite a
different override or release. On activation failure it stops the
attempted service, removes its matching override and reloads the
original unit configuration; the old service remains stopped until
the operator starts it. Inspect the journal if any check fails.

After activation, open Studio and Firefox, verify moving RGB/IR/Depth
and V4L2, then close clients and verify idle again. A successful idle
gate alone is not a production workload acceptance test. Preserve the
release and validation logs; do not delete the original library.

Rollback (close consumers first):

    python3 tools/migrate-k2core-service.py --rollback

This removes only the matching migration override, reloads and starts
the original unit; checks the original executable, non-0.3 library
mapping and idle readiness. Does not remove the K2Core release. Restore
K2Core with the same activation command after stopping the legacy
service. If the rollback itself fails, inspect the service journal;
do not remove sockets or the USB lock manually.

A locally migrated service is not the same as a merged upstream
default or a new installation path. Fresh install/build defaults,
stack review/merge, packaging, other hardware and energy optimization
remain distinct follow-up work. No thermal/energy claims are made here.
