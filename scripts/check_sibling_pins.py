"""Checks that version & linter pins are in sync across the icpp repos.

The layout is the one prescribed by README-contributors-guide.md: icpp-demos
& llama_cpp_canister are cloned as siblings of icpp-pro, and icpp-candid is
nested inside icpp-pro. icpp-binaryen must be cloned as a sibling too.

icpp-pro and icpp-candid are read from the working tree. The siblings are
fetched and read from their origin/main, whatever branch the clone is on.

Checked:
(1) icpp-pro and icpp-candid share the same version number
(2) icpp-pro's pyproject.toml pins icpp-candid at exactly that version
(3) the sibling repos pin icpp-pro at the current version:
    - icpp-demos/requirements.txt        icpp-pro>=X.Y.Z
    - llama_cpp_canister/requirements.txt icpp-pro==X.Y.Z
    - llama_cpp_canister/docker/docker-compose.yml (both the &icpp anchor and
      the image name literal)
(4) icpp-pro's icpp-binaryen pin matches icpp-binaryen's version. Note the
    asymmetry with icpp-candid: icpp-candid is always the SAME version as
    icpp-pro, whereas icpp-binaryen's major component IS the bundled Binaryen
    version (116), so it tracks its own version.py, not icpp-pro's.
(5) black / pylint / mypy pins are identical across icpp-pro (pyproject.toml),
    icpp-candid (pyproject.toml), icpp-demos (requirements.txt) and
    llama_cpp_canister (scripts/requirements.txt)

A failure during a release is informative, not fatal: the release guide bumps
icpp-pro/icpp-candid first, and this checker names every sibling file that
still needs the matching bump.

Usage:
    make check-sibling-pins
    python -m scripts.check_sibling_pins
"""

import re
import subprocess
import sys
from pathlib import Path
from typing import List, Tuple

import typer

ROOT_PATH = Path(__file__).parent.parent.resolve()
REPOS_PATH = ROOT_PATH.parent

VERSION_PY = ROOT_PATH / "src/icpp/version.py"
CANDID_VERSION_PY = ROOT_PATH / "icpp-candid/src/icpp_candid/version.py"
PYPROJECT = ROOT_PATH / "pyproject.toml"
CANDID_PYPROJECT = ROOT_PATH / "icpp-candid/pyproject.toml"

# In the siblings: (repo, file)
DEMOS_REQUIREMENTS = ("icpp-demos", "requirements.txt")
LLAMA_REQUIREMENTS = ("llama_cpp_canister", "requirements.txt")
LLAMA_SCRIPTS_REQUIREMENTS = ("llama_cpp_canister", "scripts/requirements.txt")
LLAMA_DOCKER_COMPOSE = ("llama_cpp_canister", "docker/docker-compose.yml")
BINARYEN_VERSION_PY = ("icpp-binaryen", "src/icpp_binaryen/version.py")

SIBLINGS = ["icpp-demos", "llama_cpp_canister", "icpp-binaryen"]
LINTERS = ["black", "pylint", "mypy"]


def git(repo: str, *args: str) -> str:
    """Runs git in a sibling clone and returns its output"""
    return subprocess.run(
        ["git", "-C", str(REPOS_PATH / repo), *args],
        check=True,
        capture_output=True,
        encoding="utf-8",
    ).stdout


def fetch_siblings(failures: List[str]) -> None:
    """Updates origin/main of every sibling; leaves its checkout alone"""
    for repo in SIBLINGS:
        try:
            git(repo, "fetch", "--quiet", "origin", "+main:refs/remotes/origin/main")
        except subprocess.CalledProcessError as e:
            failures.append(
                f"cannot fetch {REPOS_PATH / repo}, its pins may be out of date: "
                f"{e.stderr.strip()}"
            )


def find(text: str, source: str, pattern: str, failures: List[str]) -> str:
    """Returns the first regex group found in text, or "" after a failure."""
    match = re.search(pattern, text, flags=re.MULTILINE)
    if match is None:
        failures.append(f"pattern {pattern!r} not found in {source}")
        return ""
    return match.group(1)


