"""Handles 'icpp build-wasm'"""

# pylint: disable = too-many-statements
import sys
import os
from pathlib import Path
import subprocess
import shlex
import shutil
from typing import Annotated
import typer

from icpp import __version__
from icpp.__main__ import app

from icpp import config_default, library_stamp
from icpp.icpp_pro_message import icpp_pro_message
from icpp.run_shell_cmd import run_in_parallel, run_shell_cmd
from icpp.utils import delete_build_folder, refuse_symlinked_folder

from icpp.decorators import requires_wasi_sdk, requires_rust, requires_native_compiler
from icpp.options_build import (
    CandidLibraryDirOption,
    JobsOption,
    config_callback,
    to_compile_callback,
    option_to_compile_values_string,
    generate_bindings_callback,
    option_generate_bindings_values_string,
)
from icpp.commands_build_library import build_library
from icpp.call_function_from_name import call_function
from icpp.fix_globals_step import FixGlobalsError, run_fix_globals_limit
from icpp.wasm_exports import (
    WasmExportsError,
    check_duplicate_exports,
    check_export_limit,
)

# options are: "none", "multi-threading"
CONCURRENCY = "multi-threading"


@app.command()
@requires_native_compiler()
@requires_rust()
@requires_wasi_sdk()
def build_wasm(
    config: Annotated[
        str,
        typer.Option(
            help="Name of configuration toml file.",
            callback=config_callback,
        ),
    ] = "icpp.toml",
    to_compile: Annotated[
        str,
        typer.Option(
            help=f"Files to compile {option_to_compile_values_string}.",
            callback=to_compile_callback,
        ),
    ] = "all",
    generate_bindings: Annotated[
        str,
        typer.Option(
            help=(
                f"Generate Javascript bindings "
                f"{option_generate_bindings_values_string}."
            ),
            callback=generate_bindings_callback,
        ),
    ] = "yes",
    candid_library_dir: CandidLibraryDirOption = None,
    jobs: JobsOption = None,
) -> None:
    """Builds the wasm."""

    config_default.ICPP_TOML_PATH = Path(config)
    from icpp import icpp_toml  # pylint: disable = import-outside-toplevel

    # Also when it is not deleted: the build writes into it. Checked before the
    # libraries are built, so a refused build leaves them as they were
    build_path = icpp_toml.icpp_toml_path.parent / "build"
    refuse_symlinked_folder(build_path)

    # ----------------------------------------------------------------------
    # First build the libraries. mine-no-lib reuses them only when this icpp
    # version built all of them: after an upgrade they hold the old code
    if to_compile != "mine-no-lib" or library_stamp.must_rebuild(
        icpp_toml.icpp_toml_path.parent / "build-library",
        icpp_toml.libraries,
        config_default.WASM_AR_EXT,
    ):
        build_library(config, candid_library_dir=candid_library_dir, jobs=jobs)

    # ----------------------------------------------------------------------
    typer.echo("----------------------------")
    typer.echo("Building the wasm...")

    # ----------------------------------------------------------------------
    typer.echo(f"Build folder: {build_path.resolve()}")

    if to_compile == "all":
        if build_path.exists():
            typer.echo(f"Deleting the folder: {build_path}")
            delete_build_folder(build_path)

    if not build_path.exists():
        build_path.mkdir()

    # ----------------------------------------------------------------------
    # copy did into build folder
    did_path = icpp_toml.build_wasm["did_path"]
    typer.echo("--")
    if not did_path.exists():
        typer.echo(
            f"ERROR: Cannot find the `did_path` '{did_path}' \n"
            f"       Please update your icpp.toml"
        )
        sys.exit(1)

    typer.echo("Copying your Candid file to the build folder...")
    shutil.copy(did_path, build_path)
    # ----------------------------------------------------------------------

    cpp_files = icpp_toml.build_wasm["cpp_files"]
    cpp_files_list = icpp_toml.build_wasm["cpp_files_list"]
    cpp_include_flags = icpp_toml.build_wasm["cpp_include_flags"]
    cpp_compile_flags_s = icpp_toml.build_wasm["cpp_compile_flags_s"]
    cpp_link_flags_s = icpp_toml.build_wasm["cpp_link_flags_s"]

    c_files = icpp_toml.build_wasm["c_files"]
    c_files_list = icpp_toml.build_wasm["c_files_list"]
    c_include_flags = icpp_toml.build_wasm["c_include_flags"]
    c_compile_flags_s = icpp_toml.build_wasm["c_compile_flags_s"]

    cpp_compile_flags_defaults_s = config_default.WASM_CPPFLAGS
    cpp_link_flags_defaults_s = config_default.WASM_LDFLAGS
    c_compile_flags_defaults_s = config_default.WASM_CFLAGS

    if icpp_toml.build_wasm["overwrite_default_CPPFLAGS"]:
        cpp_compile_flags_defaults_s = icpp_toml.build_wasm[
            "cpp_compile_flags_defaults_s"
        ]
    if icpp_toml.build_wasm["overwrite_default_LDFLAGS"]:
        cpp_link_flags_defaults_s = icpp_toml.build_wasm["cpp_link_flags_defaults_s"]
    if icpp_toml.build_wasm["overwrite_default_CFLAGS"]:
        c_compile_flags_defaults_s = icpp_toml.build_wasm["c_compile_flags_defaults_s"]

    wasm_flags_s = icpp_toml.build_wasm["wasm_flags_s"]

    def cpp_compile_cmd_default() -> str:
        cmd = (
            f"{shlex.quote(str(config_default.WASM_CPP))} "
            f"{config_default.WASM_CPP_REQUIRED_FLAGS} "
            f"{cpp_compile_flags_defaults_s} "
            f"{wasm_flags_s}"
        )
        return cmd

    def c_compile_cmd_default() -> str:
        cmd = (
            f"{shlex.quote(str(config_default.WASM_C))} "
            f"{config_default.WASM_C_REQUIRED_FLAGS} "
            f"{c_compile_flags_defaults_s} "
            f"{wasm_flags_s}"
        )
        return cmd

    def cpp_compile_cmd_mine() -> str:
        cmd = (
            f"{cpp_compile_cmd_default()} "
            f"{cpp_include_flags} "
            f"{cpp_compile_flags_s} "
        )
        return cmd

    def c_compile_cmd_mine() -> str:
        cmd = f"{c_compile_cmd_default()} {c_include_flags} {c_compile_flags_s} "
        return cmd

    def cpp_compile_file_mine(file: str) -> None:
        # ensure unique *.o names, even if file has same name in a subdirectory
        # pylint: disable=no-member
        output_file = (
            f"{file}".replace(f"{os.getcwd()}", "").replace("/", "_").replace("\\", "_")
        )
        cmd = (
            f"{cpp_compile_cmd_mine()} -c {shlex.quote(file)} "
            f"-o {shlex.quote(output_file + '.o')}"
        )
        typer.echo(file)
        run_shell_cmd(cmd, cwd=build_path)

    def c_compile_file_mine(file: str) -> None:
        # ensure unique *.o names, even if file has same name in a
        # pylint: disable=no-member
        output_file = (
            f"{file}".replace(f"{os.getcwd()}", "").replace("/", "_").replace("\\", "_")
        )
        cmd = (
            f"{c_compile_cmd_mine()} -c {shlex.quote(file)} "
            f"-o {shlex.quote(output_file + '.o')}"
        )
        typer.echo(file)
        run_shell_cmd(cmd, cwd=build_path)

    try:
        # ----------------------------------------------------------------------
        # The chunk size of the file system, read by ic_wasi_polyfill.h. In its
        # own file, compiled in every build, so no library holds an old value
        chunk_size_file = "icpp_generated_stable_fs_chunk_size.c"
        (build_path / chunk_size_file).write_text(
            "#include <stdint.h>\n"
            "const uint32_t icpp_stable_fs_chunk_size = "
            f"{icpp_toml.build_wasm['stable_fs_chunk_size']};\n",
            encoding="utf-8",
        )
        typer.echo("--")
        typer.echo(
            f"stable_fs_chunk_size: {icpp_toml.build_wasm['stable_fs_chunk_size']}"
            " (0: the size the file system has)"
        )
        run_shell_cmd(
            f"{c_compile_cmd_default()} -c {chunk_size_file} "
            "-o icpp_generated_stable_fs_chunk_size.o",
            cwd=build_path,
        )

        # ----------------------------------------------------------------------
        # compile 'mine' C++ files, if we have any
        if len(cpp_files.strip()) > 0:
            if CONCURRENCY == "multi-threading":
                typer.echo("--")
                typer.echo("Compiling your C++ files:")
                typer.echo(f"Compile command: {cpp_compile_cmd_mine()}")
                run_in_parallel(cpp_compile_file_mine, cpp_files_list, jobs=jobs)
            else:
                cmd = f"{cpp_compile_cmd_mine()} -c {cpp_files}"

                typer.echo("--")
                typer.echo("Compiling your C++ files with command:")
                typer.echo(cmd)
                run_shell_cmd(cmd, cwd=build_path)

        # ----------------------------------------------------------------------
        # compile 'mine' C files, if we have any
        if len(c_files.strip()) > 0:
            if CONCURRENCY == "multi-threading":
                typer.echo("--")
                typer.echo("Compiling your C files:")
                typer.echo(f"Compile command: {c_compile_cmd_mine()}")
                run_in_parallel(c_compile_file_mine, c_files_list, jobs=jobs)
            else:
                cmd = f"{c_compile_cmd_mine()} -c {c_files}"

                typer.echo("--")
                typer.echo("Compiling your C files with command:")
                typer.echo(cmd)
                run_shell_cmd(cmd, cwd=build_path)

        # ----------------------------------------------------------------------
        # link it into a wasi compatible wasm

        cmd = (
            f"{shlex.quote(str(config_default.WASM_CPP))} "
            f"{config_default.WASM_CPP_REQUIRED_FLAGS} "
            f"{config_default.WASM_LD_REQUIRED_FLAGS} "
            f"{cpp_link_flags_defaults_s} "
            f"{cpp_link_flags_s} "
            f"*.o "
        )

        # The rust system libraries
        cmd += f"{shlex.quote(str(config_default.IC_WASI_POLYFILL))} "

        # The project libraries
        for library in icpp_toml.libraries:
            full_lib_name = f"{library['lib_name']}{config_default.WASM_AR_EXT}"
            full_lib_path = (
                icpp_toml.icpp_toml_path.parent
                / "build-library"
                / library["lib_name"]
                / full_lib_name
            ).resolve()
            cmd += f"{shlex.quote(str(full_lib_path))} "

        cmd += f"-o {icpp_toml.build_wasm['canister']}_wasi.wasm "

        typer.echo("--")
        typer.echo("Building a wasi compatible wasm with command:")
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # Before wasi2ic, which fails on a name that is exported twice
        check_duplicate_exports(
            build_path / f"{icpp_toml.build_wasm['canister']}_wasi.wasm"
        )

        # ----------------------------------------------------------------------
        # converting it into an IC compatible wasm using wasi2ic

        cmd = (
            f"{shlex.quote(str(config_default.WASI2IC))} "
            f"{icpp_toml.build_wasm['canister']}_wasi.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm "
        )
        typer.echo("--")
        typer.echo("Converting into an IC compatible wasm with command:")
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ----------------------------------------------------------------------
        # Built-in globals-limit fix (IC0505).
        #
        # Runs AFTER wasi2ic, because that is the artifact whose globals count,
        # and BEFORE the user's post_wasm_function, so a project doing custom
        # passes receives an already-valid wasm as its input. That ordering is
        # a documented contract - do not reorder these two blocks.

        if icpp_toml.build_wasm["fix_globals_limit"]:
            wasm_path = (
                build_path / f"{icpp_toml.build_wasm['canister']}.wasm"
            ).resolve()
            typer.echo("--")
            typer.echo("Applying the built-in globals-limit fix (IC0505):")
            report = run_fix_globals_limit(wasm_path)
            typer.echo(report.summary())

        # ----------------------------------------------------------------------
        # Call optional user provided function

        post_wasm_function = icpp_toml.build_wasm["post_wasm_function"]
        if post_wasm_function is not None and post_wasm_function.strip() != "":
            typer.echo("--")
            typer.echo(f"Calling post_wasm_function: {post_wasm_function}")

            call_function(post_wasm_function)

        # ----------------------------------------------------------------------
        # add custom sections:
        # https://forum.dfinity.org/t/rfc-canister-metadata-standard/16280/25?u=icpp

        # icp:public candid:service ...the candid file...
        # icp:private icpp:compiler ...version number...

        typer.echo("--")
        typer.echo("Adding custom sections to the wasm file...")

        # ---
        section = shlex.quote("icp:public candid:service=" + str(did_path))
        cmd = (
            f"{shlex.quote(str(config_default.LLVM_OBJCOPY))} "
            f"--add-section={section} "
            f"{icpp_toml.build_wasm['canister']}.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm"
        )
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ---
        file_path = build_path / "custom_section_cdk_name.txt"
        with open(file_path, "w", encoding="utf-8") as file:
            file.write("icpp-pro")
        section = shlex.quote("icp:public cdk:name=" + str(file_path.resolve()))
        cmd = (
            f"{shlex.quote(str(config_default.LLVM_OBJCOPY))} "
            f"--add-section={section} "
            f"{icpp_toml.build_wasm['canister']}.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm"
        )
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ---
        file_path = build_path / "custom_section_cdk_languages.txt"
        with open(file_path, "w", encoding="utf-8") as file:
            file.write("c++")
        section = shlex.quote("icp:public cdk:languages=" + str(file_path.resolve()))
        cmd = (
            f"{shlex.quote(str(config_default.LLVM_OBJCOPY))} "
            f"--add-section={section} "
            f"{icpp_toml.build_wasm['canister']}.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm"
        )
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ---
        file_path = build_path / "custom_section_version.txt"
        with open(file_path, "w", encoding="utf-8") as file:
            file.write(__version__)
        section = shlex.quote("icp:private icpp:compiler=" + str(file_path.resolve()))
        cmd = (
            f"{shlex.quote(str(config_default.LLVM_OBJCOPY))} "
            f"--add-section={section} "
            f"{icpp_toml.build_wasm['canister']}.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm"
        )
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ---
        # The wasm metadata section that declares the tech stack is named
        # `dfx` by the canister metadata standard. Despite the name it is not
        # tied to the dfx tool - it is what the IC dashboard reads - so this
        # stays as is now that we build with icp-cli.
        # https://internetcomputer.org/docs/building-apps/developer-tools/dfx-json#tech-stack
        file_path = build_path / "custom_section_dfx.txt"
        with open(file_path, "w", encoding="utf-8") as file:
            file.write(
                '{ "tech_stack": { "language": {"c++": {} }, "cdk": {"icpp-pro": {} } } }'  # pylint: disable=line-too-long
            )
        section = shlex.quote("icp:public dfx=" + str(file_path.resolve()))
        cmd = (
            f"{shlex.quote(str(config_default.LLVM_OBJCOPY))} "
            f"--add-section={section} "
            f"{icpp_toml.build_wasm['canister']}.wasm "
            f"{icpp_toml.build_wasm['canister']}.wasm"
        )
        typer.echo(cmd)
        run_shell_cmd(cmd, cwd=build_path)

        # ----------------------------------------------------------------------
        # The IC refuses a wasm with more than 1100 exports. Checked last, on
        # the wasm that gets deployed, also after a post_wasm_function
        typer.echo("--")
        typer.echo(
            check_export_limit(build_path / f"{icpp_toml.build_wasm['canister']}.wasm")
        )

    except (FixGlobalsError, WasmExportsError) as e:
        typer.echo(f"ERROR: {e}")
        sys.exit(1)
    except subprocess.CalledProcessError as e:
        sys.exit(e.returncode)
    except Exception as e:  # pylint: disable=broad-except
        typer.echo(
            f"ERROR: something went wrong in module 'commands_build_wasm.py' \n "
            f"Exception is: \n{e}"
        )
        sys.exit(1)

    # ----------------------------------------------------------------------
    typer.echo("--")
    typer.echo("All done building the canister Wasm module:")
    typer.echo(f"{build_path.resolve()}/{icpp_toml.build_wasm['canister']}.wasm")
    try:
        typer.echo("✔️")
    except UnicodeEncodeError:
        typer.echo(" ")

    # ----------------------------------------------------------------------
    typer.echo("--")
    if generate_bindings.lower() == "no":
        typer.echo("Skipping generation of Javascript bindings from your .did file.")
    else:
        generate_javascript_bindings(
            did_path=did_path,
            canister=icpp_toml.build_wasm["canister"],
            declarations_path=icpp_toml.icpp_toml_path.parent / "src/declarations",
        )

    # ----------------------------------------------------------------------
    typer.echo("-----")

    typer.echo(icpp_pro_message())
    # ----------------------------------------------------------------------
    typer.echo("-----")


