[![icpp-pro](https://github.com/icppWorld/icpp-pro/actions/workflows/cicd-ubuntu.yml/badge.svg)](https://github.com/icppWorld/icpp-pro/actions/workflows/cicd-ubuntu.yml)
[![icpp-pro](https://github.com/icppWorld/icpp-pro/actions/workflows/cicd-mac.yml/badge.svg)](https://github.com/icppWorld/icpp-pro/actions/workflows/cicd-mac.yml)

# C++ Canister Development Kit

icpp-pro is a cdk to develop C++ smart contracts for the  [Internet Computer](https://internetcomputer.org/).

Its Candid library is 100% compliant with the [Candid Interface Specification](https://github.com/dfinity/candid/blob/572c80a/spec/Candid.md) (spec 0.1.8, dfinity/candid@572c80a), within its [limits](https://icpp-pro.onicai.com/candid-compliance.html#limits): it decodes every message of the spec, and encodes every value, recursive types included, to the bytes of the reference implementation. All 472 asserts of the official suite pass, and all 1190 with the Candid tests of the Rust and Motoko CDKs. See [Candid compliance](https://icpp-pro.onicai.com/candid-compliance.html).

# In the wild

Check out these real world on-chain AI examples build with icpp-pro:

- [funnai.onicai.com](https://funnai.onicai.com/) ✨
- [icgpt.onicai.com](https://icgpt.onicai.com/) ✨
- [IConfucius](https://github.com/onicai/IConfucius) ✨
- [llama_cpp_canister](https://github.com/onicai/llama_cpp_canister) ✨

--- 

## Installation

```bash
pip install icpp-pro
```

## Documentation

See the [icpp-pro documentation](https://icpp-pro.onicai.com).

## Source Code

The source code is open source and available at:

- [icpp-pro](https://github.com/icppWorld/icpp-pro)
- [icpp-candid](https://github.com/icppWorld/icpp-candid)

## Contributing

- Set up with the [Contributors Guide](README-contributors-guide.md). The
  [Feature Guide](README-feature-guide.md) describes how a change is planned,
  tested and released.
- Work on a branch and open a pull request into `main`. Every pull request
  needs a manual approval from the maintainer before it merges.
- Before each push to a pull request:
  - on a larger change (over ~200 lines), `/simplify` first;
  - `/code-review` and `/security-review` of the branch, each repeated until a
    round leaves nothing to address. Pass each round the findings already
    decided, so it does not redo them; when a round only reverses an earlier
    one, record the choice and stop;
  - `make all-static` and the tests of the affected canisters pass.
- CI runs the full test suite and the upgrade test (`cicd-ubuntu`'s `upgrade`
  job) on every icpp-pro push that changes code. `siblings-verify` runs on
  every icpp-pro push that changes its source, scripts or build files: it
  checks icpp-docs on each, and icpp-demos on `main`, by dispatch, and on a
  branch when icpp-demos or icpp-candid has a branch of the same name
  (README-feature-guide.md, Ceremony 4). icpp-candid has no CI of its own:
  for an icpp-candid change, push its branch first, then icpp-pro's branch of
  the same name. A workflow that this push did not start (its paths did not
  change), or that started before the icpp-candid branch existed, you start
  on icpp-pro's branch by hand, without ref overrides, and watch it. For
  `cicd-*` it cancels the earlier run on that branch; a `siblings-verify`
  dispatch runs beside the push run, and the dispatch is the one that counts.
  The workflows are `cicd-ubuntu`, `cicd-mac`, `cicd-wheel-test` and
  `siblings-verify`:
  `(set -o pipefail; id=$(gh workflow run <workflow>.yml -R icppWorld/icpp-pro --ref <branch> | grep -o 'runs/[0-9]*' | cut -d/ -f2) && [ -n "$id" ] || { echo 'no run ID from gh workflow run' >&2; exit 1; }; sleep 10; gh run watch --exit-status --interval 60 -R icppWorld/icpp-pro $id)`.
  Until they pass, the icpp-candid pull request has not been tested.
- The required checks (`all-ubuntu`, `all-mac`) count only from runs a push
  starts; a run started by hand does not satisfy them. A push that changes no
  code path starts none, so give each such push to a pull request a one-line
  change to `.github/trigger.txt`.
- Every compile (native or wasm, even of one canister) and every test run
  happens in CI: the maintainer's laptop is old and easily overloaded. Locally
  run only edits, `git`/`gh` and checks that take seconds (format, lint,
  types: `make all-static`); a local build or test, even to debug one leg,
  needs the maintainer's yes first.
- CodeRabbit on GitHub reviews each pull request when it opens. Each of its
  findings gets a fix, or a reply saying why not. Ask it for a re-review
  (`@coderabbitai review`) only after a code fix of a real finding. It does
  not block a merge: when it is rate-limited or slow, the pull request merges
  on the clean reviews above, and says so.
- The pull request lists each review's findings and what was done about them.
- A change to `CLAUDE.md` or to the skills in `.claude/skills/` also gets a
  prompt audit (`/claude-api prompt-audit`).
- A release gets two deeper reviews on top: see the
  [release guide](README-release-guide.md#deep-reviews-of-the-release).

## Community

Please join our [C++ community on OpenChat](https://oc.app/community/cklkv-3aaaa-aaaar-ar7uq-cai/?ref=6e3y2-4yaaa-aaaaf-araya-cai)

