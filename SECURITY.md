# Security policy

## Reporting a vulnerability

Report it privately: on this repository's
[Security page](https://github.com/icppWorld/icpp-pro/security), click
"Report a vulnerability". Please do not open a public issue or pull request
for it.

Describe the affected version, how to reproduce it, and what an attacker gains.
You are credited in the published advisory, unless you prefer not to be.

## Supported versions

Fixes go into the next release, on top of the latest one. Older releases get no
fixes.

A canister contains the C++ code of the icpp-pro version that built it. To get a
fix into a deployed canister, install the fixed version, then rebuild and
upgrade the canister.

## What counts

- A flaw in the code that icpp-pro builds into a canister, third-party code such
  as ic-wasi-polyfill included, or in the `icpp` command and its toolchain
  installers, that lets someone do what they should not.
- Not a flaw in the Mock IC or in a native build, which are for debugging on
  your own machine, nor something only a canister's own controller can do.
- For a flaw in the Candid library, report to
  [icpp-candid](https://github.com/icppWorld/icpp-candid/security). When in
  doubt, report it here.

Confirmed vulnerabilities in a released version are published as
[security advisories](https://github.com/icppWorld/icpp-pro/security/advisories), with a
CVE.
