"""run_in_parallel must surface a failure, so a broken compile fails the build.

Regression: the parallel compile steps used a bare executor.map, which drops
a worker's exception unless its result is consumed. A C++ file that failed to
compile left `icpp build-wasm` exiting 0 with a wasm that lacked that file.

Also: --jobs / ICPP_JOBS caps how many files compile at the same time; without
them it is one per CPU that the process may use, also in a container.
"""

# pylint: disable=missing-function-docstring

import concurrent.futures
import os
import subprocess
import threading
from pathlib import Path
from typing import Optional

import pytest
import typer
from typer.testing import CliRunner

from icpp.options_build import JobsOption
from icpp import run_shell_cmd
from icpp.run_shell_cmd import run_in_parallel, usable_cpu_count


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
        (3, 6, 3),
        (8, 6, 8),
    ],
)
def test__without_jobs_the_pool_has_one_thread_per_cpu(
    monkeypatch: pytest.MonkeyPatch,
    jobs: Optional[int],
    cpus: int,
    expected: int,
) -> None:
    sizes: list[Optional[int]] = []

    class Pool(concurrent.futures.ThreadPoolExecutor):
        """Records the size it is asked for."""

        def __init__(self, max_workers: Optional[int] = None) -> None:
            sizes.append(max_workers)
            super().__init__(max_workers)

    monkeypatch.setattr(concurrent.futures, "ThreadPoolExecutor", Pool)
    monkeypatch.setattr(run_shell_cmd, "usable_cpu_count", lambda: cpus)
    run_in_parallel(str, ["a.cpp"], jobs=jobs)
    assert sizes == [expected]


@pytest.mark.parametrize(
    "cpu_max, expected",
    [
        (None, 8),  # not in a container, or cgroup v1
        ("max 100000", 8),  # a container without a quota
        ("200000 100000", 2),  # docker run --cpus 2
        ("150000 100000", 2),  # --cpus 1.5
        ("50000 100000", 1),  # --cpus 0.5
        ("3200000 100000", 8),  # a quota above the CPUs it may run on
    ],
)
def test__a_container_quota_limits_the_cpus(
    monkeypatch: pytest.MonkeyPatch,
    tmp_path: Path,
    cpu_max: Optional[str],
    expected: int,
) -> None:
    path = tmp_path / "cpu.max"
    if cpu_max is not None:
        path.write_text(f"{cpu_max}\n", encoding="utf-8")
    monkeypatch.setattr(run_shell_cmd, "CGROUP_CPU_MAX", path)
    monkeypatch.setattr(os, "process_cpu_count", lambda: 8, raising=False)
    assert usable_cpu_count() == expected


def test__a_cpuset_limits_the_cpus(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path
) -> None:
    # Python 3.11 and 3.12 on Linux, in `docker run --cpuset-cpus 0,1,5`
    monkeypatch.setattr(run_shell_cmd, "CGROUP_CPU_MAX", tmp_path / "none")
    monkeypatch.delattr(os, "process_cpu_count", raising=False)
    monkeypatch.setattr(os, "sched_getaffinity", lambda _: {0, 1, 5}, raising=False)
    monkeypatch.setattr(os, "cpu_count", lambda: 64)
    assert usable_cpu_count() == 3


@pytest.mark.parametrize("name", ["process_cpu_count", "sched_getaffinity"])
def test__a_blocked_affinity_call_falls_back_to_all_cpus(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path, name: str
) -> None:
    # A sandbox can refuse the system call: process_cpu_count makes it on Python
    # 3.13 and later, sched_getaffinity on 3.11 and 3.12
    def blocked(*_args: object) -> None:
        raise PermissionError(1, "Operation not permitted")

    monkeypatch.setattr(run_shell_cmd, "CGROUP_CPU_MAX", tmp_path / "none")
    monkeypatch.delattr(os, "process_cpu_count", raising=False)
    monkeypatch.setattr(os, name, blocked, raising=False)
    monkeypatch.setattr(os, "cpu_count", lambda: 6)
    assert usable_cpu_count() == 6


def test__an_unknown_number_of_cpus_is_one(
    monkeypatch: pytest.MonkeyPatch, tmp_path: Path
) -> None:
    monkeypatch.setattr(run_shell_cmd, "CGROUP_CPU_MAX", tmp_path / "none")
    monkeypatch.setattr(os, "process_cpu_count", lambda: None, raising=False)
    assert usable_cpu_count() == 1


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
