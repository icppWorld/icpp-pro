"""scripts/deploy_wasm.py deploys only a wasm that matches its sha256, and
fails unless the canister then runs exactly that wasm."""

# pylint: disable=missing-function-docstring, redefined-outer-name

import hashlib
import json
import subprocess
from pathlib import Path
from typing import Any, Optional

import pytest

from scripts import deploy_wasm

WASM = b"\0asm the wasm that CI built"
SHA256 = hashlib.sha256(WASM).hexdigest()


@pytest.fixture
def wasm(tmp_path: Path) -> Path:
    """A downloaded artifact: the wasm and what sha256sum wrote."""
    folder = tmp_path / "greet-wasm"
    folder.mkdir()
    (folder / "greet.wasm").write_bytes(WASM)
    (folder / "greet.wasm.sha256").write_text(f"{SHA256}  greet.wasm\n", "utf-8")
    return folder / "greet.wasm"


@pytest.fixture
def canister_dir(tmp_path: Path) -> Path:
    folder = tmp_path / "greet"
    folder.mkdir()
    return folder


def fake_icp(
    monkeypatch: pytest.MonkeyPatch,
    module_hash: Optional[str] = "0x" + SHA256,
    deploy_fails: bool = False,
) -> list[list[str]]:
    """Records the icp commands; the canister then runs this module hash."""
    commands: list[list[str]] = []

    def run(cmd: list[str], **_kwargs: Any) -> subprocess.CompletedProcess[str]:
        commands.append(cmd)
        if cmd[1] == "deploy":
            if deploy_fails:
                raise subprocess.CalledProcessError(1, cmd)
            return subprocess.CompletedProcess(cmd, 0)
        status = json.dumps({"name": "greet", "module_hash": module_hash})
        return subprocess.CompletedProcess(cmd, 0, stdout=status)

    monkeypatch.setattr(subprocess, "run", run)
    return commands


def run_main(monkeypatch: pytest.MonkeyPatch, canister_dir: Path, wasm: Path) -> int:
    argv = ["deploy_wasm.py", "--canister-dir", str(canister_dir)]
    argv += ["--canister", "greet", "--wasm", str(wasm)]
    argv += ["--environment", "ic", "--identity", "me"]
    monkeypatch.setattr("sys.argv", argv)
    return deploy_wasm.main()


def test__deploys_the_wasm_as_the_given_identity(
    monkeypatch: pytest.MonkeyPatch, canister_dir: Path, wasm: Path
) -> None:
    commands = fake_icp(monkeypatch)
    assert run_main(monkeypatch, canister_dir, wasm) == 0
    assert (canister_dir / "build" / "greet.wasm").read_bytes() == WASM
    target = ["--environment", "ic", "--identity", "me"]
    assert commands == [
        ["icp", "deploy", "greet", "--yes", *target],
        ["icp", "canister", "status", "greet", "--json", *target],
    ]


def test__deploys_a_wasm_that_is_already_in_the_build_folder(
    monkeypatch: pytest.MonkeyPatch, canister_dir: Path, wasm: Path
) -> None:
    fake_icp(monkeypatch)
    wasm.parent.rename(canister_dir / "build")
    built = canister_dir / "build" / "greet.wasm"
    assert run_main(monkeypatch, canister_dir, built) == 0
    assert built.read_bytes() == WASM


@pytest.mark.parametrize(
    "sha256_file, error",
    [
        (f"{'0' * 64}  greet.wasm\n", "has sha256"),
        ("greet.wasm\n", "does not start with a sha256"),
        ("", "does not start with a sha256"),
        (None, "does not exist"),
    ],
)
def test__a_wasm_without_its_sha256_is_not_deployed(
    monkeypatch: pytest.MonkeyPatch,
    capsys: pytest.CaptureFixture[str],
    canister_dir: Path,
    wasm: Path,
    sha256_file: Optional[str],
    error: str,
) -> None:
    commands = fake_icp(monkeypatch)
    sidecar = wasm.with_name("greet.wasm.sha256")
    if sha256_file is None:
        sidecar.unlink()
    else:
        sidecar.write_text(sha256_file, encoding="utf-8")
    assert run_main(monkeypatch, canister_dir, wasm) == 1
    assert error in capsys.readouterr().err
    assert not commands
    assert not (canister_dir / "build").exists()


@pytest.mark.parametrize("module_hash", ["0x" + "0" * 64, None])
def test__fails_when_the_canister_runs_another_module(
    monkeypatch: pytest.MonkeyPatch,
    capsys: pytest.CaptureFixture[str],
    canister_dir: Path,
    wasm: Path,
    module_hash: Optional[str],
) -> None:
    fake_icp(monkeypatch, module_hash=module_hash)
    assert run_main(monkeypatch, canister_dir, wasm) == 1
    assert "runs module hash" in capsys.readouterr().err


def test__fails_when_the_deploy_fails(
    monkeypatch: pytest.MonkeyPatch, canister_dir: Path, wasm: Path
) -> None:
    commands = fake_icp(monkeypatch, deploy_fails=True)
    assert run_main(monkeypatch, canister_dir, wasm) == 1
    assert len(commands) == 1
