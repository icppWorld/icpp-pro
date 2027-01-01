# icpp-pro & icpp-candid release

This guide explains how to release icpp-pro & icpp-candid.

We release icpp-pro via PyPI. Please read the [Packaging Python Projects](https://packaging.python.org/en/latest/tutorials/packaging-projects) guide before continuing.

## Setup

Follow ALL the steps of the [Contributors Guide](README-contributors-guide.md), so you have a fully functioning environment where `make smoke-tests` passes (the full suite runs in CI).

## Before you start: open items that change this process

Read the maintainer's `todo/TODOS.md` in the main checkout (git-ignored
working notes, so a worktree has none; without it, ask the maintainer for the
open items). Do, or raise with the maintainer, every item that changes how a
release is made, before following the steps below: on 2026-11-18 the
maintainer asked for the sibling checks to move to CI, the item stayed in a
todo file, and at the next release (2026-11-28) this guide still ran them
locally.

Every test gate is a CI run, except `make check-sibling-pins`, which you run
yourself.

The `gh` commands below watch the run that `gh workflow run` creates, from the
URL it prints, which needs `gh` >= 2.87.0 (README-contributors-guide.md,
"Install GitHub CLI"). They wait 10 seconds before watching: a run watched the
moment it is created has no jobs yet, and `gh run watch` returns at once.
They poll once a minute (`--interval 60`): by default `gh run watch` polls
every 3 seconds, and two watches over the fuzz run used up the account's GitHub
API limit (5,000 requests an hour, 2026-12-01).
The `gh workflow run` commands run in a subshell with `pipefail` and stop
with an error when `gh workflow run` prints no run URL. Every watch fails when
the watched run fails (`--exit-status`).

## Checkout `main` Branch
In the `icpp-pro` & `icpp-candid` repositories, checkout the `main` branch.

## Recommend to run or skip the long fuzz run

At the start of each release, look at what changed since the last release that
had the long fuzz run (the release notes say which ones skipped it) and
recommend to the maintainer whether to run or skip the long fuzz run (an
hour per target, about 3.5 hours in total), with the reasons. The maintainer
decides.

The fuzz targets compile icpp-candid and the harness in icpp-pro's `test/fuzz/`,
and none of icpp-pro's `src/`. So look at:

```bash
# from: icpp-pro, with both repos on an up-to-date main; <fuzzed tag> is the
# tag of the last release that had the long fuzz run
git -C icpp-candid diff --stat <fuzzed tag> HEAD
git diff --stat <fuzzed tag> HEAD -- test/fuzz scripts/fuzz.py scripts/candid_compliance version_clang.txt test/canisters/canister_candid_compliance/suite
```

- **Recommend to run** when the code under icpp-candid's `src/icpp_candid/`
  (`candid/`, `hooks/`, `vendors/`) changed, or the fuzz harness did.
- **Recommend to skip** when neither did, e.g. when only versions, docs or
  icpp-pro's own code changed (7.4.1 skipped it: icpp-candid changed only its
  version, and the harness did not change). CI still fuzzes the version-bump
  commit for a minute per target.

A skipped run is stated in the release notes. When a fix that merges later in
the release changes anything in these two diffs, recommend again.

## Turn off Debug

In `icpp-candid/src/icpp_candid/candid/candid_debug_config.h` set flag to `false`.

## Select the version number

