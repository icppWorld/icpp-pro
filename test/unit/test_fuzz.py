"""scripts/fuzz.py --private keeps what the fuzzers find out of the output, and
encrypts it so that only the holder of the private key can read it."""

# pylint: disable=missing-function-docstring, redefined-outer-name

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from scripts import fuzz

INPUT = "the-crashing-input"
TRACE = "the-stack-trace"

needs_age = pytest.mark.skipif(shutil.which("age") is None, reason="needs age")


@pytest.fixture
def build_path(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    monkeypatch.setattr(fuzz, "BUILD_PATH", tmp_path)
    return tmp_path


def fake_target(build_path: Path, artifact: str, exit_code: int) -> None:
    """A fuzz target that prints a trace, and writes an input like libFuzzer"""
    script = build_path / "fuzz_decoder"
    script.write_text(
        f"""#!{sys.executable}
import sys
print("{TRACE}")
print("{TRACE}", file=sys.stderr)
prefix = [a for a in sys.argv if a.startswith("-artifact_prefix=")][0]
if "{artifact}":
    open(prefix.split("=", 1)[1] + "{artifact}", "w").write("{INPUT}")
sys.exit({exit_code})
""",
        encoding="utf-8",
    )
    script.chmod(0o755)


@pytest.fixture
def private_key(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    """A throwaway key pair, instead of the maintainer's"""
    key = tmp_path / "key.txt"
    subprocess.run(["age-keygen", "-o", str(key)], check=True, capture_output=True)
    public = subprocess.run(
        ["age-keygen", "-y", str(key)], check=True, capture_output=True
    ).stdout
    recipients = tmp_path / "recipients.txt"
    recipients.write_bytes(public)
    monkeypatch.setattr(fuzz, "RECIPIENTS_PATH", recipients)
    return key


@needs_age
@pytest.mark.parametrize(
    "artifact, exit_code", [("crash-1", 77), ("slow-unit-1", 0), ("", 1)]
)
def test_private_finding_is_encrypted(
    build_path: Path,
    private_key: Path,
    capfd: pytest.CaptureFixture[str],
    artifact: str,
    exit_code: int,
) -> None:
    fake_target(build_path, artifact, exit_code)

    assert fuzz.fuzz("fuzz_decoder", [], private=True) == exit_code

    out, err = capfd.readouterr()
    assert "fuzz_decoder" in out
    # Neither the output, the input, nor the input's file name
    for secret in (INPUT, TRACE, artifact or TRACE):
        assert secret not in out + err

    (encrypted,) = (build_path / "encrypted").iterdir()
    tar = subprocess.run(
        ["age", "--decrypt", "--identity", str(private_key), str(encrypted)],
        check=True,
        capture_output=True,
    ).stdout
    opened = build_path / "opened"
    opened.mkdir()
    subprocess.run(["tar", "-xz", "-C", str(opened)], input=tar, check=True)
    contents = {
        p.name: p.read_text("utf-8") for p in (opened / "fuzz_decoder").iterdir()
    }
    assert contents.pop("fuzz_decoder.log").count(TRACE) == 2
    expected = {f"fuzz_decoder-{artifact}": INPUT} if artifact else {}
    assert contents == expected


def test_private_clean_run_shows_its_output(
    build_path: Path, capfd: pytest.CaptureFixture[str]
) -> None:
    fake_target(build_path, "", 0)
    assert fuzz.fuzz("fuzz_decoder", [], private=True) == 0
    assert TRACE in capfd.readouterr().out
    assert not (build_path / "encrypted").exists()


def test_local_run_shows_the_crash(
    build_path: Path, capfd: pytest.CaptureFixture[str]
) -> None:
    fake_target(build_path, "crash-1", 77)
    assert fuzz.fuzz("fuzz_decoder", []) == 77
    assert TRACE in capfd.readouterr().out
    assert (build_path / "crashes/fuzz_decoder-crash-1").read_text("utf-8") == INPUT


@needs_age
def test_private_fails_before_fuzzing_without_a_key(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setattr(fuzz, "RECIPIENTS_PATH", tmp_path / "missing.txt")
    monkeypatch.setattr(sys, "argv", ["fuzz", "run", "--private"])
    monkeypatch.setattr(fuzz, "build", lambda: pytest.fail("built the targets"))
    with pytest.raises(subprocess.CalledProcessError):
        fuzz.main()


@needs_age
def test_the_committed_key_works() -> None:
    assert fuzz.encrypt(b"x").startswith(b"age-encryption.org/v1")
