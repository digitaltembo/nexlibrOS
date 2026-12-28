---
name: firmware-handoff
description: Final checks and summary for completed firmware/build changes, with optional reviews that run only if the developer agrees. Use after implementation; excludes read-only audits and reviewer tasks.
---

# Firmware handoff

Run once per logical change, scaled to its size. A small fix needs a short
self-review, a build, and a few sentences.

## 1. Self-review and checks

Read the whole diff, including any SDK changes. Confirm that it meets the
request and that unrelated work in the tree is untouched. Check error paths,
resource lifetimes, touch behavior, and English strings where they changed.
Update `USER_GUIDE.md` when users would notice the change.

Then follow the [testing rule](../../rules/testing-debugging.md): format, run
the affected host tests, and build `x4pro` after the last firmware or build
edit. That rule says when to build another board. Do not repeat a check that is
still valid. Report a check that could not run as not run, never as a pass.

## 2. Offer reviews when they are worth it

Never start reviewers without a yes from the developer for this change. A
request to implement, finish, or commit is not a yes.

Offer reviews for substantial or risky changes: persistent formats, concurrency,
memory-heavy paths, storage, sleep/power, OTA, or large diffs. For small changes,
skip the question. When offering, name the axes that fit and recommend whether
to run them:

- [review-correctness](../review-correctness/SKILL.md): regressions and failure paths
- [review-architecture](../review-architecture/SKILL.md): long-term shape
- [review-embedded](../review-embedded/SKILL.md): memory, timing, and hardware
- [review-i18n-docs](../review-i18n-docs/SKILL.md): English strings and user docs

Put the question at the end of the summary, so the work is complete if the
answer is no.

If the developer agrees, run only the chosen axes, each in a separate read-only
subagent. Give each the request, comparison base, diff, and check results, with
this scope: "Inspect code, diffs, history, and recorded checks only. No file
writes, tests, builds, or new diagnostics; request needed checks from the main
agent." Leave the code unchanged while they run.

Verify each finding against reachable code before acting on it. Fix confirmed
problems within the request, rerun affected checks, and list what you rejected
or deferred. Ask again before another round.

## 3. Summarize

In plain English, cover what applies:

- what changed, and where;
- which checks ran, their results, and what was not checked;
- remaining risks, known costs to other boards, and notable long-term
  maintenance cost;
- short X4 Pro steps for anything only the device can confirm. Never claim
  hardware verification yourself.

No formal acceptance of the design is needed. Ask a question only when a real
decision is open.

**Done when:** checks have passed or gaps are reported, and the summary is given.
