---
name: icpp-pro-release
description: Release ceremony for icpp-pro + icpp-candid — the long fuzz run's run-or-skip recommendation, version bump, the deep reviews, sibling verification in CI, the upgrade gate, the tag-triggered trusted-publishing release, and the follow-ups
disable-model-invocation: false
user-invocable: true
---

# Release icpp-pro

`README-release-guide.md` (repo root) is the source of truth: follow it section
by section, in order. This skill only lists what is easy to get wrong.

- **Before anything else,** read the maintainer's `todo/TODOS.md` in the main
  checkout (git-ignored, so a worktree has none; else ask for the open items)
  and do or raise every item that changes the release process (the guide's
  first section).
- **At the start, recommend to run or skip the 3.5-hour fuzz run,** with your
  reasons, from the diffs the guide names ("Recommend to run or skip the long
  fuzz run"). The maintainer decides; go on with the steps that do not depend
  on the answer. State a skipped run in the release notes.
- **Every test gate is a CI run, except `make check-sibling-pins`, which
  you run yourself:** the upgrade test (`cicd-ubuntu`'s `upgrade` legs), the
  sibling verification (`siblings-verify`), the rest of CI and, when the
  maintainer chose it, the long fuzz run. A local `upgrade-test-*`,
  `siblings-verify-*` or `all-tests` run counts for no gate; start debugging a
  red leg from its CI log.
- **Start the long work right after the version bump, in parallel:** the
  review-only PRs and their deep reviews, and, when the maintainer chose the
  long fuzz run, `fuzz.yml` with `seconds=3600`. The version-bump push starts
  `siblings-verify`, demos leg included, and `cicd-ubuntu` with its upgrade
  test by itself; a run counts only if it started after the icpp-candid commit
  to tag reached `main`.
  Wait on each run in the background, one wait per run, with a time limit
  that fits the run (the fuzz run takes about 3.5 hours): with
  `gh-wait run <run id>` when the maintainer's own instructions ("Keeping me
  informed") describe that tool, else with
  `sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/<repo> <run id>`
  (a run that was just created has no jobs yet, and the watch would return at
  once).
  Wherever the guide watches a run, take the run's ID (from the URL
  `gh workflow run` prints, or from the guide's `gh run list` lookup), run
  only that part of its command, and wait on the ID that way. Never watch in
  the foreground or write a watcher of your own. Send the maintainer a
  one-line status at each milestone and during long waits.
- **The Claude Security change scan runs in the maintainer's Docker runner,**
  as the maintainer's own instructions ("Release PRs: a deep review on top")
  describe; only the maintainer has it, and it always scans at high
  effort. Run it in each repo, with the previous release tag written out
  (e.g. `v7.3.0`, not `$PREV`), `main` as the release branch and the repo's
  main checkout as the repo root, and again after a fix merges. First check
  that checkout is on a clean `main`, then `git pull --ff-only` there, then
  check that `main` equals `origin/main`; if any step fails, stop and ask the
  maintainer. If the runner cannot run, stop and tell the maintainer. Never
  start the in-session `/claude-security` scan instead.
- **A vulnerability in a released version stays private until its advisory is
  published:** when a review, the scan or the fuzz run finds one, follow the
  guide's "Security vulnerabilities" section before you push or post anything
  about it, the fix included.
- **`/code-review ultra`** is billed and only the maintainer can start it: ask
  them to, on each review PR.
- **CodeRabbit never blocks the release:** request `@coderabbitai full review`
  once on each review PR, and go on when it is rate-limited. Do not request it
  when the release fixes a vulnerability whose advisory is not published yet.
- **A fix that merges moves the commits to tag:** CI, with its upgrade test,
  the sibling verification and the long fuzz run, if chosen, must pass again
  on the new commits. After a skipped fuzz run, recommend again when the fix
  changes anything in the guide's two fuzz diffs. Each of `cicd-ubuntu`,
  `cicd-mac` and `cicd-wheel-test` needs a passing run on `main` that started after the last fix (in either repo)
  reached `main`; a fix starts only the workflows whose paths it changes, and
  an icpp-candid-only fix starts none. Start each one that has no such run
  (the guide has the command).
- **Tag icpp-candid first,** and only once every gate of the guide's tag
  prerequisite has passed on the commits to tag (the deep reviews,
  `siblings-verify`, the upgrade test, CI, `make check-sibling-pins` but for
  the sibling pins, and the long fuzz run unless the maintainer chose to skip
  it).
  Publishing is CI-only (trusted publishing); a red release leg means nothing
  was published.
- **Check the release-notes draft against the source before its first review
  round:** compare each statement about behavior with the header comment and
  the code it describes, and use the comment's own terms for when something
  happens. Prose that restates a comment loosely costs a `/code-review` round
  per imprecision. When the comment itself is imprecise,
  note it for a fix in the source.
- **The mainnet redeploys of greet and api-reference use the wasms that CI
  built** on the tagged commit: download each by run ID and pass it as
  `WASM=`, with the guide's commands (Follow up steps).
- **After the release:**
  - bump the icpp-demos pin, and release the docs (icpp-docs' version label,
    index and release notes, then deploy);
  - hand llama_cpp_canister and email-canister their bumps through their
    `_handoff/` folders: their own release processes test the published
    release. `make check-sibling-pins` is green once those pins have merged
    to the siblings' `main`; it does not read email-canister's pin;
  - close the review PRs and delete their `release-base/` branches, never with
    `gh pr close --delete-branch` (the head is `main`);
  - do the rest of the guide's follow-ups.
