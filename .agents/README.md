# nexlibrOS agent instructions

The root `AGENTS.md` is the always-loaded policy and router. Detailed repository
facts live in `rules/`; reusable procedures and review axes live in `skills/`.
`CLAUDE.md` links to the root guide.

These files started as CrossPoint Reader's and are now maintained by this fork.
When upstream changes them, port useful technical facts and keep the fork's policy.

Each skill lives in a directory containing `SKILL.md`, with a matching
frontmatter `name`. Descriptions identify when to load a skill; a keyword match
alone does not require it. Keep skills short, anchor them on durable API/type/file
names, avoid line-number references that drift, and do not duplicate the root policy.

## Rules

- `environment.md`: PlatformIO and local configuration
- `hardware-resources.md`: target hardware and resource protocol
- `architecture-hal.md`: build flags, repository structure, and HAL boundaries
- `coding-standards.md`: C/C++ conventions and platform pitfalls
- `ui-activities.md`: touch, input, orientation, UI, activities, tasks, and fonts
- `testing-debugging.md`: build, formatting, emulator, CI, serial, crash, and verification procedures
- `git-workflow.md`: commits, upstream changes, versions, and releases
- `generated-files-cache.md`: generated sources, strings, local artifacts, and cache formats

## Optional reviews

The `review-*` skills are read-only review axes. They run only when the developer
asks for them or accepts an offer; see
[firmware-handoff](skills/firmware-handoff/SKILL.md).
