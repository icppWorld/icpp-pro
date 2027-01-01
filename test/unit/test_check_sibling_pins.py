"""check_sibling_pins reads each sibling's pins from its origin/main.

Regression: it read the files of the checkout, so a clone that was on another
branch, or not pulled, gave the pins of that branch.
"""

# pylint: disable=missing-function-docstring

import subprocess
from pathlib import Path
from typing import List

import pytest

from scripts import check_sibling_pins

REQUIREMENTS = "requirements.txt"
PIN = r"^icpp-pro>=([\w.]+)$"


def git(repo: Path, *args: str) -> None:
    config = ["-c", "user.name=test", "-c", "user.email=test@example.com"]
    config += ["-c", "commit.gpgsign=false"]
    subprocess.run(["git", "-C", str(repo), *config, *args], check=True)


def commit_pin(repo: Path, version: str) -> None:
    (repo / REQUIREMENTS).write_text(f"icpp-pro>={version}\n", encoding="utf-8")
    git(repo, "add", REQUIREMENTS)
    git(repo, "commit", "--quiet", "-m", version)


@pytest.fixture(name="origin")
def fixture_origin(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    """The remote of the clone tmp_path/repos/icpp-demos, both at pin 1.0.0"""
    origin = tmp_path / "origin"
    origin.mkdir()
    git(origin, "init", "--quiet")
    git(origin, "checkout", "--quiet", "-b", "main")
    commit_pin(origin, "1.0.0")
    repos = tmp_path / "repos"
    repos.mkdir()
    git(repos, "clone", "--quiet", str(origin), "icpp-demos")
    monkeypatch.setattr(check_sibling_pins, "REPOS_PATH", repos)
    monkeypatch.setattr(check_sibling_pins, "SIBLINGS", ["icpp-demos"])
    return origin


def test_reads_origin_main_not_the_checkout(origin: Path) -> None:
    clone = check_sibling_pins.REPOS_PATH / "icpp-demos"
    git(clone, "checkout", "--quiet", "-b", "feature/x")
    commit_pin(clone, "9.9.9")
    commit_pin(origin, "2.0.0")  # merged after the clone's last fetch

    failures: List[str] = []
    check_sibling_pins.fetch_siblings(failures)
    pin = check_sibling_pins.extract_sibling(
        ("icpp-demos", REQUIREMENTS), PIN, failures
    )

    assert (pin, failures) == ("2.0.0", [])
    # The clone's own branch and files are left alone
    assert (clone / REQUIREMENTS).read_text(encoding="utf-8") == "icpp-pro>=9.9.9\n"


@pytest.mark.usefixtures("origin")
def test_reads_the_remote_branch_not_a_local_one() -> None:
    # git takes refs/heads/origin/main for origin/main before the remote's
    clone = check_sibling_pins.REPOS_PATH / "icpp-demos"
    git(clone, "checkout", "--quiet", "-b", "origin/main")
    commit_pin(clone, "9.9.9")

    failures: List[str] = []
    check_sibling_pins.fetch_siblings(failures)
    pin = check_sibling_pins.extract_sibling(
        ("icpp-demos", REQUIREMENTS), PIN, failures
    )
    assert (pin, failures) == ("1.0.0", [])


def test_a_failed_fetch_is_a_failure(origin: Path) -> None:
    origin.rename(origin.with_name("gone"))
    failures: List[str] = []
    check_sibling_pins.fetch_siblings(failures)
    assert len(failures) == 1
    assert "cannot fetch" in failures[0]


@pytest.mark.usefixtures("origin")
def test_a_missing_file_or_clone_is_a_failure() -> None:
    failures: List[str] = []
    for repo_file in (("icpp-demos", "none.txt"), ("no-such-clone", REQUIREMENTS)):
        assert check_sibling_pins.extract_sibling(repo_file, PIN, failures) == ""
    assert failures == [
        "cannot read icpp-demos origin/main:none.txt",
        "cannot read no-such-clone origin/main:requirements.txt",
    ]
