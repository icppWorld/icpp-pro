# icpp-pro feature development guide

The ceremonies for developing icpp-pro features across the whole repo family.
Any new contributor — human or AI agent — follows this guide for planning,
implementation, testing, and release. Setup lives in
[README-contributors-guide.md](README-contributors-guide.md); the release
mechanics live in [README-release-guide.md](README-release-guide.md).

Claude Code sessions: the skills `icpp-pro-new-feature`,
`icpp-pro-verify-siblings`, and `icpp-pro-release` (in `.claude/skills/`) wrap
the ceremonies below.

## The repo family

All repos are cloned as siblings, per the contributors guide:

| Repo                   | What it is                                | Couples to icpp-pro via                                                     |
|------------------------|-------------------------------------------|-----------------------------------------------------------------------------|
| `icpp-pro`             | The CDK (this repo)                       | —                                                                           |
| `icpp-pro/icpp-candid` | C++ Candid library, nested clone          | Same version number, always; `pyproject.toml` pin `icpp-candid==X.Y.Z`      |
| `icpp-demos`           | Example canisters                         | PyPI `icpp-pro>=X.Y.Z` in `requirements.txt`; test identity `icpp-demos-testing` |
| `icpp-docs`            | MkDocs site → https://icpp-pro.onicai.com | `{%include%}`s icpp-pro & icpp-demos **source files by relative path**, anchored on `// docs start:` / `// docs end:` markers |
| `llama_cpp_canister`   | llama.cpp as a C++ canister               | PyPI `icpp-pro==X.Y.Z` in `requirements.txt` AND `docker/docker-compose.yml`; wasm-hash sensitive; test identity `llama-cpp-testing` |

`make check-sibling-pins` verifies the version and linter pins across all of
them but icpp-docs, which has none, and icpp-pro's `icpp-binaryen` pin, for
which it needs a clone of icpp-binaryen next to the others. Run it whenever in
doubt. It fetches the sibling clones and reads their `origin/main`, whatever
branch they are on, so a sibling's pin bump counts once it has merged; icpp-pro
and icpp-candid are read from your working tree.

## The backward-compatibility rule

**Additive only.** A canister built with the previous icpp-pro release must be
upgradable as-is by a build from the next release: no candid interface breaks,
no data-structure migration block, no source changes. Concretely:

- The C++ API only grows: existing public signatures are never changed or
  removed; extend with new methods/overloads.
- The candid wire encoding of existing types never changes.
- Deployed-canister state survives an upgrade: no re-ordering or re-sizing of
  persisted structures, no changes to the stable-memory / wasi-polyfill layout.

Breaking is the rare exception: it requires explicit maintainer sign-off in
the plan, a documented migration path, and a `migrating-to-X.Y.Z.md` page in
icpp-docs. The gate that enforces the rule is the upgrade test, which CI runs
on every icpp-pro push that changes code (Ceremony 3).

## Branching & PRs

Feature work never happens on `main`. One feature = one branch name, and that
**exact same branch name is used in every repo the feature touches** — that is
what makes cross-repo work trackable and the PRs easy to relate.

- Name: `feature/<short-kebab-slug>`, e.g. `feature/cycles128`. Pick it once,
  in the plan (Ceremony 1).
- Create it in icpp-pro when implementation starts:
  `git checkout -b feature/<slug>`. Create the same branch in a sibling repo
  lazily — at the moment that repo actually needs a change — never
  preemptively in repos the feature does not touch.
- One PR per repo, all from the same branch name. Cross-reference the icpp-pro
  PR from each sibling PR.
