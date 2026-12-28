## Git Workflow

### Repository and branches

- `origin` is this fork; `upstream` is CrossPoint Reader. Never push to `upstream`.
- Work on the current branch, normally `main`. Create a branch only when asked,
  or suggest one for risky work such as a large upstream merge. Name it
  `<type>/<short-description>`.
- Use `main` as the comparison base. `develop` is an older line on `origin`, and
  upstream's integration branch on `upstream`.

### Commits

- Commit only when asked. Stage only the files or hunks for that change, and
  leave unrelated work in the tree alone.
- Prefer `<type>: <short summary>`, with type `feat`, `fix`, `refactor`, `docs`,
  `test`, `chore`, or `perf`. Add a body when the reason is not obvious.
- Do not commit failed builds or ignored outputs. Hardware testing and reviews
  are not required before a commit; say what was not tested.
- No assistant co-author or generated-by trailers.

### Pulling in upstream changes

- Cherry-pick with `git cherry-pick -x` to keep the original author and source
  commit. When the change was adapted, add an "Adapted to this fork:" note saying
  what was changed or left out.
- Keep fork behavior when resolving conflicts, and call out upstream changes that
  would alter it. Look for features this fork has removed or replaced.
- Check that cache and section versions do not collide with upstream's; see
  [versioning](generated-files-cache.md#cache-file-format-versioning).
- If upstream needs a newer FreeInk SDK, update the submodule pin as its own commit.
- `AGENTS.md` and `.agents/` are maintained by this fork. Keep the fork's version
  and port only useful technical facts. Do not restore upstream's review, scope,
  or contribution policy.
- After a batch, run the host tests and build `x4pro` and `default`. When the
  upstream release base changes, update `upstream_version` in `platformio.ini`.

### Versions and releases

- The fork's version is `version` under `[crosspoint]` in `platformio.ini`. Bump
  it in its own commit, only when asked.
- Publishing a GitHub release starts `.github/workflows/release.yml`. The tag must
  be `v<version>`, or `v<version>rc` for a prerelease.
- The release workflow builds every board in its matrix, and a full release also
  deploys the website. Before one, build `x4pro-gh_release` and `default`, and
  remind the developer of anything not tested on the device.

### Sending changes upstream

Only when asked. Start from `upstream/develop`, leave out fork-specific code, and
follow upstream's own contribution rules, including its scope and its rule that a
human writes the PR description.
