"""ic_async.h and ic_api.h include each other: each compiles on its own, and both
in either order.

Regression: a file whose first include was ic_async.h did not compile."""

# pylint: disable=missing-function-docstring

import shlex
import shutil
import subprocess
from pathlib import Path
from typing import List

import pytest

from icpp import config_default

NATIVE = [
    config_default.NATIVE_CPP,
    *shlex.split(config_default.NATIVE_CPP_REQUIRED_FLAGS),
]
WASM = [
    str(config_default.WASM_CPP),
    *shlex.split(config_default.WASM_CPP_REQUIRED_FLAGS),
    *shlex.split(config_default.WASM_CPPFLAGS),
]


@pytest.mark.parametrize(
    "includes",
    [
        ["ic_async.h"],
        ["ic_api.h"],
        ["ic_async.h", "ic_api.h"],
        ["ic_api.h", "ic_async.h"],
        ["ic_async.h", "ic_async.h"],
    ],
    ids="+".join,
)
@pytest.mark.parametrize("compiler", [NATIVE, WASM], ids=["native", "wasm"])
def test__compiles(tmp_path: Path, compiler: List[str], includes: List[str]) -> None:
    if shutil.which(compiler[0]) is None:
        pytest.skip(f"{compiler[0]} is not installed")
    source = tmp_path / "my_task.cpp"
    source.write_text(
        "".join(f'#include "{name}"\n' for name in includes)
        + "IC_Task<uint32_t> answer() { co_return 42; }\n"
        'void stop() { IC_API::trap("stop"); }\n',
        encoding="utf-8",
    )
    result = subprocess.run(
        [*compiler, "-fsyntax-only", str(source)],
        capture_output=True,
        text=True,
        check=False,
    )
    assert result.returncode == 0, result.stderr
