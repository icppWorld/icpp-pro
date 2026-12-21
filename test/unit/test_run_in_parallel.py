"""run_in_parallel must surface a failure, so a broken compile fails the build.

Regression: the parallel compile steps used a bare executor.map, which drops
a worker's exception unless its result is consumed. A C++ file that failed to
compile left `icpp build-wasm` exiting 0 with a wasm that lacked that file.

Also: --jobs / ICPP_JOBS caps how many files compile at the same time; without
them it is one per CPU.
"""

# pylint: disable=missing-function-docstring

import concurrent.futures
import os
import subprocess
import threading
from typing import Optional

import pytest
import typer
from typer.testing import CliRunner

from icpp.options_build import JobsOption
from icpp.run_shell_cmd import run_in_parallel


def test__raises_when_one_call_fails() -> None:
    """A single failing item fails the whole run, with its own error."""

    def compile_file(file: str) -> None:
        if file == "broken.cpp":
            raise subprocess.CalledProcessError(returncode=1, cmd=f"clang {file}")

    with pytest.raises(subprocess.CalledProcessError) as excinfo:
        run_in_parallel(compile_file, ["a.cpp", "broken.cpp", "b.cpp"])
    assert excinfo.value.cmd == "clang broken.cpp"


def test__runs_every_item_even_when_one_fails() -> None:
    """The other items still run; none are cut off by the failure."""
    done: list[str] = []
    lock = threading.Lock()

    def compile_file(file: str) -> None:
        if file == "broken.cpp":
            raise subprocess.CalledProcessError(returncode=1, cmd=file)
        with lock:
            done.append(file)

    with pytest.raises(subprocess.CalledProcessError):
        run_in_parallel(compile_file, ["a.cpp", "broken.cpp", "b.cpp"])
    assert sorted(done) == ["a.cpp", "b.cpp"]


def test__runs_at_most_jobs_calls_at_the_same_time() -> None:
    running = 0
    peak = 0
    lock = threading.Lock()
    # Each call waits for a second one: jobs=2 does run two at the same time
    pair = threading.Barrier(2, timeout=30)

    def compile_file(_file: str) -> None:
        nonlocal running, peak
        with lock:
            running += 1
            peak = max(peak, running)
        pair.wait()
        with lock:
            running -= 1

    run_in_parallel(compile_file, [f"{i}.cpp" for i in range(12)], jobs=2)
    assert peak == 2


@pytest.mark.parametrize(
    "jobs, cpus, expected",
    [
        (None, 6, 6),
        (None, 64, 64),
        (None, None, 1),  # the number of CPUs is unknown
        (3, 6, 3),
        (8, 6, 8),
    ],
)
def test__without_jobs_the_pool_has_one_thread_per_cpu(
    monkeypatch: pytest.MonkeyPatch,
    jobs: Optional[int],
    cpus: Optional[int],
    expected: int,
) -> None:
    sizes: list[Optional[int]] = []

    class Pool(concurrent.futures.ThreadPoolExecutor):
        """Records the size it is asked for."""

        def __init__(self, max_workers: Optional[int] = None) -> None:
            sizes.append(max_workers)
            super().__init__(max_workers)

    monkeypatch.setattr(concurrent.futures, "ThreadPoolExecutor", Pool)
    monkeypatch.setattr(os, "cpu_count", lambda: cpus)
    run_in_parallel(str, ["a.cpp"], jobs=jobs)
    assert sizes == [expected]


def jobs_probe() -> tuple[typer.Typer, list[Optional[int]]]:
    """A standalone app with the --jobs option, and the values it receives."""
    probe = typer.Typer()
    seen: list[Optional[int]] = []

    @probe.command()
    def build(jobs: JobsOption = None) -> None:
        seen.append(jobs)

    return probe, seen


@pytest.mark.parametrize(
    "env, args, expected",
    [
        (None, [], None),
        ("", [], None),
        ("3", [], 3),
        ("3", ["--jobs", "2"], 2),
        (None, ["-j", "1"], 1),
    ],
)
def test__the_jobs_option_wins_over_the_environment_variable(
    monkeypatch: pytest.MonkeyPatch,
    env: Optional[str],
    args: list[str],
    expected: Optional[int],
) -> None:
    monkeypatch.delenv("ICPP_JOBS", raising=False)
    if env is not None:
        monkeypatch.setenv("ICPP_JOBS", env)
    probe, seen = jobs_probe()
    assert CliRunner().invoke(probe, args).exit_code == 0
    assert seen == [expected]


@pytest.mark.parametrize("value", ["0", "-1", "two", "1.5"])
@pytest.mark.parametrize("source", ["option", "environment"])
def test__jobs_must_be_a_positive_whole_number(
    monkeypatch: pytest.MonkeyPatch, value: str, source: str
) -> None:
    monkeypatch.delenv("ICPP_JOBS", raising=False)
    args = []
    if source == "option":
        args = ["--jobs", value]
    else:
        monkeypatch.setenv("ICPP_JOBS", value)
    probe, seen = jobs_probe()
    assert CliRunner().invoke(probe, args).exit_code == 2
    assert not seen