def extract(path: Path, pattern: str, failures: List[str]) -> str:
    """Finds pattern in a file of the working tree"""
    try:
        text = path.read_text(encoding="utf-8")
    except OSError:
        failures.append(f"cannot read {path}")
        return ""
    return find(text, str(path), pattern, failures)


def extract_sibling(
    repo_file: Tuple[str, str], pattern: str, failures: List[str]
) -> str:
    """Finds pattern in a sibling's file, as it is on origin/main"""
    repo, file = repo_file
    source = f"{repo} origin/main:{file}"
    try:
        # The full ref: a local branch named origin/main can't be read instead
        text = git(repo, "show", f"refs/remotes/origin/main:{file}")
    except subprocess.CalledProcessError:
        failures.append(f"cannot read {source}")
        return ""
    return find(text, source, pattern, failures)


def check(label: str, expected: str, actual: str, failures: List[str]) -> None:
    """Records a failure when actual differs from expected (or is missing)."""
    if not actual or not expected:
        return  # extract() already recorded the failure
    if actual == expected:
        typer.echo(f"  ✅ {label}: {actual}")
    else:
        failures.append(f"{label}: expected {expected}, found {actual}")


def main() -> int:
    """Verifies every pin, reports all mismatches, exits non-zero on any."""
    failures: List[str] = []
    fetch_siblings(failures)

    version = extract(VERSION_PY, r'__version__ = "([^"]+)"', failures)
    typer.echo(f"icpp-pro version: {version}")

    check(
        "icpp-candid version.py",
        version,
        extract(CANDID_VERSION_PY, r'__version__ = "([^"]+)"', failures),
        failures,
    )
    check(
        "icpp-pro pyproject.toml icpp-candid pin",
        version,
        extract(PYPROJECT, r'"icpp-candid==([^"]+)"', failures),
        failures,
    )
    # icpp-binaryen is NOT version-locked to icpp-pro - its expected value is
    # its own version.py.
    binaryen_version = extract_sibling(
        BINARYEN_VERSION_PY, r'__version__ = "([^"]+)"', failures
    )
    check(
        "icpp-pro pyproject.toml icpp-binaryen pin",
        binaryen_version,
        extract(PYPROJECT, r'"icpp-binaryen==([^"]+)"', failures),
        failures,
    )

    check(
        "icpp-demos requirements.txt icpp-pro pin",
        version,
        extract_sibling(DEMOS_REQUIREMENTS, r"^icpp-pro>=([\w.]+)$", failures),
        failures,
    )
    check(
        "llama_cpp_canister requirements.txt icpp-pro pin",
        version,
        extract_sibling(LLAMA_REQUIREMENTS, r"^icpp-pro==([\w.]+)$", failures),
        failures,
    )
    check(
        "llama_cpp_canister docker-compose.yml &icpp anchor",
        version,
        extract_sibling(LLAMA_DOCKER_COMPOSE, r'icpp: &icpp "([^"]+)"', failures),
        failures,
    )
    check(
        "llama_cpp_canister docker-compose.yml image name",
        version,
        extract_sibling(
            LLAMA_DOCKER_COMPOSE,
            r'&base_name "llama-cpp-canister-build:icpp-([^"]+)"',
            failures,
        ),
        failures,
    )

    for tool in LINTERS:
        reference = extract(PYPROJECT, rf'"{tool}==([^"]+)"', failures)
        check(
            f"icpp-candid {tool} pin",
            reference,
            extract(CANDID_PYPROJECT, rf'"{tool}==([^"]+)"', failures),
            failures,
        )
        check(
            f"icpp-demos {tool} pin",
            reference,
            extract_sibling(DEMOS_REQUIREMENTS, rf"^{tool}==([\w.]+)$", failures),
            failures,
        )
        check(
            f"llama_cpp_canister {tool} pin",
            reference,
            extract_sibling(
                LLAMA_SCRIPTS_REQUIREMENTS, rf"^{tool}==([\w.]+)$", failures
            ),
            failures,
        )

    if failures:
        typer.echo("--")
        for failure in failures:
            typer.echo(f"  ❌ {failure}")
        typer.echo("❌ sibling pins are OUT OF SYNC")
        return 1

    typer.echo("✅ all sibling pins are in sync")
    return 0


if __name__ == "__main__":
    sys.exit(main())
