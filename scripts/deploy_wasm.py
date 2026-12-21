"""Deploy a wasm that CI built, without building it again.

    python scripts/deploy_wasm.py --canister-dir src/icpp/canisters/greet \\
        --canister greet --wasm greet-wasm/greet.wasm \\
        --environment ic --identity <name>

CI keeps the wasm next to `<wasm>.sha256`, the file `sha256sum` writes. This
script:

1. checks the wasm against that sha256;
2. copies it to `build/<canister>.wasm` in the canister's folder, where the
   canister's icp.yaml picks it up (its build step is `pre-built`);
3. runs `icp deploy`;
4. reads the module hash of the canister, and fails unless it is that sha256.

icpp-demos deploys its api_reference canister with this script too, through its
icpp-pro sibling checkout: it imports only the standard library.
"""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path


class DeployError(Exception):
    """The wasm was not deployed, or something else is deployed."""


def checked_sha256(wasm: Path) -> str:
    """The sha256 of the wasm, checked against `<wasm>.sha256` next to it."""
    sidecar = wasm.with_name(wasm.name + ".sha256")
    for path in (wasm, sidecar):
        if not path.is_file():
            raise DeployError(f"{path} does not exist")
    # sha256sum writes: <hash>  <file name>
    expected = sidecar.read_text(encoding="utf-8").split(maxsplit=1)[:1]
    if not expected or not re.fullmatch(r"[0-9a-f]{64}", expected[0]):
        raise DeployError(f"{sidecar} does not start with a sha256")
    actual = hashlib.sha256(wasm.read_bytes()).hexdigest()
    if actual != expected[0]:
        raise DeployError(f"{wasm} has sha256 {actual}, {sidecar} says {expected[0]}")
    return actual


def deployed_module_hash(canister_dir: Path, canister: str, target: list[str]) -> str:
    """The sha256 of the wasm the canister runs."""
    status = subprocess.run(
        ["icp", "canister", "status", canister, "--json", *target],
        cwd=canister_dir,
        check=True,
        stdout=subprocess.PIPE,
        text=True,
    ).stdout
    return str(json.loads(status).get("module_hash")).removeprefix("0x")


def deploy(
    canister_dir: Path, canister: str, wasm: Path, environment: str, identity: str
) -> str:
    """Deploys the wasm and returns its sha256; raises when it is not running."""
    sha256 = checked_sha256(wasm)
    build_wasm = canister_dir / "build" / f"{canister}.wasm"
    if wasm.resolve() != build_wasm.resolve():
        build_wasm.parent.mkdir(exist_ok=True)
        shutil.copyfile(wasm, build_wasm)

    target = ["--environment", environment, "--identity", identity]
    subprocess.run(
        ["icp", "deploy", canister, "--yes", *target], cwd=canister_dir, check=True
    )
    deployed = deployed_module_hash(canister_dir, canister, target)
    if deployed != sha256:
        raise DeployError(
            f"canister {canister} runs module hash {deployed}, not {sha256}"
        )
    return sha256


def main() -> int:
    """Deploy one wasm."""
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--canister-dir", type=Path, required=True)
    parser.add_argument("--canister", required=True, help="its name in icp.yaml")
    parser.add_argument("--wasm", type=Path, required=True)
    parser.add_argument("--environment", required=True, help="e.g. local or ic")
    parser.add_argument("--identity", required=True)
    args = parser.parse_args()
    try:
        sha256 = deploy(
            args.canister_dir, args.canister, args.wasm, args.environment, args.identity
        )
    except (DeployError, subprocess.CalledProcessError) as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 1
    print(f"Canister {args.canister} on '{args.environment}' runs {sha256}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
