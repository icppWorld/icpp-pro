---
name: icpp-pro-release
description: Release ceremony for icpp-pro + icpp-candid — version bump, the deep reviews, fuzz and sibling verification in CI, the upgrade gate, the tag-triggered trusted-publishing release, and the follow-ups
disable-model-invocation: false
user-invocable: true
---

# Release icpp-pro

`README-release-guide.md` (repo root) is the source of truth: follow it section
by section, in order. This skill only lists what is easy to get wrong.

- **Before anything else,** read `todo/after-*.md` and do or raise every item
  that changes the release process (the guide's first section).
- **Nothing heavy on the laptop.** The only local release gate is
  `make upgrade-test`. The sibling verification (`siblings-verify`) and the
  hour-long fuzz run are CI workflows; the manual wheel matrix is gone. Never
  run `make siblings-verify-api`, `siblings-verify-full` or `all-tests`
  locally.
- **Start the long work right after the version bump, in parallel:** the
  review-only PRs and their deep reviews, `fuzz.yml` with `seconds=3600`, and
  `siblings-verify.yml` on `main`. Watch them; send the maintainer a one-line
  status at each milestone and during long waits.
- **Claude Security "Scan changes" at high effort runs without asking:** the
  maintainer accepted its cost for every release. Do not let its confirmation
  question time out unattended.
- **`/code-review ultra`** is billed and only the maintainer can start it: ask
  them to, on each review PR.
- **CodeRabbit never blocks the release:** request `@coderabbitai full review`
  once on each review PR, and go on when it is rate-limited.
- **A fix that merges moves the commits to tag:** run the upgrade test, the
  fuzz run and the sibling verification again on the new commits.
- **Tag icpp-candid first,** and tag only commits on which the fuzz run passed.
  Publishing is CI-only (trusted publishing); a red release leg means nothing
  was published.
- **After the release:**
  - bump the pins in icpp-demos and icpp-docs, then `make check-sibling-pins`;
  - hand llama_cpp_canister and email-canister their bumps through their
    `_handoff/` folders: their own release processes test the published
    release;
  - close the review PRs and delete their `release-base/` branches, never with
    `gh pr close --delete-branch` (the head is `main`);
  - do the rest of the guide's follow-ups.
