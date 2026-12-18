"""
Set the default config variables
"""

import os
import sys
import platform
from pathlib import Path
import getpass
import shlex
from typing import List
import icpp_candid  # pylint: disable = unused-import
from icpp import (
    __version_wasi_sdk__,
    __version_rust__,
    __version_wasi2ic__,
    __version_ic_wasi_polyfill__,
)
from icpp.wasm_exports import EXPORT_IF_DEFINED

# The OS we're running on - https://stackoverflow.com/a/1857/5480536

OS_SYSTEM = platform.system()
OS_PROCESSOR = platform.processor()

#######################################################################
# See: https://github.com/onicai/icpp_pro_messaging_canister
ICPP_PRO_MESSAGING_CANISTER = "ahlje-dqaaa-aaaag-aua5q-cai"
ICPP_PRO_MESSAGING_CANISTER_DEFAULT_MESSAGE = "Thank you for using icpp-pro 💻️"

#######################################################################
# Paths for logs & to install dependencies (wasi-sdk, rust, ...)
ICPP_ROOT = Path.home() / ".icpp"
ICPP_LOGS = ICPP_ROOT / "logs"

# wasi-sdk compiler
WASI_SDK_ROOT = ICPP_ROOT / "wasi-sdk"
WASI_SDK_COMPILER_ROOT = WASI_SDK_ROOT / f"{__version_wasi_sdk__}"

# Rust & dependencies
RUST_ROOT = ICPP_ROOT / "rust"
# Named after the pins too: a release that changes wasi2ic or ic-wasi-polyfill
# installs into its own folder, so an upgrade of icpp-pro never builds with
# the previous one, and two icpp-pro versions side by side each use their own
RUST_COMPILER_ROOT = (
    RUST_ROOT
    / f"{__version_rust__}-{__version_wasi2ic__[:8]}-{__version_ic_wasi_polyfill__[:8]}"
)
RUST_BIN = RUST_COMPILER_ROOT / "bin"
RUST_TARGET = RUST_COMPILER_ROOT / "target/wasm32-wasip1/release"

CARGO = RUST_BIN / "cargo"
# CARGO_BINSTALL = RUST_BIN / "cargo-binstall"  # Not using this yet...
RUSTUP = RUST_BIN / "rustup"
RUSTC = RUST_BIN / "rustc"
WASI2IC = RUST_BIN / "wasi2ic"

IC_WASI_POLYFILL = RUST_TARGET / "libic_wasi_polyfill.a"

# Ensure that rust is installed in the correct folder
os.environ["CARGO_TARGET_DIR"] = str(  # pylint: disable = no-member
    RUST_COMPILER_ROOT / "target"
)
os.environ["CARGO_HOME"] = str(RUST_COMPILER_ROOT)  # pylint: disable = no-member
os.environ["RUSTUP_HOME"] = str(RUST_COMPILER_ROOT)  # pylint: disable = no-member

#######################################################################
USER = getpass.getuser()

ICPP_PATH = Path(sys.modules["icpp"].__path__[0])
ICPP_DIR = str(ICPP_PATH)

ICPP_CANDID_PATH = Path(sys.modules["icpp_candid"].__path__[0])
ICPP_CANDID_DIR = str(ICPP_CANDID_PATH)

########################################################################
# icpp.toml  (can be overwritten by --config)
#
ICPP_TOML_PATH = Path("icpp.toml")


def is_appledouble(path: Path) -> bool:
    """True for a `._<name>` file, the AppleDouble companion that macOS writes
    next to each file on a volume without extended attributes (exFAT, FAT,
    network shares). It is metadata, not source: compiling it fails."""
    return path.name.startswith("._")


def _glob(root: Path, pattern: str) -> List[Path]:
    """The files under root that match pattern, without AppleDouble files."""
    return [x for x in root.glob(pattern) if not is_appledouble(x)]


########################################################################
# The greet canister created by `icpp init`
#
ICPP_INIT_PATH = ICPP_PATH / "canisters/greet"
LOCAL_INIT_PATH = Path("./greet")

