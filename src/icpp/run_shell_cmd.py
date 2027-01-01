"""Utility to run 'cmd' from python as a subprocess"""

import concurrent.futures
import math
import os
import subprocess
import re
import time
from pathlib import Path
from typing import Callable, Iterable, Optional, TypeVar, Union

T = TypeVar("T")

# The first pause before retrying a failed command; it doubles every attempt.
RETRY_PAUSE_SECONDS = 5

# The CPU quota of a container (cgroup v2): "<quota> <period>", or "max <period>"
CGROUP_CPU_MAX = Path("/sys/fs/cgroup/cpu.max")


def escape_ansi(line: Optional[str]) -> Optional[str]:
    """Removes ansi escape characters that come back from the terminal"""
    if line is None:
        return None

    ansi_regex = (
        r"\x1b("
        r"(\[[\d;]*m)|"
        r"(\[\??\d+[hl])|"
        r"([=<>a-kzNM78])|"
        r"([\(\)][a-b0-2])|"
        r"(\[\d{0,2}[ma-dgkjqi])|"
        r"(\[\d+;\d+[hfy]?)|"
        r"(\[;?[hf])|"
        r"(#[3-68])|"
        r"([01356]n)|"
        r"(O[mlnp-z]?)|"
        r"(/Z)|"
        r"(\d+)|"
        r"(\[\?\d;\d0c)|"
        r"(\d;\dR))"
    )
    ansi_escape = re.compile(ansi_regex, flags=re.IGNORECASE)
    return ansi_escape.sub("", line)


def run_shell_cmd_with_log(
    log_file: Path,
    mode: str,
    cmd: str,
    cwd: Optional[Path] = None,
    timeout_seconds: Optional[int] = None,
    retries: int = 0,
) -> None:
    """Opens a log file with mode ["w"/"a"],runs the command; writes/appends output

    With retries > 0, a failed command is run again after a growing pause, for
    commands that can hit a transient network error. Each failure is logged.
    """
    with open(log_file, mode, encoding="utf-8") as file:
        for attempt in range(retries + 1):
            file.write("\n$ ")
            file.write(cmd)
            file.write("\n")
            try:
                cmd_output = run_shell_cmd(
                    cmd, capture_output=True, cwd=cwd, timeout_seconds=timeout_seconds
                )
            except subprocess.CalledProcessError as e:
                file.write(str(e.output))
                file.write("\n")
                if attempt == retries:
                    raise
                file.flush()
                time.sleep(RETRY_PAUSE_SECONDS * 2**attempt)
                continue
            file.write(cmd_output)
            file.write("\n")
            return


def timeout_output(e: subprocess.TimeoutExpired, max_chars: int = 132) -> str:
    """The start of what a command printed before it timed out. subprocess gives
    raw bytes, which may stop inside a UTF-8 character."""
    raw = e.output
    if isinstance(raw, bytes):
        raw = raw.decode("utf-8", errors="replace")
    # First an escape code the timeout cut off before its final byte, which
    # escape_ansi would only half remove
    raw = re.sub(r"\x1b(\[[\x20-\x3f]*|[\x20-\x2f]*)$", "", raw or "")
    output: str = escape_ansi(raw) or ""
    if len(output) > max_chars:
        return output[:max_chars] + "..."
    return output


