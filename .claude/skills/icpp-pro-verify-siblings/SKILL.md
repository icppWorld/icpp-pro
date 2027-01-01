---
name: icpp-pro-verify-siblings
description: Verify icpp-docs, icpp-demos, llama_cpp_canister and email-canister against an icpp-pro change, through the siblings-verify CI workflow - never as a whole on one machine
disable-model-invocation: false
user-invocable: true
---

# Verify the sibling repos

`README-feature-guide.md` Ceremony 4 is the source of truth; read it.

The sibling check runs in CI (`.github/workflows/siblings-verify.yml`), by
itself on an icpp-pro push that changes its source, scripts or build files.
The docs leg runs on every such push. The demos, llama_cpp_canister and
email-canister legs run on `main`, on a dispatch, and on a branch only when
that sibling or icpp-candid has a branch of the same name. The slowest,
llama_cpp_canister, takes up to an hour.
icpp-candid has no CI of its own: for an icpp-candid change, start icpp-pro's
CI and this check on icpp-pro's branch of the same name (README.md,
Contributing). A dispatch always runs every leg: run it by hand on an icpp-pro
branch for a full check before the merge, or for an icpp-candid change:

```bash
(set -o pipefail; id=$(gh workflow run siblings-verify.yml -R icppWorld/icpp-pro --ref <branch> | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)
```

`gh workflow run` prints the URL of the run it creates, so this watches that
run; it needs `gh` >= 2.87.0 (README-contributors-guide.md, "Install GitHub
CLI"). The 10-second wait is needed: a run watched the moment it is created
has no jobs yet, and `gh run watch` returns at once. `--interval 60` keeps a
long watch under the GitHub API limit (the default polls every 3 seconds).
In an agent session, run only the `gh workflow run` part, take the run ID
from the URL it prints, and wait on it in the background: with one
`gh-wait run <run id>` when the maintainer's own instructions ("Keeping me
informed") describe that tool, else with
`sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro <run id>`.

For a change in a sibling only, icpp-pro has no branch of that name: run it on
`main` with an override for each sibling that has the branch (guide
Ceremony 4), e.g. `--ref main -f icpp-demos-ref=<branch> -f icpp-docs-ref=<branch>`.
The run resolves the sibling refs to commits when it starts, and every leg
tests those commits: push the sibling branches first, and after a sibling fix
start a new run or re-run all jobs (re-running only the failed jobs tests the
old commits again).

Each sibling is tested at its branch of the same name, else `main`; a dispatch
can override that with `-f icpp-demos-ref=`, `-f icpp-docs-ref=`,
`-f icpp-candid-ref=`, `-f llama-ref=` or `-f email-canister-ref=`.

Do not run `make siblings-verify-api` or `siblings-verify-full` locally:
together the legs start dozens of clang processes and a local network per demo
canister, too heavy for one machine. When a CI log does not explain a failure,
reproduce one leg at a time at low parallelism.

The demos leg uploads its log on every run as the artifact
`siblings-verify-logs-demos` (`gh run download <run id> -n siblings-verify-logs-demos`).