########################################################################
# build-wasm
#
IC_C_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0/*.c")
    + _glob(ICPP_PATH, "ic/wasi_sdk_traps/*.c")
    + _glob(ICPP_PATH, "ic/canister/*.c")
    + _glob(ICPP_PATH, "ic/icapi/*.c")
    + _glob(ICPP_CANDID_PATH, "candid/*.c")
]
IC_CPP_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0/*.cpp")
    + _glob(ICPP_PATH, "ic/canister/*.cpp")
    + _glob(ICPP_PATH, "ic/icapi/*.cpp")
    + _glob(ICPP_PATH, "ic/pro/*.cpp")
    + _glob(ICPP_CANDID_PATH, "candid/*.cpp")
    + _glob(ICPP_CANDID_PATH, "hooks/*.cpp")
    + _glob(ICPP_CANDID_PATH, "vendors/hash-library/*.cpp")
]
IC_HEADER_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0/*.h")
    + _glob(ICPP_PATH, "ic/wasi_sdk_traps/*.h")
    + _glob(ICPP_PATH, "ic/canister/*.h")
    + _glob(ICPP_PATH, "ic/icapi/*.h")
    + _glob(ICPP_PATH, "ic/pro/*.h")
    + _glob(ICPP_CANDID_PATH, "candid/*.h")
    + _glob(ICPP_CANDID_PATH, "hooks/*.h")
    + _glob(ICPP_CANDID_PATH, "vendors/hash-library/*.h")
    + _glob(ICPP_CANDID_PATH, "vendors/cppcodec/*.hpp")
    + _glob(ICPP_CANDID_PATH, "vendors/cppcodec/*/*.hpp")
]

IC_C_FILES = " ".join(map(shlex.quote, IC_C_FILES_LIST)) + " "
IC_CPP_FILES = " ".join(map(shlex.quote, IC_CPP_FILES_LIST)) + " "
IC_HEADER_FILES = " ".join(map(shlex.quote, IC_HEADER_FILES_LIST)) + " "

SYSROOT = WASI_SDK_COMPILER_ROOT / "share/wasi-sysroot"


def _include_flags(ic0_dir: str) -> str:
    """The -I flags for icpp's own headers, quoted for the shell."""
    dirs = [
        f"{ICPP_DIR}/ic/canister",
        f"{ICPP_DIR}/ic/icapi",
        f"{ICPP_DIR}/ic/pro",
        f"{ICPP_DIR}/ic/{ic0_dir}",
        f"{ICPP_CANDID_PATH}/candid",
        f"{ICPP_CANDID_PATH}/hooks",
        f"{ICPP_CANDID_PATH}/vendors",
    ]
    return " " + " ".join(f"-I {shlex.quote(d)}" for d in dirs) + " "


WASM_C_REQUIRED_FLAGS = (
    f" --target=wasm32-wasi --sysroot {shlex.quote(str(SYSROOT))} "
    + _include_flags("ic0")
)
WASM_CPP_REQUIRED_FLAGS = WASM_C_REQUIRED_FLAGS + " -std=c++20 "

WASM_C = WASI_SDK_COMPILER_ROOT / "bin/clang"
WASM_CPP = WASI_SDK_COMPILER_ROOT / "bin/clang++"
WASM_AR = WASI_SDK_COMPILER_ROOT / "bin/llvm-ar"
WASM_CFLAGS = (
    " -O3 -flto -fno-exceptions -fvisibility=hidden -D NDEBUG -D ICPP_VERBOSE=0 "
)
WASM_CPPFLAGS = WASM_CFLAGS
# The link flags every canister needs. They come first on the link line, so a
# `cpp_link_flags_defaults` override cannot drop them, and a flag in
# `cpp_link_flags` still wins over them, e.g. a larger stack size.
WASM_LD_REQUIRED_FLAGS = (
    " -mexec-model=reactor "
    # No --export-dynamic: it exported every libc++ and polyfill symbol, over
    # 2000, and the IC refuses a module with more than 1100 exports. The wasm
    # exports what WASM_SYMBOL_EXPORTED names, through export_name.
    " -Wl,--stack-first "
    # A 1 MiB stack, as Rust canisters have, instead of wasm-ld's 64 KiB. The
    # Candid decoder's nesting limit (128 levels) must trap before the stack
    # runs out. With --stack-first an overflow traps as "heap out of bounds"
    " -Wl,-z,stack-size=1048576 "
    # Force the built-in canister_global_timer dispatcher to be linked in and
    # exported. It lives in __ic_candid__.a and would otherwise be dropped
    # by the WASM linker's archive-selection rules (no caller references it
    # statically - the IC invokes it at runtime). --export also exports a
    # canister's own strong one with C linkage, without WASM_SYMBOL_EXPORTED.
    " -Wl,-u,canister_global_timer -Wl,--export=canister_global_timer "
    # The IC's other system functions, also when a canister defines one with C
    # linkage or an asm label but without WASM_SYMBOL_EXPORTED. Only if
    # defined: a canister needs none of them. See EXPORT_IF_DEFINED
    + "".join(f" -Wl,--export-if-defined={name} " for name in EXPORT_IF_DEFINED)
)
# The default link flags that `cpp_link_flags_defaults` replaces
WASM_LDFLAGS = " -Wl,--lto-O3 -Wl,--strip-debug "
WASM_ARFLAGS = "qc"
WASM_AR_EXT = ".a"

