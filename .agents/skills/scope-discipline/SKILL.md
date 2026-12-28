---
name: scope-discipline
description: Cost and placement check for new surface. Use when adding features, activities, libraries, settings, or dependencies to the firmware.
---

# Scope Discipline

The developer decides what belongs in nexlibrOS. A feature request is already in
scope; do not refuse it or argue against it by citing upstream's `SCOPE.md`.
This skill is for choosing the cheapest good way to build it and pointing out
real costs early.

## Choose where it goes

Trace the affected flow and stop at the first option that fully meets the request:

1. An existing setting, activity, configuration, or documentation change.
2. A Lua app in `lua/apps/`, for standalone utilities and games: they cost no
   firmware flash and do not conflict with upstream. See
   [lua-apps.md](../../../docs/lua-apps.md).
3. An SD-card plugin, for service integrations. See
   [sd-plugins.md](../../../docs/sd-plugins.md).
4. An existing helper, SDK capability through the HAL, or installed dependency.
5. The minimum new firmware code.

Leave out speculative hooks and scaffolding. Add a new screen only when an
existing one does not fit.

## Check the costs

Mention only the costs that matter for this feature:

- **Resources:** peak internal RAM, PSRAM, largest block, and flash/OTA headroom
  on the X4 Pro. Label estimates and measurements. Use
  `scripts/firmware_size_history.py` or `scripts/script_profile_mem.sh` for
  footprint comparisons.
- **Other boards:** gate features that need touch or PSRAM on the capability, so
  boards without it still build and run without the feature.
- **Power and lifetime:** network and task lifetimes, retries, sleep, and cleanup.
  Follow the [worker rules](../../rules/ui-activities.md#freertos-task-guidelines).
- **Long-term maintenance:** new dependencies, persistent formats, failure paths,
  and edits to files that upstream changes often. Prefer separate files and small
  hooks over broad edits to upstream code.

If a cost is high, say so once, with a cheaper alternative, and let the
developer choose.

## Settings are not free

A new setting must be persisted, migrated, validated, and rendered, and it adds
combinations to test. Prefer a sensible default unless the developer asks for a
setting or the choice is a genuine preference.
