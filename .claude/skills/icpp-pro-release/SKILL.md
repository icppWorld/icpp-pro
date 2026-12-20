---
name: icpp-pro-release
description: Release ceremony for icpp-pro + icpp-candid — version bump, the deep reviews, fuzz and sibling verification in CI, the upgrade gate, the tag-triggered trusted-publishing release, and the follow-ups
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
- **No test runs on the laptop.** Every release gate is a CI run: the
  upgrade test (`cicd-ubuntu`'s `upgrade` legs), the sibling verification
  (`siblings-verify`) and the 3.5-hour fuzz run. Never run an
  `upgrade-test-*` target, `siblings-verify-api`, `siblings-verify-full` or
  `all-tests` locally during a release; debug a red leg from its CI log.
- **Start the long work right after the version bump, in parallel:** the
  review-only PRs and their deep reviews, and `fuzz.yml` with
  `seconds=3600`. The version-bump push starts `siblings-verify`, demos leg
  included, and `cicd-ubuntu` with its upgrade test by itself; a run counts
  only if it started after the icpp-candid commit to tag reached `main`.
  Wait on each run with one `gh-wait run <run id>` in the background, as the
  maintainer's own instructions ("Keeping me informed") describe: it wakes
  the session when that run ends, with a time limit that fits the run (the
  fuzz run takes about 3.5 hours). Wherever the guide watches a run, take
  the run's ID (from the URL `gh workflow run` prints, or from the guide's
  `gh run list` lookup), run only that part of its command, and wait on the
  ID with `gh-wait` in place of the guide's `gh run watch`. Never watch in
  the foreground or write a watcher of your own. Send the maintainer a
  one-line status at each milestone and during long waits.
- **The Claude Security change scan runs in the maintainer's Docker runner,**
  as the maintainer's own instructions ("Release PRs: a deep review on top")
  describe; only the maintainer's machine has it, and it always scans at high
  effort. Run it in each repo, with the previous release tag written out
  (e.g. `v7.3.0`, not `$PREV`), `main` as the release branch and the repo's
  main checkout as the repo root, and again after a fix merges. First check
  that checkout is on a clean `main`, then `git pull --ff-only` there, then
  check that `main` equals `origin/main`; if any step fails, stop and ask the
  maintainer. If the runner cannot run, stop and tell the maintainer. Never
  start the in-session `/claude-security` scan instead.
- **`/code-review ultra`** is billed and only the maintainer can start it: ask
  them to, on each review PR.
- **CodeRabbit never blocks the release:** request `@coderabbitai full review`
  once on each review PR, and go on when it is rate-limited.
- **A fix that merges moves the commits to tag:** CI, with its upgrade test,
  the fuzz run and the sibling verification must pass again on the new
  commits. Each of `cicd-ubuntu`, `cicd-mac` and `cicd-wheel-test` needs a
  passing run on `main` that started after the last fix (in either repo)
  reached `main`; a fix starts only the workflows whose paths it changes, and
  an icpp-candid-only fix starts none. Start each one that has no such run
  (the guide has the command).
- **Tag icpp-candid first,** and only once every gate of the guide's tag
  prerequisite has passed on the commits to tag (fuzz, `siblings-verify`, the
  upgrade test, CI, `make check-sibling-pins` but for the sibling pins).
  Publishing is CI-only (trusted publishing); a red release leg means nothing
  was published.
- **The mainnet redeploys of greet and api-reference build wasm on the
  laptop,** which is old and easily overloaded. Until CI builds those wasms,
  ask the maintainer for a yes before each of these builds; nothing else in
  the release compiles or tests on the laptop.
- **After the release:**
  - bump the icpp-demos pin, and release the docs (icpp-docs' version label,
    index and release notes, then deploy);
  - hand llama_cpp_canister and email-canister their bumps through their
    `_handoff/` folders: their own release processes test the published
    release. `make check-sibling-pins` is green once those pins have merged
    and the sibling clones are pulled; it does not read email-canister's pin;
  - close the review PRs and delete their `release-base/` branches, never with
    `gh pr close --delete-branch` (the head is `main`);
  - do the rest of the guide's follow-ups.
