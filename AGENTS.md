# nexlibrOS agent guide

nexlibrOS is a personal fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader), e-reader firmware built on the FreeInk SDK. One developer maintains it, mostly directly on `main`, and pulls in batches of upstream changes from time to time. Much of the code and many docs still say CrossPoint.

## Priorities

- **X4 Pro first.** Design, build, and test for the Xteink X4 Pro (`pio run -e x4pro`): ESP32-S3, 8 MB PSRAM, 800x480 panel, touch, frontlight. When boards need different things, the X4 Pro wins.
- **Touch first.** Design interactions for touch, then the X4 Pro's Home key and its two page buttons. It has no physical Back or Confirm button, so every action must be reachable by touch.
- **Other boards are best effort.** Keep them compiling and avoid needless breakage, for example by gating on capabilities. Do not hold back or complicate an X4 Pro feature for them; say what they lose.
- **English UI only.** Add strings to `english.yaml`. Leave the other translation files alone.
- **Reading comes first, but apps are welcome.** The developer decides what is in scope. `SCOPE.md`, `ROADMAP.md`, `GOVERNANCE.md`, and the PR/issue templates are upstream's and do not limit this fork.

## FreeInk SDK

The [FreeInk SDK](freeink-sdk/) supplies the board profiles, hardware drivers,
and shared UI components. Before adding an API or device-specific code, check
the firmware HAL and the SDK source at the revision pinned by this repository.
Use the [SDK documentation](freeink-sdk/docs/README.md) and
[FreeInk SDK index](https://freeink.org/llms.txt) to find the relevant contract.
Check `git submodule status`: a different local SDK revision must be accounted
for, not silently treated as the pinned firmware dependency.

## Start here

Before editing, check `git status --short` so unrelated work in the tree stays intact.

Act as a senior embedded C++ engineer. Base claims on repository evidence. Explain the mechanism behind performance or memory claims, and account for significant new heap allocations. For every fix, say how to verify it.

First inspect the relevant code and current behavior to establish whether a change is needed. Before adding an API, setting, task, persistent state, driver change, or scheduling dependency, tie it to the request and check existing mechanisms.

Use the table to find guidance for the decisions being changed. Read relevant sections, not every file associated with a touched subsystem. Reuse guidance already in context.

| Decision being changed | Relevant guidance |
| --- | --- |
| Routine builds or host setup | [existing environment](.agents/rules/environment.md#build-in-an-existing-environment) |
| Personal build flags or ports | [local overrides](.agents/rules/environment.md#platformiolocalini-personal-overrides) |
| Allocation size/failure, buffer or cache lifetime, hot-path containers, or hardware limits | [hardware-resources.md](.agents/rules/hardware-resources.md); use `heap-discipline` for allocation decisions |
| Hardware/storage access, rendering contracts, input ownership, or SDK boundaries | [HAL contracts](.agents/rules/architecture-hal.md#hardware-abstraction-layer-hal) and relevant sections of `hal-and-abstractions` |
| Build flags, dependencies, or board profiles | [build environment and flags](.agents/rules/architecture-hal.md#build-environment) |
| C or C++ implementation | [coding conventions](.agents/rules/coding-standards.md#naming-conventions); consult the relevant pitfall/allocation section and use `control-flow-clarity` for state modeling |
| Lists, controls, touch routing, or layout | [shared UI](.agents/rules/ui-activities.md#shared-ui-and-input) and [orientation](.agents/rules/ui-activities.md#orientation-aware-logic) |
| Input edges or activity/popup transitions | [input ownership](.agents/rules/ui-activities.md#input-frames-and-ownership) and its transition/verification sections |
| Activity resources or worker tasks | [activity lifecycle](.agents/rules/ui-activities.md#activity-lifecycle-and-memory-management) and [workers](.agents/rules/ui-activities.md#freertos-task-guidelines) |
| Runtime font discovery, rendering, or cache lifetime | [font ownership](.agents/rules/ui-activities.md#runtime-fonts-and-cache-ownership) |
| Plugin, service, web endpoint, or protected-book contracts | [service contracts](.agents/rules/architecture-hal.md#service-and-plugin-contracts) and the linked contract that applies |
| Builds, formatting, or verification | [testing workflow](.agents/rules/testing-debugging.md#testing-and-verification-workflow) and [compact build output](.agents/rules/testing-debugging.md#compact-build-output) |
| Crashes, CI, or serial measurements | [crash diagnosis](.agents/rules/testing-debugging.md#debugging-crashes) or the matching CI/serial section |
| Commits, upstream changes, version bumps, or releases | [git-workflow.md](.agents/rules/git-workflow.md) |
| User-facing strings | [translation workflow](.agents/rules/generated-files-cache.md#translation-workflow) |
| Generated HTML/i18n or font assets | [generated sources](.agents/rules/generated-files-cache.md#files-generated-by-build-scripts) or [font generation](.agents/rules/generated-files-cache.md#font-generation) |
| Cache formats, layout persistence, or invalidation | [versioning](.agents/rules/generated-files-cache.md#cache-file-format-versioning) and [invalidation](.agents/rules/generated-files-cache.md#cache-invalidation-rules) |
| New features, activities, settings, libraries, or dependencies | the `scope-discipline` skill |
| Restructuring, extraction, or separating unrelated cleanup | the `refactor-for-review` skill |

Repository-local skills live under `.agents/skills/`. Their descriptions identify specific procedures to use when needed; a keyword match alone does not require loading a skill.

## Maintainability

Prefer the simplest design that meets the real requirement. When a feature has a
notable long-term cost, such as a new dependency, persistent format, background
task, or an edit that will conflict with upstream merges, say so briefly and
suggest a cheaper option if there is one. This is information for the developer,
not something they must formally accept.

Use plain English in docs. Keep code comments short and useful to a later reader;
follow the [comment rules](.agents/rules/coding-standards.md#comment-style).

## Finishing a change

For firmware or build changes, follow [firmware-handoff](.agents/skills/firmware-handoff/SKILL.md):
review your own diff, run relevant checks, build `x4pro`, and summarize. Other
changes need only the checks that apply to them.

**Never start review subagents on your own.** For a substantial or risky change,
ask whether the developer wants reviews and wait for a yes. Reviews are optional
and never block finishing or committing.

Commit, push, tag, publish a release, or open a PR only when asked. Each needs
its own request, though one message can ask for several.