We follow the version naming convention for python packages ([pep-0440](https://peps.python.org/pep-0440/)).

**icpp-pro and icpp-candid always share the same version number.** Even if only one package has changes, both get bumped to the new version. This avoids complicated dependency mapping.

### Version Number

- Update the version number in both repos: `icpp-pro/src/icpp/version.py` and
  `icpp-candid/src/icpp_candid/version.py`
- In icpp-pro repo, update the icpp-candid dependency in `pyproject.toml`:
  ```toml
  dependencies = [
    "icpp-candid==x.y.z",    # Update to match the new version
  ```
- Push `icpp-candid` first, because the cicd of `icpp-pro` depends on that
- Push `icpp-pro`

Push the version.py directly to `main` branch in GitHub, with commit message `x.y.z` (or `x.y.zrci`, eg. `1.0.0rc1` for release candidates)

- Make sure the CI/CD passes

Right after the version bump, start everything that takes long, in parallel:
the deep reviews, the sibling verification and, when the maintainer chose it,
the long fuzz run (sections below). They must all pass on the exact commits
that get tagged, so if a fix merges, run the sibling verification and a chosen
fuzz run again on the new commits, and wait for their CI (`cicd-ubuntu` with its upgrade test, `cicd-mac`,
`cicd-wheel-test`) to pass. Each of the three needs a passing run on `main`
that started after the last fix (in either repo) reached `main`. A fix starts
only the workflows whose paths it changes, and an icpp-candid-only fix starts
none (icpp-candid has no CI of its own; icpp-pro's CI tests it). Start each
workflow that has no such run, with `<workflows>` the list of them (e.g.
`cicd-ubuntu cicd-mac cicd-wheel-test`):

```bash
(set -o pipefail; ids=""; for w in <workflows>; do id=$(gh workflow run $w.yml -R icppWorld/icpp-pro --ref main | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo "no run ID from gh workflow run $w" >&2; exit 1; }; echo "$w: run $id"; ids="$ids $id"; done; sleep 10; rc=0; for id in $(echo $ids); do gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id || rc=1; done; exit $rc)
```

## Deep reviews of the release

Every PR of the release already had the reviews of the README's
[Contributing](README.md#contributing) section. Before a release, everything
since the previous release tag (the most recent one, rc or final) gets two
deeper reviews on top. There is no release PR (the version bump goes straight
to `main`), so each repo gets a review-only PR of its changes since that tag.
Open it right after the version bump is pushed, in icpp-candid and in
icpp-pro:

```bash
# from: icpp-candid, then from: icpp-pro, each on an up-to-date main
PREV=$(git describe --tags --abbrev=0)   # the previous release tag; check it
git push origin "$PREV^{commit}:refs/heads/release-base/$PREV"   # ^{commit}: works for annotated tags too
gh pr create --draft --base "release-base/$PREV" --head main --title "Release review: changes since $PREV" --body "Review-only PR for the deep reviews of the release. Never merge it: it is closed after the release."
gh pr comment <PR number> --body "@coderabbitai full review"
```

The PR is a draft into a branch other than `main`, so CodeRabbit skips it
unless asked: the last command asks it, once. Like every CodeRabbit review it
does not block: when it is rate-limited, the release goes on without it. Leave
that command out when the release fixes a vulnerability whose advisory is not
published yet.
Then, on each review PR:

- Ask the maintainer to run `/code-review ultra <PR number>`: it is billed, and
  only the maintainer can start it.
- Run the Claude Security change scan at high effort on the changes since the
  previous release tag, in each repo, through the maintainer's own scan runner,
  as the maintainer's instructions describe. The release branch is `main` (the
  version bump goes straight to `main`), and the scan reads the local branch.
  Give the repo's main checkout as the repo root, and update its `main` first:
  check that the checkout is on a clean `main` (Checkout `main` Branch), then
  run `git pull --ff-only` there, then check that `main` equals `origin/main`
  (`git rev-parse main origin/main`). If any step fails, stop and ask the
  maintainer. Write the previous tag out (e.g. `v7.3.0`): the scan runs in
  another shell, where `$PREV` is empty. Scan again after a fix merges. If the
  runner cannot run, stop and tell the maintainer.
- Handle CodeRabbit's findings on the PR as well.

Fix their findings like any other review's: on a feature branch, through a PR
that merges before the release; then re-run the gates on the new commits, as
said above. A vulnerability in a released version goes through
[Security vulnerabilities](#security-vulnerabilities) instead.

After the release, close each review PR and delete its base branch. Do not use
`gh pr close --delete-branch` here: the PR's head branch is `main`.

```bash
gh pr close <PR number>
git push origin --delete release-base/<previous tag>
```

## What CI already tests

There is no manual wheel-install matrix. On the version-bump commit, CI runs:

- `cicd-wheel-test`: both wheels built and installed in a clean venv with only
  the runtime dependencies, on Python 3.11, then `icpp --version` and every
  command module imported. It does not run `icpp init` or a build from the
  installed wheel, so a wheel that leaves out package data (the greet
  template, the C++ headers) still passes it.
- `cicd-ubuntu` and `cicd-mac`: the smoke tests (static checks, Python tests,
  greet) on Python 3.11-3.13, and `make all-tests` on 3.14, on Linux, arm64
  macOS and Intel macOS (where all-tests deploys only greet).

Publishing builds the wheels again in `release.yml`; a wheel you build yourself
is never published.

## Upgrade test (backward-compatibility gate)

A canister built & deployed with the **previous** icpp-pro release from PyPI
must upgrade in place to the release candidate, with all state surviving — no
data-structure migration, no source changes (see README-feature-guide.md).

CI runs it on every icpp-pro push that changes code: the `upgrade` legs of
`cicd-ubuntu`. For the release, they must pass in a `cicd-ubuntu` run of the
commit to tag that started after the icpp-candid commit to tag reached `main`
(see the tag prerequisite); the version-bump push starts one.

## Verify the sibling repos

Mandatory before tagging, and run in CI (see
README-feature-guide.md, Ceremony 4). The version-bump push to `main` starts
it with every leg (up to an hour); watch the run of that commit (a
later push to `main` cancels it, and moves the commits to tag):

```bash
gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $(gh run list -R icppWorld/icpp-pro --workflow siblings-verify.yml --event push --commit <sha> --limit 1 --json databaseId --jq '.[0].databaseId')
```

Every leg must pass on the icpp-pro and icpp-candid commits you are about to
tag. A run resolves icpp-candid `main` when it starts, so it counts only if it
started after the icpp-candid commit to tag reached `main`. When there is no
such run (the icpp-pro push changed none of the workflow's paths, or a fix
merged in icpp-candid only), start one and watch it; `gh workflow run` prints
the URL of the run it creates:

```bash
(set -o pipefail; id=$(gh workflow run siblings-verify.yml -R icppWorld/icpp-pro --ref main | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)
```

Run `make check-sibling-pins` before tagging: every line must pass except the
icpp-demos and llama_cpp_canister pins, which are bumped after the release
(Follow up steps). Run it from the main checkout, not from a worktree: it needs
clones of icpp-demos, llama_cpp_canister and icpp-binaryen next to icpp-pro. It
fetches each one and reads the pins from its `origin/main`, so it does not
matter which branch a clone is on.

## Fuzz the release candidate

Only when the maintainer chose the long run (see
[Recommend to run or skip the long fuzz run](#recommend-to-run-or-skip-the-long-fuzz-run)):
start it right after the version bump. On every push that changes code, CI
fuzzes the Candid decoder & encoder for a minute per target. The long run gives
each target an hour, about 3.5 hours in total, in the manually triggered `fuzz`
workflow:

```bash
# Or: GitHub > Actions > fuzz > Run workflow
(set -o pipefail; id=$(gh workflow run fuzz.yml -R icppWorld/icpp-pro --ref main -f seconds=3600 | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)
```

It fuzzes icpp-pro's `--ref` and icpp-candid's branch of the same name, or
`main` when icpp-candid has none. On a tag `--ref`, it fuzzes icpp-candid's tag
of that name, and fails when that tag does not exist. To fuzz another
icpp-candid ref, add `-f icpp-candid-ref=<ref>`.

A run uses the workflow of its `--ref`, and up to v7.6.0 that workflow shows a
crash in public. So never run it on a tag or branch without
`test/fuzz/crash-recipients.txt`: to fuzz an older icpp-candid, use
`--ref main -f icpp-candid-ref=<tag>`.

A crash blocks the release. [Open it](#open-a-crash-that-ci-found) and check
whether the last release crashes on the input too. If it does and the crash is a
vulnerability, follow [Security vulnerabilities](#security-vulnerabilities)
instead of the rest of this paragraph. Fix the bug in icpp-candid and keep the
input in `test/fuzz/regressions/`. Put the run length, the result and the two
commits printed by the run's `versions` step in the release notes. When the run
was skipped, say so there, with the reason.

### Open a crash that CI found

CI's logs and artifacts are public, so `cicd-ubuntu` and `fuzz` show only which
target crashed. The crashing input and the sanitizer output are in the run's
`fuzz-crashes` artifact, encrypted with [age](https://age-encryption.org) to the
public key in `test/fuzz/crash-recipients.txt`. Only the maintainer has the
private key, and opens the crash on their own machine, outside the repo, with
age 1.3 or later:

```bash
d=$(mktemp -d) && gh run download <run id> -R icppWorld/icpp-pro -n fuzz-crashes -D "$d" && for f in "$d"/*.age; do age --decrypt --identity <private key file> "$f" | tar -xz -C "$d"; done; ls "$d"/*/
```

The artifact also has each input that ran for more than 10 seconds without a
crash. That does not fail the run, but check it the same way: a slow input can
be a vulnerability too. `fuzz-crashes` on a green run means there is one.

Without the private key nobody can open a crash, so keep a backup of it. To
replace the key, make a new one with `age-keygen -pq -o <private key file>` and
put its public key, which starts with `age1pq1`, in
`test/fuzz/crash-recipients.txt`; the old key still opens the older artifacts. The private key never goes into the repo, a CI secret, a log or
a chat.

## Tag & publish

**Prerequisite: do not tag until, on the exact icpp-pro and icpp-candid commits
you are about to tag, the deep reviews have ended with nothing left to fix (see
[Deep reviews of the release](#deep-reviews-of-the-release)), `siblings-verify`
has passed (see
[Verify the sibling repos](#verify-the-sibling-repos) for which run counts),
icpp-pro's CI, its `upgrade` legs included, is green on a run that started
after the icpp-candid commit to tag reached `main` (icpp-candid has no CI of its
own), `make check-sibling-pins` passes but for the sibling pins, and the `fuzz`
workflow has passed with `seconds=3600`, unless the maintainer chose to skip
it.** The fuzz run is started by hand and nothing starts it for you; see
[Fuzz the release candidate](#fuzz-the-release-candidate). The fuzzed commits
are in its `versions` step. To find the run:

```bash
gh run list -R icppWorld/icpp-pro --workflow fuzz.yml --branch main --status success --limit 1
```

Publishing is **CI-only**. Pushing a `vX.Y.Z` tag runs that repo's
`.github/workflows/release.yml`, which builds the distributions and uploads
them to PyPI with [trusted publishing](https://docs.pypi.org/trusted-publishers/)
(OIDC). There is no API token, no `.pypirc`, and nothing is ever uploaded
by hand.

Tag **icpp-candid first**: icpp-pro pins `icpp-candid==X.Y.Z`, and icpp-pro's
release workflow refuses to publish until that exact version is on PyPI.

```bash
# 1. icpp-candid
cd icpp-candid
git checkout main && git pull
git tag vx.y.z
git push origin vx.y.z
```

Watch the run to completion — **a red leg means nothing was published**:

```bash
gh run watch --exit-status --interval 60 -R icppWorld/icpp-candid $(gh run list -R icppWorld/icpp-candid --workflow release.yml --branch vx.y.z --limit 1 --json databaseId --jq '.[0].databaseId')
```

The run of the tag takes a few seconds to show up in `gh run list`.

Confirm it is really on PyPI before continuing:

```bash
pip download icpp-candid==x.y.z --no-deps -d /tmp/candid-check
```

```bash
# 2. icpp-pro
cd ..
git checkout main && git pull
git tag vx.y.z
git push origin vx.y.z
```

Watch that run the same way (`-R icppWorld/icpp-pro`).

The tag must point at a commit whose `version.py` already says `x.y.z` — both
workflows assert this and fail the release on a mismatch, rather than quietly
republishing the previous version.

### One-time setup (maintainer)

Required once per project, before the first tag-triggered release can publish
(and again if a publisher ever has to be re-created).

On PyPI (pypi.org → project → Manage → Publishing → add a GitHub publisher):

| PyPI project  | Owner       | Repository    | Workflow name | Environment |
|---------------|-------------|---------------|---------------|-------------|
| `icpp-candid` | `icppWorld` | `icpp-candid` | `release.yml` | `pypi`      |
| `icpp-pro`    | `icppWorld` | `icpp-pro`    | `release.yml` | `pypi`      |

On GitHub: each repo needs an environment named `pypi`. It scopes the OIDC claim,
and its required reviewer (`icppWorld`) approves each publish: the release run
waits at the `publish` job until the reviewer approves it, under "Review
deployments" on the run's page.

## Security vulnerabilities

A flaw in a **released** version that lets someone do what they should not gets
a GitHub security advisory and a CVE, however it was found: by a review, a scan,
a test, a user or a report through [SECURITY.md](SECURITY.md). A flaw that was
never in a release, hardening without a real attack, and what SECURITY.md leaves
out get none.

Until the advisory is published, the flaw stays private: no pull request, commit
message, branch name, issue, release note or public comment says what it is or
how to use it. Where a pull request lists what its reviews found, leave it out
and record it in the draft advisory. If it becomes public anyway, for instance
in a bot's comment, release the fix and publish the advisory at once.

An AI agent asks the maintainer before each CVE request, each report to another
project, the first public push of a fix, and each publication of an advisory.

1. **Confirm it.** Reproduce it on your own machine, not in public CI, and find
   the first released version that has it. A published CVE cannot be taken back,
   only marked as rejected. When a CI run found it, such as a fuzz crash in
   `cicd-ubuntu` or `fuzz`, [open it](#open-a-crash-that-ci-found), then delete
   the run (`gh run delete <run id> -R icppWorld/icpp-pro`): the crash itself is
   encrypted, but the public log says which target crashed.
2. **Draft the advisory** in the repository whose code is at fault, under
   Security > Advisories > New draft security advisory: a flaw in the Candid
   library goes to icpp-candid, any other to icpp-pro. One flaw gets one
   advisory and one CVE. For a flaw in the Candid library, list both pip
   packages as affected, icpp-candid and icpp-pro, because users install
   icpp-pro. Fill in the affected versions, the severity (CVSS), the impact and
   a workaround if there is one. Then click "Request CVE": the draft stays
   private, and GitHub usually answers within 72 hours. Do not hold the fix or
   its release for the answer. For a flaw in another project's code that we
   ship, such as ic-wasi-polyfill or a library that icpp-candid vendors, report
   it there in private instead of requesting a CVE: that project requests it,
   and our advisory gives its number. Agree with that project when our fix may
   go public; when it does not answer, the maintainer decides that, and who
   requests the CVE. When it has no private channel, do not open a public issue:
   the maintainer contacts its owner directly, and decides the same.
3. **Fix it in private**, with a regression test: in local clones, or in the
   temporary private fork that the advisory offers. CI does not run there, so
   the fix still needs a public pull request, in neutral words. A regression
   test shows how to attack, so push nothing to a public repository, no branch,
   CI run or pull request, until the reviews are clean and the release can
   follow right after the merge. Make the fix the last change of its release:
   before you push it, merge everything else that the release ships, and finish
   the reviews and scans that can run on a local branch. A fix in icpp-candid
   has its test in icpp-pro: hold back both, then push both branches together,
   as for any change of the two. Before the push, the maintainer switches
   CodeRabbit off for each repository that you push to, in the repository access
   of its GitHub App, so that it does not describe the flaw. Do not use
   `@coderabbitai ignore` instead: anyone who watches the repository would see
   which pull request fixes a flaw. The pull request merges on the other
   reviews, and does not say that CodeRabbit was off or did not review it.
4. **Release it.** Follow this guide as for any release, but do not ask
   CodeRabbit for the full review of the review PRs. Both packages get the new
   version, also when only one had the flaw.
5. **Upgrade our own canisters** and hand the new version to llama_cpp_canister
   and email-canister, as in [Follow up steps](#follow-up-steps). When the flaw
   reaches their released canisters, say so in the handoff: each makes a fixed
   release, and an advisory of its own that names the same CVE.
6. **Publish the advisory** once our canisters are upgraded and, when the flaw
   reaches llama_cpp_canister or email-canister, their fixed releases are out,
   but no later than 14 days after the release of step 4: on that day, publish
   it even when one of those upgrades or releases is not done yet, and say in it
   which of the two canisters has no fixed release. Another project's flaw has
   no such deadline: wait until that project has published it or agrees, or,
   when it does not answer, until the maintainer decides. Set the fixed version
   first, else users are told of the flaw with nothing to upgrade to. Tell users
   to install the fixed version, and to rebuild and upgrade their canisters: a
   new package alone does not fix a deployed canister. Then add the advisory's
   link and its CVE to the release notes in icpp-docs. Switch CodeRabbit on
   again.

## Follow up steps

- Redeploy greet canister to IC, as the identity that controls it on mainnet.
  The machine-wide active identity is usually `anonymous`, which cannot deploy,
  so the name comes from `.icp-identity` at the repo root (git-ignored, one
  line, per developer - see README-contributors-guide.md).

  Deploy the wasm that CI built: the `cicd-ubuntu` run that the push of the
  tagged commit to `main` started keeps it as the artifact `greet-wasm`, for 90
  days, after deploying it to a local network. That run passed before you
  tagged, so there is no need to wait for the tag's own run. From the root of
  icpp-pro, with the tags of both repos fetched:
  ```bash
  id=$(gh run list -R icppWorld/icpp-pro --workflow cicd-ubuntu.yml --branch main --event push --commit "$(git rev-parse 'vx.y.z^{commit}')" --status success --limit 1 --json databaseId --jq '.[0].databaseId') && [ -n "$id" ] && candid=$(git -C icpp-candid rev-parse 'vx.y.z^{commit}') && gh run view "$id" -R icppWorld/icpp-pro --log | awk -F'\t' -v c="$candid" '/greet\.wasm\.sha256/ {job = $1} index($0, c) {used[$1]} END {exit !(job in used)}' && d=$(mktemp -d) && gh run download "$id" -R icppWorld/icpp-pro -n greet-wasm -D "$d" && make greet-deploy-ic WASM="$d/greet.wasm"
  ```
  The `awk` stops the command when the job that built the wasm used another
  icpp-candid commit than the tagged one: each job of that run checks out
  icpp-candid by itself. When it stops there, or finds no run, wait for the
  tag's run and use its ID as `id`. `greet-deploy-ic` checks the wasm against
  the sha256 in the artifact, deploys it, and fails unless the canister then
  runs exactly that wasm. Always download by run ID, from one of these two runs:
  the sha256 is in the same artifact, so it shows a damaged file, not where the
  wasm came from. `make greet-deploy-ic` without `WASM` builds the wasm on your
  machine instead.
- Bump the sibling version pins to the released version:
  - `icpp-demos/requirements.txt` — `icpp-pro>=X.Y.Z`, through an icpp-demos PR.
  - llama_cpp_canister and email-canister bump their own pins: hand each the
    bump through its `_handoff/`. For llama that is `requirements.txt`
    (`icpp-pro==X.Y.Z`) and `docker/docker-compose.yml` (the
    `icpp: &icpp "X.Y.Z"` anchor and the
    `name: &base_name "llama-cpp-canister-build:icpp-X.Y.Z"` literal). Say in
    both handoffs that every bump changes the wasm hash, also when no code
    changed: the wasm's `icp:private icpp:compiler` section holds icpp-pro's
    version. llama's own release process
    (`.claude/skills/llama_cpp_canister-release`) rebuilds and tests its docker
    wasm against the published release; never run that docker leg from here.
    `make check-sibling-pins` does not read email-canister's pin: the Result
    of its handoff confirms that bump.
  - `make check-sibling-pins` is green once the icpp-demos pin and llama's bump
    have merged.
- Release new docs (the `icpp-docs` repo):
  - Update the version label in the `mkdocs.yml` nav (the only place it is),
    and add the release to `docs/release-notes.md`
  - `make site-build` and `make icp-deploy` (from icpp-docs)
- Announcement in OpenChat
- Update icpp-demos
  - Redeploy canister of api-reference, as the identity in icpp-demos'
    own `.icp-identity`, with the wasm that CI built: the demos leg of the
    `siblings-verify` run that the push of the tagged commit to `main` started
    keeps it as the artifact `api-reference-wasm`, for 90 days, after testing
    it. From the root of icpp-demos, with icpp-pro next to it, both on an
    up-to-date `main`, with the tags of icpp-pro and its icpp-candid fetched:
    ```bash
    id=$(gh run list -R icppWorld/icpp-pro --workflow siblings-verify.yml --branch main --event push --commit "$(git -C ../icpp-pro rev-parse 'vx.y.z^{commit}')" --status success --limit 1 --json databaseId --jq '.[0].databaseId') && [ -n "$id" ] && candid=$(git -C ../icpp-pro/icpp-candid rev-parse 'vx.y.z^{commit}') && gh run view "$id" -R icppWorld/icpp-pro --log | grep -c "$candid" && d=$(mktemp -d) && gh run download "$id" -R icppWorld/icpp-pro -n api-reference-wasm -D "$d" && make api-reference-deploy-ic WASM="$d/demo.wasm"
    ```
    It makes the same checks as the greet deploy, that of the icpp-candid commit
    included. The filters leave out the runs started by hand: those can have
    tested a branch of icpp-demos that is not merged. If the command finds no
    run, the run used another icpp-candid commit, or `canisters/api_reference`
    changed on icpp-demos' `main` after that run, start one without overrides, with
    `gh workflow run siblings-verify.yml -R icppWorld/icpp-pro --ref vx.y.z`, and
    once it has passed, use the ID from the URL it prints as `id`.
