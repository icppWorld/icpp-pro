"""The export check of `icpp build-wasm`.

The IC refuses a wasm module with more than 1100 exports of any kind
(functions, globals, memories, tables), on install and on every call to an
installed canister once the replica compiles it again. See dfinity/ic PR
#12100, `MAX_NUMBER_EXPORTS` in rs/config/src/embedders.rs. The check covers
the IC's two older export limits too: the number of methods, and the length
of their names, and its rules for canister_ names.

This reads the export section without any dependency, so the check also runs
when a project opts out of the globals-limit fix.

A name that is exported twice has its own check, right after the link: wasm
forbids it, so wasi2ic already fails on such a module, without saying what to
do about it.
"""

from collections import Counter
from pathlib import Path
from typing import List, Tuple

# The IC's limits, in rs/config/src/embedders.rs of dfinity/ic: exports of any
# kind; query, composite query and update methods; the summed byte lengths of
# those methods' names, without the "canister_query " etc. prefix
MAX_EXPORTS = 1100
MAX_METHODS = 1000
MAX_METHOD_NAME_LENGTHS = 20000

# The prefixes of the query, composite query and update methods
METHOD_PREFIXES = ("canister_query ", "canister_composite_query ", "canister_update ")
_METHOD_PREFIX_BYTES = tuple(p.encode("utf-8") for p in METHOD_PREFIXES)
# The IC's other canister_ exports, WASM_VALID_SYSTEM_FUNCTIONS in
# rs/embedders/src/wasm_utils/validation.rs. It refuses any other canister_ name
SYSTEM_FUNCTIONS = (
    "canister_init",
    "canister_inspect_message",
    "canister_pre_upgrade",
    "canister_post_upgrade",
    "canister_heartbeat",
    "canister_global_timer",
    "canister_on_low_wasm_memory",
)
# The system functions the link exports with -Wl,--export-if-defined. Not the
# timer, which it always exports, and not canister_pre_upgrade: the weak default
# of ic_api.cpp, which every canister links, exports itself
EXPORT_IF_DEFINED = tuple(
    n
    for n in SYSTEM_FUNCTIONS
    if n not in ("canister_global_timer", "canister_pre_upgrade")
)
_WASM_MAGIC = b"\x00asm"
_EXPORT_SECTION_ID = 7
_KIND_FUNCTION = 0


class WasmExportsError(Exception):
    """The wasm cannot be read, or breaks one of the IC's export limits."""


def _read_leb128(data: bytes, pos: int) -> Tuple[int, int]:
    """Reads an unsigned LEB128 number; returns it and the position after it."""
    result = 0
    shift = 0
    while True:
        if pos >= len(data):
            raise WasmExportsError("the wasm ends inside a number")
        byte = data[pos]
        pos += 1
        result |= (byte & 0x7F) << shift
        if byte < 0x80:
            return result, pos
        shift += 7


def _read_export_section(section: bytes) -> List[Tuple[bytes, int]]:
    """The names and kinds in an export section; raises when an entry runs past
    its end."""
    count, p = _read_leb128(section, 0)
    exports: List[Tuple[bytes, int]] = []
    for _ in range(count):
        length, p = _read_leb128(section, p)
        if p + length + 1 > len(section):  # the name, then the kind byte
            raise WasmExportsError("an export runs past the export section")
        exports.append((section[p : p + length], section[p + length]))
        _, p = _read_leb128(section, p + length + 1)  # the index
    return exports


def _read_exports(wasm_path: Path) -> List[Tuple[bytes, int]]:
    """The exports of the wasm module: each name as the bytes it is, and kind."""
    try:
        data = wasm_path.read_bytes()
    except OSError as e:
        raise WasmExportsError(f"cannot read {wasm_path}: {e}") from e
    if data[:4] != _WASM_MAGIC:
        raise WasmExportsError(f"{wasm_path} is not a wasm module")
    pos = 8  # after the magic number and the version
    while pos < len(data):
        section_id = data[pos]
        size, pos = _read_leb128(data, pos + 1)
        end = pos + size
        if end > len(data):
            raise WasmExportsError("the wasm ends inside a section")
        if section_id == _EXPORT_SECTION_ID:
            return _read_export_section(data[pos:end])
        pos = end
    return []


def _decode(name: bytes) -> str:
    return name.decode("utf-8", errors="replace")


def export_names(wasm_path: Path) -> List[str]:
    """The names of all exports of the wasm module, of any kind."""
    return [_decode(n) for n, _ in _read_exports(wasm_path)]


def is_entry_point(name: str) -> bool:
    """Whether the IC accepts this export as a method or a system function."""
    return name in SYSTEM_FUNCTIONS or name.startswith(METHOD_PREFIXES)