# Utilities we can use too
CLANG_FORMAT = WASI_SDK_COMPILER_ROOT / "bin/clang-format"
CLANG_TIDY = WASI_SDK_COMPILER_ROOT / "bin/clang-tidy"
LLVM_OBJCOPY = WASI_SDK_COMPILER_ROOT / "bin/llvm-objcopy"

########################################################################
# build-native
#
MOCKIC_C_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0mock/*.c")
    + _glob(ICPP_PATH, "ic/canister/*.c")
    + _glob(ICPP_PATH, "ic/icapi/*.c")
    + _glob(ICPP_CANDID_PATH, "candid/*.c")
]

MOCKIC_CPP_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0mock/*.cpp")
    + _glob(ICPP_PATH, "ic/canister/*.cpp")
    + _glob(ICPP_PATH, "ic/icapi/*.cpp")
    + _glob(ICPP_PATH, "ic/pro/*.cpp")
    + _glob(ICPP_CANDID_PATH, "candid/*.cpp")
    + _glob(ICPP_CANDID_PATH, "hooks/*.cpp")
    + _glob(ICPP_CANDID_PATH, "vendors/hash-library/*.cpp")
]
MOCKIC_HEADER_FILES_LIST = [
    str(x)
    for x in _glob(ICPP_PATH, "ic/ic0mock/*.h")
    + _glob(ICPP_PATH, "ic/canister/*.h")
    + _glob(ICPP_PATH, "ic/icapi/*.h")
    + _glob(ICPP_PATH, "ic/pro/*.h")
    + _glob(ICPP_CANDID_PATH, "candid/*.h")
    + _glob(ICPP_CANDID_PATH, "hooks/*.h")
    + _glob(ICPP_CANDID_PATH, "vendors/hash-library/*.h")
    + _glob(ICPP_CANDID_PATH, "vendors/cppcodec/*.hpp")
    + _glob(ICPP_CANDID_PATH, "vendors/cppcodec/*/*.hpp")
]

MOCKIC_C_FILES = " ".join(map(shlex.quote, MOCKIC_C_FILES_LIST)) + " "
MOCKIC_CPP_FILES = " ".join(map(shlex.quote, MOCKIC_CPP_FILES_LIST)) + " "
MOCKIC_HEADER_FILES = " ".join(map(shlex.quote, MOCKIC_HEADER_FILES_LIST)) + " "

NATIVE_COMPILER = "Clang"
NATIVE_C = "clang"
NATIVE_CPP = "clang++"
NATIVE_AR = "ar"

NATIVE_C_REQUIRED_FLAGS = _include_flags("ic0mock")
NATIVE_CPP_REQUIRED_FLAGS = NATIVE_C_REQUIRED_FLAGS + " -std=c++20 "

# -O2: an unoptimized native build runs many times slower, eg. a test suite of
# hours instead of minutes. -g keeps the debug info and NDEBUG stays undefined,
# so assert() still works. To step through code in a debugger, where -O2 shows
# variables as <optimized out>, build without optimization: a project's own
# compile flags come after these, so -O0 in c_compile_flags and
# cpp_compile_flags of [build-native], and of each [[build-library-native]],
# restores the unoptimized build of icpp-pro 7.3.0 and before
NATIVE_CFLAGS = " -O2 -g -D ICPP_VERBOSE=0 "
NATIVE_CPPFLAGS = NATIVE_CFLAGS
NATIVE_LDFLAGS = " "

NATIVE_ARFLAGS = "qc"
NATIVE_AR_EXT = ".a"