- **Every push to a PR is reviewed** with the reviews of the README's
  [Contributing](README.md#contributing) section, which is the one place they
  are defined. Handle CodeRabbit's GitHub findings with `/coderabbit:autofix`;
  never silence a finding by disabling CodeRabbit or editing its
  configuration. Fix the legitimate findings of any review on the same branch
  and re-run the tests each fix touches; give the reasoning for anything
  assessed as a false positive; put a real finding that is out of scope on the
  roadmap in `todo/` or in a GitHub issue. The PR lists each review's findings
  and what was done. A PR is ready for the maintainer only when no finding is
  left unaddressed. The exception to all of this is a vulnerability in a
  released version, which stays private: see
  [Security vulnerabilities](README-release-guide.md#security-vulnerabilities).
- **Every PR requires a manual approval by the maintainer before merging** —
  no self-merges, no auto-merge, in every repo. An AI agent never merges a PR
  on its own; it asks and waits for the approval.
- Merge order, back to back: **icpp-candid first** (icpp-pro's CI on `main`
  builds against icpp-candid `main`), then icpp-pro (the siblings build against
  it), then icpp-demos, then icpp-docs (its includes read the other two), then
  llama_cpp_canister and email-canister. The `siblings-verify` run of
  icpp-pro's merge still tests the siblings' old `main`: after the last sibling
  merges, run it again and watch it:
  `(set -o pipefail; id=$(gh workflow run siblings-verify.yml -R icppWorld/icpp-pro --ref main | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)`.
- Exception: the release ceremony pushes the version-bump commit directly to
  `main`, as prescribed by README-release-guide.md.

## Ceremony 1 — Plan

1. Start from the roadmap: `todo/ic0-api-inventory.html` tracks the IC0-parity
   project (coverage, sequencing, what is done). Check it before and after.
2. Explore first: how does Motoko do it (`../dfinity/motoko`), what does the
   replica accept (`../dfinity/ic/rs/embedders/src/wasm_utils/validation.rs`),
   what exists in icpp-pro already.
3. Write the plan with three mandatory sections:
   - **Definition of Done** (see Ceremony 2 — all five layers).
   - **Compatibility assessment**: classify the change additive vs breaking
     for (a) the C++ API, (b) the candid wire encoding, (c) deployed-canister
     state. The default answer to "can existing canisters upgrade as-is?"
     must be **yes**; anything else needs explicit sign-off.
   - **Branch name**: the `feature/<slug>` used in every repo the feature
     touches (see Branching & PRs), plus the list of repos expected to change.

## Ceremony 2 — Implement

Start on the branch: `git checkout -b feature/<slug>` in icpp-pro; the same
name in each sibling repo at the moment it needs a change.

Definition of Done for a new IC capability — five layers, always together:

1. **ic0 binding** — `src/icpp/ic/ic0/ic0.h`: `ic0_<import_name>`, `uint32_t`
   for pointers (wasm32), `WASM_SYMBOL_IMPORTED("ic0", "<import_name>")`.
2. **Mock** — `src/icpp/ic/ic0mock/ic0.h` (same name, `uintptr_t` for
   pointers — 64-bit native) + a real implementation in `ic0mock/ic0.cpp`
   backed by `MockIC`, not a print-and-return-0 stub.
3. **IC_API wrapper** — `src/icpp/ic/icapi/ic_api.{h,cpp}`, wrapped in
   `// docs start: <name>` / `// docs end: <name>` markers (icpp-docs includes
   these line ranges — moving or renaming a marker breaks the docs build).
4. **Test canister** — coverage in `test/canisters/` (extend an existing
   canister when it fits; a new `canister_<name>` when the capability needs
   its own lifecycle).
5. **Docs & demos** — Ceremony 5.

Compatibility while coding: add, never change or remove, public signatures;
follow the existing header conventions; C++17-compatible.

## Ceremony 3 — Test (icpp-pro)

Before each push, run the static checks and the tests of the canisters you
touched:

```bash
conda activate icpp-pro
make all-static                  # clang-format + black + pylint + mypy
make install-didc                # once: the native tests in Candid text run didc
# targeted, for the canisters you touched:
# every native config of the canister, built and run:
python -m scripts.all_canister_native --max-gb 0.5 --canister <canister>
# builds the wasm, deploys it to a local network and runs its pytest:
make all-canister-deploy-local-pytest CANISTERS=<canister>
```

The full suite (`make all-tests`) builds and deploys every test canister, which
takes about half an hour; CI runs it for you. CI runs on every push to a PR that changes code (`src/`, `test/`, the Makefile, ...):
`all-tests` on Python 3.14 for each OS (on Intel macOS with only greet
deployed), `smoke-tests` on 3.11-3.13. CI (mac + ubuntu matrix) must be green.

**Upgrade test** — CI runs it on every icpp-pro push that changes code: the
`upgrade` job of `cicd-ubuntu`, one leg per canister below, in parallel. A
break shows up in the PR that causes it, and the release needs no local run.
An icpp-candid change is tested once icpp-pro's CI runs on its branch of the
same name (README.md, Contributing). To debug a red leg locally, run its
failing Makefile targets one at a time (named below; a leg can run two).

It upgrades two canisters, `canister_upgrade` twice:

- `test/canisters/canister_upgrade` (`make upgrade-test-canister-upgrade`):
  its `canister_pre_upgrade` & `canister_post_upgrade` construct an IC_API and
  count their runs, so the **released** wasm's pre_upgrade runs on a real
  replica. The tests assert the counts: an upgrade that was skipped fails
  instead of passing. `make upgrade-test-canister-upgrade-from-rc2` does the
  same from 7.0.0rc2, the last release on stable-fs 0.5.1, whose files have
  4 KiB V1 chunks.
- `../icpp-demos/canisters/files` (`make upgrade-test-demos-files`): built
  with the **released** icpp-pro from PyPI, runs its full pytest (which writes
  state), rebuilds the same source with the **dev** tree, upgrades the
  canister in place, and runs the `run_after_upgrade`-marked tests.

`make all-tests` (and so CI) also upgrades `canister_upgrade` in place with the
**dev** build: `all-canister-deploy-local-pytest` upgrades every canister that
has a `test/test_after_upgrade.py` and runs those tests. Options:
`python -m scripts.upgrade_test --canister-dir <dir> --released-version X.Y.Z
--pytest-before "<cmd>" --pytest-after "<cmd>"`.

For changes to IC_API / core headers, the same gate can run against the
heaviest downstream consumer. It builds and deploys llama_cpp_canister twice,
so never run it next to another heavy run:

```bash
make upgrade-test-llama
```

This builds & deploys `../llama_cpp_canister` with the released icpp-pro,
runs its model-free API suite (`test/test_canister_functions.py`: health,
memory status, access control), upgrades in place with the dev tree, and
re-runs the suite. Model-level verification stays with llama's own docker/CI
path.

## Ceremony 4 — Verify siblings (in CI)

The sibling repos are verified in CI by `.github/workflows/siblings-verify.yml`:
the legs together start dozens of clang processes and a local network per demo
canister, too heavy for one machine. Each leg runs on its own runner, in
parallel, so the check takes as long as its slowest leg (up to an hour,
llama_cpp_canister):

| Leg                | Runs                                                                                           |
|--------------------|------------------------------------------------------------------------------------------------|
| docs               | icpp-docs' strict `make mkdocs-build`: a moved `// docs start:` marker fails it                |
| demos              | icpp-demos' own `verify-dev.yml`: every demo canister, native and deployed (`JOBS=3`), ~30 min |
| llama_cpp_canister | its own `cicd-mac.yml`: the native tests with real models, on Intel macOS, up to an hour       |
| email-canister     | its own `cicd.yml`: the builds, and the native, replica and webmail tests, ~15 min             |

- **When it runs:** on a push that changes `src/`, `Makefile`, `scripts/`,
  `pyproject.toml`, `version_clang.txt`, `.github/trigger.txt`,
  `.github/actions/` or the workflow. The docs leg takes seconds and runs on
  every such push. The other legs are long, so on a branch each runs only when
  its sibling or icpp-candid has a branch of the same name, a change that spans
  repos; every such push to `main` (a merge, a version bump) and every dispatch
  runs them all. A newer push cancels the older push run
  on the same branch, `main` included; a dispatch has its own group, so a push
  never cancels it. icpp-candid has no CI of its own: for an icpp-candid
  change, start icpp-pro's CI and `siblings-verify` on icpp-pro's branch of
  the same name (README.md, Contributing). By hand, and watched, with
  `<ref>` the branch for a full check before the merge, or `main` after a
  sibling merges:
  `(set -o pipefail; id=$(gh workflow run siblings-verify.yml -R icppWorld/icpp-pro --ref <ref> | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)`.
- **Which sibling commits:** each sibling's branch of the same name when one
  exists, else `main` (see Branching & PRs). The run resolves them to commits
  when it starts, and every leg tests those commits. So push the sibling's
  branch before icpp-pro's; after a sibling fix, start a new run, or re-run all
  jobs: re-running only the failed jobs tests the old commits again. A dispatch
  can override each ref (`-f icpp-demos-ref=<ref>`, `-f icpp-docs-ref=<ref>`,
  `-f icpp-candid-ref=<ref>`, `-f llama-ref=<ref>`,
  `-f email-canister-ref=<ref>`).
- **A change in a sibling only:** icpp-pro has no branch of that name, so run
  it on `main` with an override for each sibling that has the branch, e.g.
  `--ref main -f icpp-demos-ref=<branch> -f icpp-docs-ref=<branch>`. Such a
  run has its own concurrency group: it neither waits behind nor cancels the
  runs of `main`. A leg always runs the sibling's own workflow from its
  `main`, so a change to that workflow itself runs only after it merges.
- **What it does not cover:** llama's docker wasm build. It installs icpp-pro
  from PyPI at the version its `docker-compose.yml` pins, so it can only test a
  published release: it is part of llama_cpp_canister's own release process,
  after its pin bump.
- **Locally,** run at most one sibling at a time, at low parallelism, and only
  when a CI log does not explain a failure: e.g.
  `make siblings-verify-docs` (seconds), or one demo canister by hand. Never
  `make siblings-verify-api` or `siblings-verify-full` as a whole.

Each sibling manages its own test identity (`icpp-demos-testing`,
`llama-cpp-testing`); nothing ever touches the machine-wide active identity.

### The environment the sibling targets run in

**This is load-bearing, not housekeeping.** The `siblings-verify-*` targets (CI
runs `siblings-verify-demos`) shell out to the sibling repos, and each one runs
whatever `icpp` is on the `PATH`. A leg only tells you something about the code
you are developing if the environment is running an **editable install of this
working tree**.

It is easy for it not to be. Every sibling's `requirements.txt` pins icpp-pro
from PyPI:

| Sibling            | Pin                  | Effect on an editable dev install                 |
|--------------------|----------------------|---------------------------------------------------|
| icpp-demos         | `icpp-pro>=X.Y.Z`    | harmless while the dev version satisfies it       |
| llama_cpp_canister | `icpp-pro==X.Y.Z`    | **replaces it** unless the versions match exactly |

So the order of installation decides what gets tested. The
`install-python-w-*` targets install the sibling's `requirements.txt` **first**
and let the editable install overwrite it afterwards; they then run
`make verify-dev-install`, which asserts `icpp` and `icpp_candid` import from
this tree. Every `siblings-verify-*` target depends on that check, so a clobbered
environment fails loudly instead of quietly verifying the released icpp-pro.

Pick the env, per README-contributors-guide.md:

| Use                                                           | conda env                       | Prepare with                               |
|---------------------------------------------------------------|---------------------------------|--------------------------------------------|
| Ceremony 3 (icpp-pro's own tests), `upgrade-test-canister-*`  | `icpp-pro`                      | `make install-python`                      |
| `siblings-verify-docs` / `-demos`, `upgrade-test-demos-files` | `icpp-pro-w-demos`              | `make install-python-w-demos`              |
| llama legs, `make upgrade-test-llama`                         | `icpp_pro_w_llama_cpp_canister` | `make install-python-w-llama_cpp_canister` |

If you ever hand-install a sibling's requirements, re-run
`make verify-dev-install` before trusting the result.

## Ceremony 5 — Document

For every user-facing capability:

1. `icpp-docs/docs/api-reference.md`: add a `####` section with a
   `{%include "../../icpp-pro/src/icpp/ic/icapi/ic_api.h" start=... end=...%}`
   snippet keyed on the `// docs start:` markers from Ceremony 2.
2. `icpp-demos/canisters/api_reference/src/`: add a demo function when it
   teaches something (the docs include these too).
3. `icpp-docs/docs/release-notes.md`: one line per capability.
4. Verify: `make -C ../icpp-docs mkdocs-build` (or `mkdocs-serve`, port 8100).

## Ceremony 6 — Track & commit

1. The roadmap lives in TWO synchronized places: the file
   `todo/ic0-api-inventory.html` and its published Claude artifact (same URL
   every time, recorded in `todo/artifacts.md`). Every roadmap edit updates
   the file AND republishes the artifact in the same sitting — never one
   without the other. `todo/` is **git-ignored**: the file is a local working
   copy and the artifact is the shareable one, so a roadmap change nobody
   republished is a change nobody else can see.
2. Roadmap statuses reflect **merge state, not commit state**:
   - Work on a feature branch / open PR marks an item **in progress** or
     **in review** (with the PR links) — never "done".
   - **done** is set only after every PR of the feature has merged, by
     editing the local file and republishing the artifact (there is no
     roadmap commit — `todo/` is not tracked).
   - When an item is split, the parts keep the parent's identity (e.g.
     `02a-new-apis` / `02b-existing-apis`) instead of being renumbered, so
     history and references stay stable.
3. New shareable pages go in `todo/` and get a row in `todo/artifacts.md`.
4. Commits: single-line message, no description body, no `Co-Authored-By`
   trailers, never `--no-verify`. One commit per repo, on the shared
   `feature/<slug>` branch (see Branching & PRs). Push only when the
   maintainer says so.
5. PRs: one per changed repo from the same branch name, cross-referencing the
   icpp-pro PR; merge them in the order of Branching & PRs (icpp-candid
   first).
6. Reviews: as in Branching & PRs, which points to the README's
   Contributing section.
7. Every PR needs a manual maintainer approval before it merges (see
   Branching & PRs).

## Ceremony 7 — Release

Follow [README-release-guide.md](README-release-guide.md) end to end: it holds
the release gates and the follow-ups, including the sibling pin bumps.