def generate_javascript_bindings(
    did_path: Path,
    canister: str,
    declarations_path: Path,
) -> None:
    """Writes the Javascript & Typescript bindings for a .did file.

    This used to be done with `dfx generate`. icp-cli, the successor of the
    deprecated dfx, has no equivalent command, so we call `didc` - the same
    Candid code generator dfx used under the hood - directly.
    """
    typer.echo("Generating Javascript bindings from your .did file:")

    if shutil.which("didc") is None:
        typer.echo(
            "Skipped: install `didc` from https://github.com/dfinity/candid/releases,\n"
            "         or pass `--generate-bindings no` to silence this."
        )
        return

    out_path = declarations_path / canister
    typer.echo(f"{out_path.resolve()}")

    # A write through a symlink would land outside the project: check every
    # path below the project folder, from its src folder down
    out_files = [out_path / f"{canister}.{s}" for s in ("did", "did.js", "did.d.ts")]
    for path in [declarations_path.parent, declarations_path, out_path, *out_files]:
        if path.is_symlink():
            typer.echo(
                f"ERROR: {path} is a symlink.\n"
                f"       Remove it, so icpp can write the bindings in the project."
            )
            sys.exit(1)

    try:
        out_path.mkdir(parents=True, exist_ok=True)
        # copyfile, not copy: copy writes into a directory at that path, and
        # through a symlink in it. copymode keeps the permissions, as copy did
        shutil.copyfile(did_path, out_files[0])
        shutil.copymode(did_path, out_files[0])
        for target, out_file in (("js", out_files[1]), ("ts", out_files[2])):
            cmd = f"didc bind {shlex.quote(str(did_path))} --target {target}"
            bindings = run_shell_cmd(cmd, capture_output=True)
            with open(out_file, "w", encoding="utf-8") as file:
                file.write(bindings)
    except subprocess.CalledProcessError as e:
        typer.echo(f"ERROR: failed to generate the bindings: \n{e.output}")
        sys.exit(e.returncode)
    except OSError as e:
        # Creating the directory, copying the .did or writing the bindings can
        # all fail on eg. a read-only or full disk. Report it the same way as a
        # failing didc, instead of dumping a traceback.
        typer.echo(f"ERROR: failed to write the bindings: \n{e}")
        sys.exit(1)

    try:
        typer.echo("✔️")
    except UnicodeEncodeError:
        typer.echo(" ")
