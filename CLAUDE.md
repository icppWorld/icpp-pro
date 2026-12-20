# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

icpp-pro is a C++ Canister Development Kit (CDK) for the Internet Computer. It's a Python CLI tool (`icpp`) that compiles C++ smart contracts to WebAssembly for deployment on the IC blockchain, with a native build mode for local debugging using a Mock IC.

The source code is open source:
- https://github.com/icppWorld/icpp-pro
- https://github.com/icppWorld/icpp-candid

**Key dependency:** `icpp-candid` is cloned as a nested repo inside `icpp-pro/icpp-candid/` and installed separately.

## Development Setup

```bash
# Conda environment
conda create --name icpp-pro python=3.11
conda activate icpp-pro

# Install icpp-candid + icpp-pro in editable mode with dev deps
make install-python

# Install toolchains
icpp install-wasi-sdk
icpp install-rust
make install-icp
```

## Common Commands

| Command                                 | Purpose                                                                           |
|-----------------------------------------|-----------------------------------------------------------------------------------|
| `make all-tests`                        | Run everything (CI only, never on the laptop, see Testing)                        |
| `make all-static`                       | All static checks (cpp-format, cpp-lint, python-format, python-lint, python-type) |
| `make all-canister-native`              | Build all canisters as native executables (CI only, see Testing)                  |
| `make all-canister-deploy-local-pytest` | Deploy canisters to a local icp network, run pytest (CI only, see Testing)        |
| `make python-format`                    | Format Python with black                                                          |
| `make python-lint`                      | Lint Python with pylint                                                           |
| `make python-type`                      | Type check Python with mypy (strict mode)                                         |
| `make cpp-format`                       | Format C++ with clang-format from wasi-sdk                                        |
| `make install-python`                   | Reinstall icpp-candid + icpp-pro in editable mode                                 |
| `make pypi-build`                       | Build distribution packages                                                       |

### Running a Single Canister Test

Every compile (native or wasm, even of one canister) and every test run happens
in CI: the maintainer's laptop is old and easily overloaded. Locally, run only
edits, `git`/`gh` and checks that take seconds (format, lint, types:
`make all-static`). The commands below are what CI runs for one canister; run
them locally only to debug, and only with the maintainer's yes.

```bash
# Native build (for debugging) - from a canister directory. Once, from the
# repo root: `make install-didc`; the native tests in Candid text run didc.
cd test/canisters/canister_1
icpp build-native
icpp run-native   # runs ./build-native/mockic.exe under the memory guard

# WASM build + deploy + pytest against local network.
# Deploy as the same identity the tests run as, so the caller of a test is the
# canister's controller. `make` creates `icpp-pro-testing` if it is missing.
cd test/canisters/canister_1
export ICPP_PRO_TEST_IDENTITY=icpp-pro-testing
icpp build-wasm
icp network start --background
icp deploy --environment local --yes --identity $ICPP_PRO_TEST_IDENTITY
pytest --network=local
```

## Architecture

### Source Layout (src-layout)

- `src/icpp/` - Main Python package
  - `__main__.py` - CLI entry point using Typer (`icpp` command)
  - `commands_build_wasm.py` / `commands_build_native.py` - Core build commands
  - `commands_build_library.py` / `commands_build_library_native.py` - Library builds
  - `commands_init.py` - `icpp init` scaffolding
  - `commands_install_wasi_sdk.py` / `commands_install_rust.py` - Toolchain installers
  - `icpp_toml.py` - Parser for `icpp.toml` canister configuration files
  - `config_default.py` - Global defaults (paths, compiler flags, tool versions)
  - `smoketest.py` - Utilities for canister API testing (`call_canister_api`)
  - `conftest_base.py` - Shared pytest fixtures (network, identity, principal)
  - `run_shell_cmd.py` / `run_icp_cmd.py` - Command execution helpers
  - `decorators.py` - e.g. `@requires_wasi_sdk()`
  - `version*.py` - Pinned versions for wasi-sdk, rust, wasi2ic, ic-wasi-polyfill
- `src/icpp/ic/` - C++ headers and source for IC bindings
  - `ic0/` - Low-level IC0 API (C bindings)
  - `ic0mock/` - Mock IC0 for native debugging
  - `canister/` - Canister lifecycle hooks
  - `icapi/` - IC API C++ wrappers