def run_shell_cmd(
    cmd: Union[Path, str],
    capture_output: bool = False,
    print_captured_output: bool = False,
    cwd: Optional[Path] = None,
    timeout_seconds: Optional[int] = None,
    raise_on_timeout: bool = False,
) -> str:
    """Runs 'cmd' with following behavior, so we can
    use it in our sequential CI/CD pipeline:

    Example usage:
        import sys
        import subprocess
        cmd = "...some command..."
        try:
            run_shell_cmd(cmd)
        except subprocess.CalledProcessError as e:
            sys.exit(e.returncode)
        except Exception as e:
            typer.echo("ERROR: -----") # optional explanation
            sys.exit(1)

    Parameters:
        capture_output:
            False (default) - Returns ""
            True            - Returns captured stdout+stderr
                              Blocks! Cannot be used to start a background process

        print_captured_output:
            Only used when capture_output=True
            False (default) - Does NOT print output if all runs ok
                              If an error occurs, it will print it
            True            - Prints output while running

        raise_on_timeout:
            Only used when capture_output=True and print_captured_output=False
            False (default) - On a timeout, prints and returns an "ERROR: ..." text
            True            - On a timeout, raises subprocess.TimeoutExpired

    Explanation:
        - Runs `cmd` as a shell command, as if run from the command line
        - Runs from the current folder
          (You can specify an alternative folder with 'cwd=...' argument)
        - Prints the combined stdout & stderr, while it is running

        - If no error occurs:
          - if capture_output=True, returns the captured combination of stdout & stderr
          - else, returns ""
        - If an error occurs:
          - Throws a subprocess.CalledProcessError as e:
            return e.returncode
    """
    shell = True
    if cwd is None:
        cwd = Path(".")

    if timeout_seconds is None:
        timeout_seconds = 30

    capture_stdout = ""

    if capture_output is False:
        subprocess.run(cmd, shell=True, check=True, text=True, cwd=cwd)
    else:
        # These will block & cannot be used to start a background process from make.
        if print_captured_output is False:
            try:
                # This will capture_output and:
                # - return it if there is no error
                # - includes it in a possibly raised error
                p_1 = subprocess.run(
                    cmd,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    shell=shell,
                    check=False,
                    text=True,
                    cwd=cwd,
                    timeout=timeout_seconds,
                )
                if p_1.returncode != 0:
                    output = (
                        f"Command '{cmd}' failed:\n " f"{escape_ansi(p_1.stdout)}\n\n"
                    )
                    # print(output)

                    raise subprocess.CalledProcessError(
                        returncode=p_1.returncode,
                        cmd=p_1.args,
                        output=output,
                        stderr=escape_ansi(p_1.stderr),
                    )
                capture_stdout += p_1.stdout
            except subprocess.TimeoutExpired as e:
                if raise_on_timeout:
                    raise
                capture_stdout = (
                    f"ERROR: Command '{e.cmd}' timed out after {e.timeout} seconds, "
                    f"with stdout: "
                )

                capture_stdout += timeout_output(e)

                print(capture_stdout)
        else:
            # This prints output while running, and we capture it as well & return it
            # https://stackoverflow.com/a/28319191/5480536
            with subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                shell=shell,
                bufsize=1,
                universal_newlines=True,
                cwd=cwd,
            ) as p_2:
                if p_2.stdout is not None:
                    for line in p_2.stdout:
                        print(line, end="")
                        capture_stdout += line
            if p_2.returncode != 0:
                raise subprocess.CalledProcessError(
                    returncode=p_2.returncode,
                    cmd=p_2.args,
                    output=escape_ansi(p_2.stdout),  # type: ignore
                    stderr=escape_ansi(p_2.stderr),  # type: ignore
                )
    return capture_stdout


def _affinity_cpu_count() -> int:
    """The CPUs this process may run on, which a cpuset can limit."""
    try:
        if hasattr(os, "process_cpu_count"):  # Python 3.13 and later
            return os.process_cpu_count() or 1
        if hasattr(os, "sched_getaffinity"):  # Linux
            return len(os.sched_getaffinity(0))
    except OSError:  # a sandbox that blocks the system call
        pass
    return os.cpu_count() or 1


def _cgroup_cpu_quota() -> Optional[int]:
    """The CPU quota of a container, as `docker run --cpus` sets it, rounded up
    to whole CPUs. None without a quota, with cgroup v1, and in a container that
    shares the host's cgroup namespace."""
    try:
        quota, period = CGROUP_CPU_MAX.read_text(encoding="utf-8").split()
        return max(1, math.ceil(int(quota) / int(period)))
    except (OSError, ValueError, ZeroDivisionError):  # no file, or "max 100000"
        return None


def usable_cpu_count() -> int:
    """How many CPUs this process may use: in a container, often fewer than the
    machine has."""
    cpus = _affinity_cpu_count()
    quota = _cgroup_cpu_quota()
    return cpus if quota is None else min(cpus, quota)


def run_in_parallel(
    func: Callable[[T], object], items: Iterable[T], jobs: Optional[int] = None
) -> None:
    """Calls func on every item in parallel threads; re-raises the first failure.

    Every call runs to completion before this returns or raises.
    At most `jobs` calls run at the same time; None is one per CPU that this
    process may use, because a compile keeps a CPU busy.
    """
    max_workers = jobs or usable_cpu_count()
    with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as executor:
        # Consuming the results is what surfaces a worker's exception;
        # executor.map alone would silently drop it.
        list(executor.map(func, items))
