---
name: icpp-pro-new-feature
description: The per-feature ceremony loop for icpp-pro — plan with a compatibility assessment, implement all five layers (ic0 binding, mock, IC_API, test canister, docs), test (the released-to-dev upgrade gate runs in CI), and track progress on the roadmap
disable-model-invocation: false
user-invocable: true
---

# New feature development for icpp-pro

Read `README-feature-guide.md` (repo root) and follow Ceremonies 1-3, 5, 6 in
order. This skill is the checklist; the guide is the source of truth.

## 1. Plan (guide Ceremony 1)

- Check the roadmap first: `todo/ic0-api-inventory.html` (+ its artifact,
  URL in `todo/artifacts.md`).
- Reference implementations: `../dfinity/motoko` (what Motoko does),
  `../dfinity/ic/rs/embedders/src/wasm_utils/validation.rs` (what the replica
  accepts).
- The plan contains a **compatibility assessment**: additive vs breaking
  for the C++ API, the candid wire encoding, and deployed-canister state.
  Default must be additive — a canister built with the previous release
  upgrades as-is. Breaking needs explicit user sign-off + migration plan.
- The plan names the **branch**: `feature/<short-kebab-slug>`, used with
  the same name in every repo the feature touches, plus the expected
  repo list.

## 2. Implement (guide Ceremony 2) — five layers, always together

First: `git checkout -b feature/<slug>` in icpp-pro — never work on `main`.
Create the same branch in a sibling repo only at the moment it needs a change.

1. ic0 binding: `src/icpp/ic/ic0/ic0.h` (`ic0_<name>`, `uint32_t` pointers).
2. Mock: `src/icpp/ic/ic0mock/ic0.h` (`uintptr_t` pointers) + real MockIC
   implementation in `ic0mock/ic0.cpp` — not a return-0 stub.
3. IC_API wrapper in `src/icpp/ic/icapi/` with `// docs start:`/`// docs end:`
   markers (icpp-docs includes these ranges — never move/rename carelessly).
4. Test-canister coverage in `test/canisters/`.
5. Docs & demos (guide Ceremony 5).

## 3. Test (guide Ceremony 3)

Test through CI: push the branch and wait on its runs. The maintainer's
laptop is old and easily overloaded, so no compile (native or wasm, even of
one canister) and no test run happens there. Locally run only edits,
`git`/`gh` and checks that take seconds, such as `make all-static` (format,
lint, types). CI builds and tests the canisters you touched, among others:

```bash
(cd test/canisters/<touched> && icpp build-native && icpp run-native)
(cd test/canisters/<touched> && icpp build-wasm)
```

Run one of these locally only to debug, and only when the maintainer says
yes to that run.

Do not run `make all-tests` or the upgrade tests locally: CI runs both on
every icpp-pro push to the PR that changes code (`cicd-ubuntu`'s `upgrade`
job is the upgrade test), and they must be green before merge. Debug a red
upgrade leg from its CI log; only with the maintainer's yes, run its failing
Makefile targets locally one at a time (the guide names them).

The sibling repos are verified in CI by `siblings-verify`, on a push that
changes its paths (source, scripts, build files): icpp-docs on every such
push, icpp-demos on `main`, or on a branch when icpp-demos or icpp-candid has
a branch of the same name; see the `icpp-pro-verify-siblings` skill. Never
run them as a whole locally.
icpp-candid has no CI of its own: for a change there, start icpp-pro's CI and
`siblings-verify` on icpp-pro's branch of the same name (README.md,
Contributing); no red CI on an icpp-candid PR means nothing ran.

## 4. Track & commit (guide Ceremony 6)

- The roadmap = `todo/ic0-api-inventory.html` AND its published Claude
  artifact (same URL, see `todo/artifacts.md`). Every edit updates BOTH in
  the same sitting — never the file without republishing the artifact.
  `todo/` is git-ignored, so the artifact is the only shareable copy.
- Statuses reflect merge state: an open PR marks an item "in review" (link
  the PRs), not "done". "done" happens only after all PRs merged — edit
  the local file and republish (no commit; `todo/` is not tracked). Split
  items keep the parent id (02a/02b), no renumbering.
- Commit per repo on the shared `feature/<slug>` branch: single-line message,
  no trailers, no `--no-verify`. Push only when the user asks.
- PRs: one per changed repo from the same branch name, cross-referencing the
  icpp-pro PR. Merge them in the order of the guide's Branching & PRs
  (icpp-candid first), then start a new `siblings-verify` run on `main` (the
  guide has the command) and wait on its run ID with one `gh-wait` in the
  background, as the icpp-pro-verify-siblings skill describes.
- Reviews: as defined in the README's Contributing section (the only place
  they are defined). CodeRabbit's GitHub findings go through
  `/coderabbit:autofix`; it never blocks a merge.
- Every PR needs a manual approval from the maintainer before merging.
  Never merge a PR yourself — ask the user for the approval and wait for it.