- `src/icpp/canisters/greet/` - Template canister (used by `icpp init`)
- `test/canisters/` - Integration test canisters (canister_1, canister_flags, canister_http, etc.).
  `canister_upgrade` is upgraded in place by `make all-tests` and by the upgrade test
  (CI's `upgrade` job; `make upgrade-test-canister-upgrade` debugs it locally, with
  the maintainer's yes),
  guarding IC_API in `canister_pre_upgrade` / `canister_post_upgrade`
- `scripts/` - CI orchestration (all_canister_native.py, all_canister_deploy_local_pytest.py)
- `icpp-candid/` - Nested dependency repo (C++ Candid library, separate PyPI package)

### Build Modes

Every canister supports two build targets configured in `icpp.toml`:
- **WASM** (`icpp build-wasm`): Production builds using wasi-sdk compiler, outputs `.wasm`
- **Native** (`icpp build-native`): Debug builds using system clang, outputs `mockic.exe` with Mock IC

### Configuration Files

- `icpp.toml` - Per-canister build configuration (source files, include dirs, compiler flags)
- `icp.yaml` - icp-cli project file: canisters, networks & environments
- `.clang-format` - C++ formatting rules (from wasi-sdk)
- `.pylintrc` - Pylint configuration
- `.mypy.ini` - Mypy strict mode configuration

### External Toolchains

- wasi-sdk (WASM compiler), installed to `~/.icpp/`
- Rust (for wasi2ic converter), installed to `~/.icpp/`
- icp-cli (Internet Computer SDK), installed globally with npm by `make install-icp`

## Code Quality

- **Python formatting:** black
- **Python linting:** pylint
- **Python type checking:** mypy (strict mode)
- Linter pins live in `pyproject.toml` and are kept identical across
  icpp-candid, icpp-demos and llama_cpp_canister — verified by `make check-sibling-pins`
- **C++ formatting:** clang-format from wasi-sdk
- **Pre-commit hook:** `cp pre-commit-mac .git/hooks/pre-commit && chmod +x .git/hooks/pre-commit`

## Testing

Tests run in two modes:
1. **Native:** Build with `icpp build-native`, run it with `icpp run-native`.
   Never run `mockic.exe` directly: natively nothing caps its memory, so a bug that
   allocates without limit fills the host's memory within minutes. `icpp run-native`
   runs it under a memory guard: over `--max-gb` (default 4, the IC's limit for a
   wasm32 heap; `make all-canister-native` uses `NATIVE_MAX_GB ?= 0.5`), it kills
   the run, prints an ERROR and fails, in CI too. A debugger on `mockic.exe` is the
   one exception
2. **Deployed:** Build WASM, deploy to a local icp network, run pytest with `--network=local`

Both modes run in CI, not on the laptop: no compile and no test run there, not even
of one canister, unless the maintainer says yes to a local run to debug. CI runs
`make all-tests` (on Python 3.14 for each OS; on Intel macOS it deploys only greet) on
every push to a PR that changes code.

`make all-tests` and `make smoke-tests` build the icpp-candid library once per set of
compile flags and reuse it in every other canister, through a fresh
`ICPP_CANDID_LIBRARY_DIR` folder per run (`--candid-library-dir` on the build commands;
`src/icpp/candid_library.py`). CI also keeps the wasm ones between runs, keyed on the
source hashes. Nothing checks the sources, so never point it at a folder that outlives a
change to them.

Pytest fixtures from `conftest_base.py` provide: `network`, `identity`, `principal`, `identity_anonymous`, `identity_default`. Test conftest files import these with `from icpp.conftest_base import *`.

**Tests must be told which identity to run as** — `pytest --identity <name>` or
`export ICPP_PRO_TEST_IDENTITY=<name>`; there is no fallback. The name is passed to every
icp command as `--identity`. icpp-pro never reads or writes the machine-wide active identity
(`icp identity default`), because it is shared with every other process on the machine: using
it would clobber the identity you use for mainnet work, and leave a run exposed to anything
that changes it mid-flight. Deploy with the same identity the tests run as, so that the caller
of a test is the canister's controller. This repo uses `icpp-pro-testing`, created by the
Makefile.

## Version Management

Version is single-sourced in `src/icpp/version.py`. The bump is a manual edit,
done in lockstep with the nested icpp-candid repo (same version number, always)
per README-release-guide.md. `make check-sibling-pins` verifies the version and
linter pins across icpp-pro, icpp-candid, icpp-demos, and llama_cpp_canister.

## Feature Development Process

**README-feature-guide.md is the canonical process** for planning,
implementing, testing, and releasing features — including the
backward-compatibility rule (additive only; canisters built with the previous
release must upgrade as-is, enforced by the `upgrade` job of `cicd-ubuntu.yml`
on every icpp-pro push that changes code) and the sibling verification
(`siblings-verify.yml`). Both run in CI; debug a red upgrade leg from its CI
log, and only with the maintainer's yes run its failing Makefile targets on the
laptop, one at a time.
Reviews are defined once, in README.md's Contributing section; releases in
README-release-guide.md.
The skills `icpp-pro-new-feature`, `icpp-pro-verify-siblings`, and
`icpp-pro-release` (`.claude/skills/`) wrap the ceremonies.

The `todo/` folder is the living roadmap: `todo/ic0-api-inventory.html` tracks
the IC0-parity project, `todo/artifacts.md` indexes the published artifact
pages. Keep both current as features land (Ceremony 6).

`todo/` is **git-ignored** — it holds working notes, not repo state. The
shareable copy of the roadmap is its published artifact, so republishing is
what makes a roadmap change visible to anyone else; never assume a teammate
can see the local file.