def stray_exports(names: List[str]) -> List[str]:
    """The exports that are neither an entry point the IC accepts nor the memory."""
    return [n for n in names if not is_entry_point(n) and n != "memory"]


def _check_entry_point_names(wasm_path: Path, exports: List[Tuple[bytes, int]]) -> None:
    """Raises on a canister_ name the IC refuses, or one that is no function."""
    unknown = [
        _decode(n)
        for n, kind in exports
        if n.startswith(b"canister_")
        and (kind != _KIND_FUNCTION or not is_entry_point(_decode(n)))
    ]
    if unknown:
        raise WasmExportsError(
            f"{wasm_path} exports {', '.join(unknown[:5])}, and the IC refuses a "
            f"canister_ export that is neither a method (canister_query, "
            f"canister_composite_query or canister_update, a space, and its "
            f"name) nor one of {', '.join(SYSTEM_FUNCTIONS)}, or that is not a "
            f"function."
        )


def _check_methods(wasm_path: Path, methods: List[bytes]) -> None:
    """Raises on too many methods, too long names, or a method exported twice."""
    if len(methods) > MAX_METHODS:
        raise WasmExportsError(
            f"{wasm_path} has {len(methods)} methods (query, composite query and "
            f"update), and the IC refuses a wasm with more than {MAX_METHODS}."
        )
    name_lengths = sum(len(m) for m in methods)
    if name_lengths > MAX_METHOD_NAME_LENGTHS:
        raise WasmExportsError(
            f"The names of the {len(methods)} methods of {wasm_path} are "
            f"{name_lengths} bytes long together, and the IC refuses a wasm with "
            f"more than {MAX_METHOD_NAME_LENGTHS}."
        )
    seen = set()
    for method in methods:
        if method in seen:
            raise WasmExportsError(
                f"{wasm_path} exports the method "
                f"{_decode(method)} twice, and the IC "
                f"refuses a method name under two of query, composite query and "
                f"update."
            )
        seen.add(method)


def check_duplicate_exports(wasm_path: Path) -> None:
    """Raises WasmExportsError when the linked wasm exports a name twice."""
    counts = Counter(name for name, _ in _read_exports(wasm_path))
    twice = [_decode(name) for name, count in counts.items() if count > 1]
    if twice:
        raise WasmExportsError(
            f"{wasm_path} exports {', '.join(twice[:5])} more than once.\n"
            f"       For a function, declare the entry point once, and with "
            f"WASM_SYMBOL_EXPORTED. A plain export_name does not replace a "
            f"function that icpp-pro exports by default, such as its "
            f"canister_pre_upgrade: both are then exported."
        )


def check_export_limit(wasm_path: Path) -> str:
    """Raises WasmExportsError when the wasm breaks one of the IC's export rules.

    Returns a summary of the counts otherwise, with a WARNING when the wasm
    exports no method at all.
    """
    exports = _read_exports(wasm_path)
    names = [_decode(n) for n, _ in exports]
    if len(names) > MAX_EXPORTS:
        others = stray_exports(names)
        hint = (
            f"{len(others)} of them are neither entry points nor the memory, "
            f"e.g. {', '.join(others[:5])}\n"
            f"       icpp-pro exports only what WASM_SYMBOL_EXPORTED names. Look "
            f"for flags in cpp_link_flags that export more, such as "
            f"-Wl,--export-dynamic or -Wl,--export-all, and for a "
            f"post_wasm_function that adds exports"
            if others
            else "All of them are entry points: the canister has too many."
        )
        raise WasmExportsError(
            f"{wasm_path} has {len(names)} exports, and the IC refuses a wasm "
            f"with more than {MAX_EXPORTS}. {hint}"
        )
    _check_entry_point_names(wasm_path, exports)
    # The method names without their prefix, as the bytes the IC counts
    methods = [
        n.split(b" ", 1)[1] for n, _ in exports if n.startswith(_METHOD_PREFIX_BYTES)
    ]
    _check_methods(wasm_path, methods)
    summary = (
        f"Exports: {len(names)}, of which {len(methods)} methods with names of "
        f"{sum(len(m) for m in methods)} bytes (the IC allows {MAX_EXPORTS} "
        f"exports, {MAX_METHODS} methods, {MAX_METHOD_NAME_LENGTHS} bytes)"
    )
    if not methods:
        summary += (
            "\nWARNING: the wasm exports no query, composite query or update "
            "method. Declare them with WASM_SYMBOL_EXPORTED, or the IC cannot "
            "call them."
        )
    return summary
