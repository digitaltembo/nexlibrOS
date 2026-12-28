## Testing and Debugging

### Build Commands

Use the [existing environment](environment.md#build-in-an-existing-environment).
Build with `pio run -e x4pro`. Always pass `-e`: a bare `pio run` builds `default`,
which is the C3 X3/X4 firmware, not the X4 Pro.
Host suites use `pio run -t unit-tests` or their existing CMake/CTest commands.

Also build `default` when a change touches memory use, the HAL, build
configuration, the SDK pin, or code gated on PSRAM or touch, and before a release.
Build another board only when the change is specific to it. If a secondary board
breaks, report it; fix it when the fix is small, otherwise ask.

`scripts/emu_x4pro.sh` runs the `x4pro` build in the esp32sim emulator; run it
without arguments for usage. Use it to check UI changes when it is set up, but do
not report an emulator result as a device result.

### Compact build output

Send full build output to a log file and preserve the exit status. Report the
target and outcome; on failure, read only the relevant part of the log. A
sandbox/cache-lock failure is an environment issue, not a completed build.

### Code Quality

Use `./bin/clang-format-fix -g` on every host, including formatter diagnostics;
never invoke or probe raw `clang-format`. Run `pio check` when relevant.

### Testing and Verification Workflow

[firmware-handoff](../skills/firmware-handoff/SKILL.md) covers the final checks and
summary for firmware changes, including optional reviews.

Run the smallest meaningful regression checks for the changed contract. Reuse
green results until a change or failure invalidates them. Test-only, diagnostic,
documentation, and host-only changes use relevant lighter checks unless they
alter firmware output/build. Check ignored outputs before staging, using the
[generated-file rules](generated-files-cache.md#files-generated-by-build-scripts).

Suggested device checks are for the X4 Pro. Keep them short: the changed behavior
by touch, then the Home key and page buttons if affected. Check portrait first;
add the other orientations only when the change affects orientation-dependent
layout or input.

For memory-heavy changes, measure internal and PSRAM heaps and largest blocks
separately across repeated book, dictionary, font, or WiFi transitions. Free bytes
alone do not prove an allocation will fit. On the C3, aim for more than 50 KB free.
For layout changes, back up progress and verify affected cache regeneration,
including TXT/Markdown and partial-build resume when relevant.

### Debugging Crashes

Use serial traces to establish the failure path before changing resources.

- Heap/OOM: measure `HalMemory` internal/PSRAM statistics and largest blocks
  before/after the operation; account for peak coexistence, allocation failure,
  and activity cleanup. See [resource rules](hardware-resources.md#the-resource-protocol).
- Stack: inspect call chains and `uxTaskGetStackHighWaterMark()`; adjust stack
  or buffer placement from evidence, not a copied task size.
- Task lifetime: follow [activity cleanup](ui-activities.md#activity-lifecycle-and-memory-management)
  and shutdown before destruction; inspect shared-state synchronization.
- Cache corruption: reset only affected data after backup and check the
  [format contract](generated-files-cache.md#cache-file-format-versioning).
- Watchdog: inspect blocking I/O and loops against the configured timeout;
  preserve task scheduling/yield behavior when changing the work.

### CI/CD Pipeline Awareness

Inspect current matrices under `.github/workflows/` before claiming board
coverage. Preserve pinned core/packages and patches. Release/RC board-specific
asset naming must agree with OTA discovery. `ci.yml` runs for pull
requests, pushes to `master`, and by hand (Actions > CI (build) > Run workflow, or
`gh workflow run ci.yml --ref <branch>`). Pushes to `main` do not start it and releases
do not wait for it, so before a release run it by hand or rely on local checks.

### Serial Monitor Options

Use `python3 scripts/debugging_monitor.py` for enhanced logs or
`pio device monitor` / the IDE monitor. Device access and measurements remain
within the authorized task.

### Live Debugging Patterns

Use `LOG_DBG` for measurements, `LOG_LEVEL=2` for debug logging, and
`logSerial.flush()` when a crash may lose buffered output. Task stack diagnostics
use `uxTaskGetStackHighWaterMark()`; heap diagnostics follow `HalMemory`, not
a combined free-byte reading. The enhanced monitor plots PSRAM separately when
those log values are supplied.
