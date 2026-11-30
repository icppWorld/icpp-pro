---
name: icpp-pro-verify-siblings
description: Verify the sibling repos (icpp-docs, icpp-demos, and later llama_cpp_canister and email-canister) against an icpp-pro change, through the siblings-verify CI workflow - never as a whole on the laptop
disable-model-invocation: false
user-invocable: true
---

# Verify the sibling repos

`README-feature-guide.md` Ceremony 4 is the source of truth; read it.

The sibling check runs in CI (`.github/workflows/siblings-verify.yml`). It runs
by itself on every branch push that changes code. To run it by hand, e.g. at a
release or after a sibling's branch was pushed:

```bash
gh workflow run siblings-verify.yml --ref <branch>
gh run watch $(gh run list --workflow siblings-verify.yml --limit 1 --json databaseId --jq '.[0].databaseId')
```

Each sibling is tested at its branch of the same name, else `main`; a dispatch
can override that with `-f icpp-demos-ref=`, `-f icpp-docs-ref=` or
`-f icpp-candid-ref=`.

Never run `make siblings-verify-api` or `siblings-verify-full` on the laptop:
together the legs crashed it twice (2026-11-28). When a CI log does not explain
a failure, reproduce one leg at a time at low parallelism, and ask the
maintainer first if it is more than the docs build or a single canister.

On a failure, the demos leg uploads its log as the artifact
`siblings-verify-logs-demos` (`gh run download <run id> -n siblings-verify-logs-demos`).
