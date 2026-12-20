"""Handles 'icpp init'"""

import sys
import shutil
import typer
from icpp.__main__ import app
from icpp import config_default


@app.command()
def init() -> None:
    """Copies the greet project into a new subdirectory.

    See the Getting Started tutorial: https://icpp-pro.onicai.com/getting-started.html
    """
    icpp_init_path = config_default.ICPP_INIT_PATH
    local_init_path = config_default.LOCAL_INIT_PATH

    typer.echo("--")
    if local_init_path.exists():
        typer.echo(
            f"ERROR: Directory '{local_init_path}' already exists.\n"
            f"       Please remove it first."
        )
        sys.exit(1)

    # Not the AppleDouble files `._<name>` macOS writes on exFAT
    shutil.copytree(
        icpp_init_path, local_init_path, ignore=shutil.ignore_patterns("._*")
    )
    typer.echo("Successfully created the `greet` project.")
