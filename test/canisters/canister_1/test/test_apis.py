"""Test canister APIs

First deploy the canister, then run:

$ pytest --network=[local/ic]

"""

# pylint: disable=missing-function-docstring, unused-import, wildcard-import, unused-wildcard-import

from pathlib import Path
from typing import Dict
import json
import re
import subprocess
import pytest
from icpp.run_shell_cmd import run_shell_cmd
from icpp.smoketest import (
    ICP,
    call_canister_api,
    dict_to_candid_text,
    flatten_candid_text,
    get_canister_id,
)
from icpp.wasm_exports import check_export_limit, export_names, stray_exports

# Path to the icp.yaml file
ICP_YAML_PATH = Path(__file__).parent / "../icp.yaml"

# Canister in the icp.yaml file we want to test
CANISTER_NAME = "my_canister"

#
# Note: network is specified on the pytest command:
#       pytest --network=[local/ic] ....
#


# ----------------------------------------------------------------------------------
# The wasm exports only the entry points and the memory: the IC refuses a wasm with
# more than 1100 exports, and -Wl,--export-dynamic exported over 2000
def test__wasm_exports_only_entry_points() -> None:
    wasm_path = Path(__file__).parent / "../build/my_canister.wasm"
    names = export_names(wasm_path)
    assert not stray_exports(names), stray_exports(names)
    assert "canister_query roundtrip_text" in names
    assert "canister_global_timer" in names
    # The deployed wasm meets all of the IC's export rules
    check_export_limit(wasm_path)


# A C++ function with a plain export_name does not replace icpp-pro's weak default
# canister_pre_upgrade, as its symbol has another name: the link exports both
def test__build_refuses_a_second_canister_pre_upgrade(tmp_path: Path) -> None:
    (tmp_path / "my_canister.did").write_text("service : {};\n", encoding="utf-8")
    (tmp_path / "my_canister.cpp").write_text(
        '#include "ic_api.h"\n'
        '__attribute__((export_name("canister_pre_upgrade")))\n'
        "void canister_pre_upgrade() {}\n",
        encoding="utf-8",
    )
    (tmp_path / "icpp.toml").write_text(
        "[build-wasm]\n"
        'canister = "my_canister"\n'
        'did_path = "my_canister.did"\n'
        'cpp_paths = ["my_canister.cpp"]\n'
        "cpp_include_dirs = []\n"
        "cpp_compile_flags = []\n"
        "cpp_link_flags = []\n"
        "c_paths = []\n"
        "c_compile_flags = []\n",
        encoding="utf-8",
    )
    result = subprocess.run(
        ["icpp", "build-wasm"],
        cwd=tmp_path,
        capture_output=True,
        text=True,
        check=False,
    )
    output = result.stdout + result.stderr
    assert result.returncode == 1, output
    assert "exports canister_pre_upgrade more than once" in output, output


# ----------------------------------------------------------------------------------
# Run all tests for the canister
def test__get_canister_info(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="get_canister_info",
        network=network,
    )

    canister_id = get_canister_id(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        network=network,
    )
    assert 'canister_id = "' + canister_id in response
    assert "canister_cycle_balance" in response


# ----------------------------------------------------------------------------------
# 128-bit cycles & certified data
def test__test_cycles(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_cycles",
        network=network,
    )
    assert response == "(0 : int)"


def test__test_certified_data_set(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_certified_data_set",
        network=network,
    )
    assert response == "()"


def test__test_data_certificate(network: str, principal: str) -> None:
    # A deployed non-replicated query carries a data certificate
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_data_certificate",
        network=network,
    )
    assert response == "(0 : int)"


# ----------------------------------------------------------------------------------
# System introspection, subnet, root key & caller info
def test__test_introspection(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_introspection",
        network=network,
    )
    assert response == "(0 : int)"


def test__test_introspection_query(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_introspection_query",
        network=network,
    )
    assert response == "(0 : int)"


def test__test_stable_size(network: str) -> None:
    """The file system keeps its files in stable memory, so its size is above 0
    on the IC; the canister traps if the 32-bit size disagrees."""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_stable_size",
        network=network,
    )
    match = re.fullmatch(r"\(([\d_]+) : nat64\)", response)
    assert match, response
    assert int(match.group(1).replace("_", "")) > 0


def call_test_env_var(network: str, name: str) -> str:
    return call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_env_var",
        canister_argument=f'("{name}")',
        network=network,
    )


def update_env_var(network: str, identity: str, flag: str) -> None:
    run_shell_cmd(
        f"{ICP} canister settings update {CANISTER_NAME} {flag} "
        f"--environment {network} --identity {identity} "
        f"--project-root-override {ICP_YAML_PATH.parent.resolve()} < /dev/null",
        capture_output=True,
    )


def test__test_env_var(network: str, principal: str) -> None:
    # Set in icp.yaml: IC_API & getenv() both see it
    response = call_test_env_var(network, "ICPP_TEST_GREETING")
    expected = '(opt "hello from icp.yaml", opt "hello from icp.yaml")'
    assert response == expected

    # Set by icp-cli on deploy
    response = call_test_env_var(network, f"PUBLIC_CANISTER_ID:{CANISTER_NAME}")
    canister_id = get_canister_id(
        canister_name=CANISTER_NAME, icp_yaml_path=ICP_YAML_PATH, network=network
    )
    assert response == f'(opt "{canister_id}", opt "{canister_id}")'

    response = call_test_env_var(network, "ICPP_TEST_NOT_SET")
    assert response == "(null, null)"

    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_env_var_count",
        network=network,
    )
    assert response.startswith("(") and int(response.split()[0][1:]) >= 2


def test__test_env_var_settings_update(network: str, identity: str) -> None:
    # A settings change is seen by the next message, also by getenv()
    update_env_var(network, identity, "--add-environment-variable ICPP_TEST_ADDED=1")
    try:
        response = call_test_env_var(network, "ICPP_TEST_ADDED")
        assert response == '(opt "1", opt "1")'
    finally:
        update_env_var(
            network, identity, "--remove-environment-variable ICPP_TEST_ADDED"
        )
    response = call_test_env_var(network, "ICPP_TEST_ADDED")
    assert response == "(null, null)"


def test__test_cost(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_cost",
        network=network,
    )
    assert response == "(0 : int)"


# ----------------------------------------------------------------------------------
# Run all unit tests for vendor libraries
def test__test_vendors(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_vendors",
        network=network,
    )
    expected_response = "(0 : int)"
    assert response == expected_response


def test__test_getenv_kept(network: str, principal: str) -> None:
    # A getenv() pointer stays valid after the entry point changes and environ
    # is rebuilt with the same variables: the block it points into is reused,
    # not freed and overwritten
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_getenv_kept",
        network=network,
    )
    assert response == '("hello from icp.yaml")'


def call_test_getenv_kept_read(network: str) -> str:
    return call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_getenv_kept_read",
        network=network,
    )


def test__test_getenv_kept_across_messages(network: str, identity: str) -> None:
    # A getenv() pointer kept in a static stays valid in later messages: the
    # environ block is reused while the variables match it, and kept, not freed,
    # when an update_settings changes them
    call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_getenv_keep",
        network=network,
    )
    greeting = '"hello from icp.yaml"'
    response = call_test_getenv_kept_read(network)
    assert response == f"({greeting}, opt {greeting}, true)"

    update_env_var(network, identity, "--add-environment-variable ICPP_TEST_ADDED=1")
    try:
        response = call_test_getenv_kept_read(network)
        assert response == f"({greeting}, opt {greeting}, false)"
    finally:
        update_env_var(
            network, identity, "--remove-environment-variable ICPP_TEST_ADDED"
        )
    # The variables match the kept block again, but a rebuild compares them only
    # with the most recent block (the one with ICPP_TEST_ADDED), so it builds a
    # new one
    response = call_test_getenv_kept_read(network)
    assert response == f"({greeting}, opt {greeting}, false)"


def test__test_setenv_lasts_one_message(network: str, principal: str) -> None:
    # setenv() changes the environment of its own message only
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_setenv",
        network=network,
    )
    assert response == '("changed by setenv")'
    response = call_test_env_var(network, "ICPP_TEST_GREETING")
    assert response == '(opt "hello from icp.yaml", opt "hello from icp.yaml")'


# ----------------------------------------------------------------------------------
# Run all unit tests for candid
def test__test_candid(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_candid",
        network=network,
    )
    expected_response = "(0 : int)"
    assert response == expected_response


def test__test_candid_zero_width(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_candid_zero_width",
        network=network,
    )
    expected_response = "(0 : int)"
    assert response == expected_response


# ----------------------------------------------------------------------------------
# Run all unit tests for ic_api
def test__test_ic_api(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_ic_api",
        network=network,
    )
    expected_response = "(0 : int)"
    assert response == expected_response


def test__test_getenv(network: str, principal: str) -> None:
    # Regression guard: getenv() in a canister must return NULL for unset names
    # WITHOUT trapping. Before the ic/wasi_sdk_traps/__wasilibc_initialize_environ.c
    # fix, calling getenv() dereferenced the (char**)-1 sentinel and trapped with
    # "heap out of bounds" (IC0502), so this call would fail instead of returning 0.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="test_getenv",
        network=network,
    )
    expected_response = "(0 : int)"
    assert response == expected_response


# ----------------------------------------------------------------------------------
# Run all roundtrip tests
def test__roundtrip_deprecated_ic_api_constructor(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_deprecated_ic_api_constructor",
        canister_argument="()",
        network=network,
    )
    # dfx printed nothing for a unit response, icp prints the empty tuple
    expected_response = "()"
    assert response == expected_response


def test__roundtrip_no_arguments(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_no_arguments",
        canister_argument="()",
        network=network,
    )
    # dfx printed nothing for a unit response, icp prints the empty tuple
    expected_response = "()"
    assert response == expected_response


def test__roundtrip_bool_true(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="(true)",
        network=network,
    )
    expected_response = "(true)"
    assert response == expected_response


def test__roundtrip_bool_false(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_false",
        canister_argument="(false)",
        network=network,
    )
    expected_response = "(false)"
    assert response == expected_response


def test__roundtrip_nat_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat_101",
        canister_argument="(101 : nat)",
        network=network,
    )
    expected_response = "(101 : nat)"
    assert response == expected_response


def test__roundtrip_nat_1001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat_1001",
        canister_argument="(1001 : nat)",
        network=network,
    )
    expected_response = "(1_001 : nat)"
    assert response == expected_response


def test__roundtrip_int_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int_101",
        canister_argument="(101 : int)",
        network=network,
    )
    expected_response = "(101 : int)"
    assert response == expected_response


def test__roundtrip_int_1001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int_1001",
        canister_argument="(1001 : int)",
        network=network,
    )
    expected_response = "(1_001 : int)"
    assert response == expected_response


def test__roundtrip_int_101_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int_101_neg",
        canister_argument="(-101 : int)",
        network=network,
    )
    expected_response = "(-101 : int)"
    assert response == expected_response


def test__roundtrip_int_1001_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int_1001_neg",
        canister_argument="(-1001 : int)",
        network=network,
    )
    expected_response = "(-1_001 : int)"
    assert response == expected_response


def test__roundtrip_nat8_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat8_101",
        canister_argument="(101 : nat8)",
        network=network,
    )
    expected_response = "(101 : nat8)"
    assert response == expected_response


def test__roundtrip_nat16_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat16_101",
        canister_argument="(101 : nat16)",
        network=network,
    )
    expected_response = "(101 : nat16)"
    assert response == expected_response


def test__roundtrip_nat16_1001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat16_1001",
        canister_argument="(1001 : nat16)",
        network=network,
    )
    expected_response = "(1_001 : nat16)"
    assert response == expected_response


def test__roundtrip_nat32_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat32_101",
        canister_argument="(101 : nat32)",
        network=network,
    )
    expected_response = "(101 : nat32)"
    assert response == expected_response


def test__roundtrip_nat32_1_000_000_001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat32_1_000_000_001",
        canister_argument="(1_000_000_001 : nat32)",
        network=network,
    )
    expected_response = "(1_000_000_001 : nat32)"
    assert response == expected_response


def test__roundtrip_nat64_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat64_101",
        canister_argument="(101 : nat64)",
        network=network,
    )
    expected_response = "(101 : nat64)"
    assert response == expected_response


def test__roundtrip_nat64_1_000_000_000_000_000_001(
    network: str, principal: str
) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_nat64_1_000_000_000_000_000_001",
        canister_argument="(1_000_000_000_000_000_001 : nat64)",
        network=network,
    )
    expected_response = "(1_000_000_000_000_000_001 : nat64)"
    assert response == expected_response


def test__roundtrip_int8_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int8_101",
        canister_argument="(101 : int8)",
        network=network,
    )
    expected_response = "(101 : int8)"
    assert response == expected_response


def test__roundtrip_int8_101_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int8_101_neg",
        canister_argument="(-101 : int8)",
        network=network,
    )
    expected_response = "(-101 : int8)"
    assert response == expected_response


def test__roundtrip_int16_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int16_101",
        canister_argument="(101 : int16)",
        network=network,
    )
    expected_response = "(101 : int16)"
    assert response == expected_response


def test__roundtrip_int16_1001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int16_1001",
        canister_argument="(1001 : int16)",
        network=network,
    )
    expected_response = "(1_001 : int16)"
    assert response == expected_response


def test__roundtrip_int16_101_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int16_101_neg",
        canister_argument="(-101 : int16)",
        network=network,
    )
    expected_response = "(-101 : int16)"
    assert response == expected_response


def test__roundtrip_int16_1001_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int16_1001_neg",
        canister_argument="(-1001 : int16)",
        network=network,
    )
    expected_response = "(-1_001 : int16)"
    assert response == expected_response


def test__roundtrip_int32_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int32_101",
        canister_argument="(101 : int32)",
        network=network,
    )
    expected_response = "(101 : int32)"
    assert response == expected_response


def test__roundtrip_int32_1_000_000_001(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int32_1_000_000_001",
        canister_argument="(1_000_000_001 : int32)",
        network=network,
    )
    expected_response = "(1_000_000_001 : int32)"
    assert response == expected_response


def test__roundtrip_int32_101_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int32_101_neg",
        canister_argument="(-101 : int32)",
        network=network,
    )
    expected_response = "(-101 : int32)"
    assert response == expected_response


def test__roundtrip_int32_1_000_000_001_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int32_1_000_000_001_neg",
        canister_argument="(-1_000_000_001 : int32)",
        network=network,
    )
    expected_response = "(-1_000_000_001 : int32)"
    assert response == expected_response


def test__roundtrip_int64_101(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int64_101",
        canister_argument="(101 : int64)",
        network=network,
    )
    expected_response = "(101 : int64)"
    assert response == expected_response


def test__roundtrip_int64_1_000_000_000_000_000_001(
    network: str, principal: str
) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int64_1_000_000_000_000_000_001",
        canister_argument="(1_000_000_000_000_000_001 : int64)",
        network=network,
    )
    expected_response = "(1_000_000_000_000_000_001 : int64)"
    assert response == expected_response


def test__roundtrip_int64_101_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int64_101_neg",
        canister_argument="(-101 : int64)",
        network=network,
    )
    expected_response = "(-101 : int64)"
    assert response == expected_response


def test__roundtrip_int64_1_000_000_000_000_000_001_neg(
    network: str, principal: str
) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_int64_1_000_000_000_000_000_001_neg",
        canister_argument="(-1_000_000_000_000_000_001 : int64)",
        network=network,
    )
    expected_response = "(-1_000_000_000_000_000_001 : int64)"
    assert response == expected_response


def test__canister_roundtrip_text(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_text",
        canister_argument='("Hello C++ Canister")',
        network=network,
    )
    expected_response = '("Hello C++ Canister")'
    assert response == expected_response


@pytest.mark.parametrize(
    "canister_input, canister_argument",
    [
        ("raw", "4449444c016d7b010080c00c" + "78" * 200 * 1024),
        ("idl", '(blob "' + "x" * 200 * 1024 + '")'),
    ],
)
def test__roundtrip_blob_over_128_kib(
    network: str, principal: str, canister_input: str, canister_argument: str
) -> None:
    # Linux caps one argument of a command at 128 KiB: call_canister_api passes
    # a larger argument to icp through a file. 80c00c is 200 KiB in LEB128.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_blob",
        canister_argument=canister_argument,
        canister_input=canister_input,
        canister_output="raw",
        network=network,
    )
    assert response == "4449444c016d7b010080c00c" + "78" * 200 * 1024


def test__roundtrip_blob(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_blob",
        canister_argument="4449444c016d7b0100026162",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert response == "4449444c016d7b0100026162"


@pytest.mark.parametrize(
    "method, argument",
    [
        # '(101 : nat64)' with 5 of its 8 bytes
        ("roundtrip_nat64_101", "4449444c000178650000000000"),
        # a float64 with 4 of its 8 bytes
        ("roundtrip_float64", "4449444c0001720000000000"),
        # '(blob "ab")' with the size 2 changed to 5
        ("roundtrip_blob", "4449444c016d7b0100056162"),
    ],
)
def test__truncated_message_traps(network: str, method: str, argument: str) -> None:
    # A message that ends before the value it declares traps; it is never
    # read past its end
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method=method,
        canister_argument=argument,
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert "bytes left" in response or "Not enough bytes" in response, response


def _sleb128_hex(n: int) -> str:
    out = b""
    while True:
        b, n = n & 0x7F, n >> 7
        if (n == 0 and not b & 0x40) or (n == -1 and b & 0x40):
            return (out + bytes([b])).hex()
        out += bytes([b | 0x80])


_RECORD_CHAIN = (
    "4449444cca016d01"
    + "".join("6c0100" + _sleb128_hex(i) for i in range(2, 202))
    + "6c00010001"
)

# '(vec nat16, opt t0)', where t0 is the first of a chain of 60 record types,
# each with two fields of the next, ending in 'record {}': 2^60 records to
# decode from no value bytes, in the additional opt argument
_SHARED_RECORDS = (
    "4449444c3f"
    + "".join("6c0200" + _sleb128_hex(i) + "01" + _sleb128_hex(i) for i in range(1, 61))
    + "6c006e006d7a"
    # 2 arguments: t62 and t61; the values: 'vec { 101 }' and the opt's tag
    + "023e3d"
    + "01650001"
)


@pytest.mark.parametrize(
    "method, argument, expected",
    [
        # '(vec { blob "ab" })' with the blob's size 2 changed to 5
        (
            "roundtrip_vec_blob",
            "4449444c026d016d7b010001056162",
            "The vec length is larger than the bytes left",
        ),
        # shorter than the magic number
        ("roundtrip_blob", "444944", "does not start with DIDL"),
        # a vec whose content type is index 5, with 1 type table
        ("roundtrip_blob", "4449444c016d0500", "Type index 5 out of range"),
        # an argument of type index 5, with no type tables
        ("roundtrip_blob", "4449444c000105", "Type index 5 out of range"),
        # a type table entry that is a type index, not a type constructor
        ("roundtrip_blob", "4449444c02016c0000", "is not a type constructor"),
        # a type table entry that is a primitive (nat), not a type constructor
        ("roundtrip_blob", "4449444c017d010000", "is not a type constructor"),
        # a content type index of 2^32, which would wrap around to 0 as an int
        ("roundtrip_blob", "4449444c016d8080808010010000", "Type index out of range"),
        # a record whose only field is of its own type, with no value bytes:
        # it would recurse at the same offset without end
        (
            "roundtrip_vec_of_shared",
            "4449444c016c0100000100",
            "Expected record",
        ),
        # '(vec { record { record { ... } } })': a chain of 200 record types,
        # each with one field of the next, ending in 'record {}'
        ("roundtrip_vec_of_items", _RECORD_CHAIN, "Values nest more than 128 deep"),
        # 2,000,000 elements of 'vec record {}', which take no bytes on the wire
        (
            "roundtrip_vec_of_items",
            "4449444c026d016c00010080897a",
            "values that take no bytes",
        ),
        (
            "roundtrip_vec_record",
            "4449444c026d016c00010080897a",
            "values that take no bytes",
        ),
        ("roundtrip_vec_nat16", _SHARED_RECORDS, "values that take no bytes"),
        # '(vec { "a"; "b" })' where a vec nat16 is expected
        (
            "roundtrip_vec_nat16",
            "4449444c016d7101000201610162",
            "Fixed-width types must match exactly",
        ),
        # '(record { names = vec { 1 : nat16 }; values = vec { "a" } })' where a
        # record { names : vec text; values : vec text } is expected
        (
            "roundtrip_record_vec_text",
            "4449444c036c02e287dcfd0401c89f92b409026d716d7a0100010161010100",
            "Expected text",
        ),
        # '(opt vec { record {} })' where an opt vec nat16 is expected. It used
        # to dereference a null pointer. The Candid spec decodes an opt whose
        # content does not match as null: the method then traps on its own
        # check of the value
        (
            "roundtrip_opt_vec_nat16",
            "4449444c036e016d026c0001000101",
            "ASSERT ERROR - roundtrip_opt_vec_nat16",
        ),
    ],
)
def test__malformed_message_traps(
    network: str, method: str, argument: str, expected: str
) -> None:
    # A malformed message traps; it is never read past its end, and no index
    # from the wire is used outside the type tables
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method=method,
        canister_argument=argument,
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert expected in response, response


def test__additional_opt_vec_record_argument(network: str) -> None:
    # '(vec { 101; 102; 103 } : vec nat16, opt vec { record { 5 : nat8 } })':
    # the additional argument is decoded and discarded, and leaves no type
    # behind in the reply
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_nat16",
        canister_argument="4449444c046d7a6c01007b6d016e0202000303650066006700010105",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert response == "4449444c016d7a010003650066006700"


def test__roundtrip_vec_blob(network: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_blob",
        canister_argument="4449444c026d016d7b010001026162",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert response == "4449444c026d016d7b010001026162"


def test__roundtrip_text_to_json_to_text(network: str, principal: str) -> None:
    d = {"project": "?", "C++": 0}
    text_in = dict_to_candid_text(d)
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_text_to_json_to_text",
        canister_argument=text_in,
        network=network,
    )
    expected_response = '("{\\"C++\\":20,\\"project\\":\\"icpp\\"}")'
    assert response == expected_response


def test__roundtrip_text_to_json_to_text__long_message(
    network: str, principal: str
) -> None:
    """Verify that api can handle very long messages"""
    d = {
        "project": "icpp",
        "C++": 20,
        "a_long_message": "abcdefghijklmnopqrstuvwxyz01abcdefghijklmnopqrstuvwxyz02abcdefghijklmnopqrstuvwxyz03abcdefghijklmnopqrstuvwxyz04abcdefghijklmnopqrstuvwxyz05abcdefghijklmnopqrstuvwxyz06abcdefghijklmnopqrstuvwxyz07abcdefghijklmnopqrstuvwxyz08abcdefghijklmnopqrstuvwxyz09abcdefghijklmnopqrstuvwxyz10abcdefghijklmnopqrstuvwxyz11abcdefghijklmnopqrstuvwxyz12abcdefghijklmnopqrstuvwxyz13",  # pylint: disable=line-too-long
    }
    text_in = dict_to_candid_text(d)
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_text_to_json_to_text",
        canister_argument=text_in,
        network=network,
    )
    # icp-cli wraps a long response over several lines, so flatten it first
    expected_response = '( "{\\"C++\\":20,\\"a_long_message\\":\\"abcdefghijklmnopqrstuvwxyz01abcdefghijklmnopqrstuvwxyz02abcdefghijklmnopqrstuvwxyz03abcdefghijklmnopqrstuvwxyz04abcdefghijklmnopqrstuvwxyz05abcdefghijklmnopqrstuvwxyz06abcdefghijklmnopqrstuvwxyz07abcdefghijklmnopqrstuvwxyz08abcdefghijklmnopqrstuvwxyz09abcdefghijklmnopqrstuvwxyz10abcdefghijklmnopqrstuvwxyz11abcdefghijklmnopqrstuvwxyz12abcdefghijklmnopqrstuvwxyz13\\",\\"project\\":\\"icpp\\"}", )'  # pylint: disable=line-too-long
    assert flatten_candid_text(response) == expected_response


def test__roundtrip_text_to_json_to_text__negative(
    network: str, principal: str
) -> None:
    """Verify that api traps when it receives a wrong message"""
    text_in = json.dumps('("")')  # escapes the "
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_text_to_json_to_text",
        canister_argument=text_in,
        network=network,
    )
    assert "trapped: unreachable" in response


def test__roundtrip_text_to_json_to_text__negative_2(
    network: str, principal: str
) -> None:
    """Verify that api traps when it receives a wrong message"""
    text_in = dict_to_candid_text(({"blabla": 1000}))
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_text_to_json_to_text",
        canister_argument=text_in,
        network=network,
    )
    assert "Failed call to api" in response


def test__roundtrip_reserved(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_reserved",
        canister_argument="(null : reserved)",
        network=network,
    )
    expected_response = "(null : reserved)"
    assert response == expected_response


def test__roundtrip_float32(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_float32",
        canister_argument="(1001.1001 : float32)",
        network=network,
    )
    expected_response = "(1001.1001 : float32)"
    assert response == expected_response


def test__roundtrip_float32_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_float32_neg",
        canister_argument="(-1001.1001 : float32)",
        network=network,
    )
    expected_response = "(-1001.1001 : float32)"
    assert response == expected_response


def test__roundtrip_float64(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_float64",
        canister_argument="(1001.1001 : float64)",
        network=network,
    )
    expected_response = "(1001.1001 : float64)"
    assert response == expected_response


def test__roundtrip_float64_neg(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_float64_neg",
        canister_argument="(-1001.1001 : float64)",
        network=network,
    )
    expected_response = "(-1001.1001 : float64)"
    assert response == expected_response


def test__roundtrip_principal(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_principal",
        canister_argument='(principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae")',
        network=network,
    )
    expected_response = (
        '(principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae")'
    )
    assert response == expected_response


def test__caller_is_anonymous_true(
    identity_anonymous: Dict[str, str], network: str
) -> None:
    # The identity_anonymous fixture makes every call in this test run as the
    # anonymous identity, without naming it at the call site.
    assert identity_anonymous["identity"] == "anonymous"
    assert identity_anonymous["principal"] == "2vxsx-fae"

    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="caller_is_anonymous",
        canister_argument="()",
        network=network,
    )
    expected_response = "(true)"
    assert response == expected_response


def test__caller_is_anonymous_false(
    identity_default: Dict[str, str], network: str
) -> None:
    # `identity=` names the caller for this one call. identity_default is the
    # identity the session runs as, which is never anonymous.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="caller_is_anonymous",
        canister_argument="()",
        network=network,
        identity=identity_default["identity"],
    )
    expected_response = "(false)"
    assert response == expected_response


def test__caller_is_controller_true(
    identity_default: Dict[str, str], network: str
) -> None:
    # The canister is deployed with the session identity, so that identity is
    # its controller.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="caller_is_controller",
        canister_argument="()",
        network=network,
        identity=identity_default["identity"],
    )
    expected_response = "(true)"
    assert response == expected_response


def test__caller_is_controller_false(
    identity_anonymous: Dict[str, str], network: str
) -> None:
    # Runs as anonymous, via the fixture - see test__caller_is_anonymous_true.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="caller_is_controller",
        canister_argument="()",
        network=network,
    )
    expected_response = "(false)"
    assert response == expected_response


def test__roundtrip_vec_nat16(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_nat16",
        canister_argument="(vec { 101 : nat16; 102 : nat16; 103 : nat16 })",
        network=network,
    )
    expected_response = "(vec { 101 : nat16; 102 : nat16; 103 : nat16 })"
    assert response == expected_response


def test__roundtrip_vec_record(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_record",
        canister_argument="4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e"
    assert response == expected_response


def test__roundtrip_vec_record_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_record",
        canister_argument="4449444c056c02f1fee18d0301cbe4fdc704016d716c006c02f1fee18d0371cbe4fdc704716d03010403034831560348314e034832560348324e034833560348334e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e"
    assert response == expected_response


def test__roundtrip_vec_variant(network: str, principal: str) -> None:
    """Test vec variant { AdminQuery; AdminUpdate }"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_variant",
        canister_argument="4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f010003000100",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f010003000100"
    assert response == expected_response


def test__roundtrip_vec_record_variant(network: str, principal: str) -> None:
    """Test vec record with variant field - pattern used in llama_cpp_canister's getAdminRoles"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_record_variant",
        canister_argument="4449444c036d016c05ae9db1900171e1e194b40278c5e394b40271f2afa8c80471f6d6bbdd04026b0299d8ddf2087fd8a7f6ae0b7f010002076162632d313233d2029649000000000a636f6e74726f6c6c65720474657374000778797a2d373839ea16b04c020000000b636f6e74726f6c6c65723205746573743201",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036d016c05ae9db1900171e1e194b40278c5e394b40271f2afa8c80471f6d6bbdd04026b0299d8ddf2087fd8a7f6ae0b7f010002076162632d313233d2029649000000000a636f6e74726f6c6c65720474657374000778797a2d373839ea16b04c020000000b636f6e74726f6c6c65723205746573743201"
    assert response == expected_response


def test__roundtrip_vec_all(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_all",
        canister_argument="4449444c0f6d7e6d7d6d7b6d7a6d796d786d7c6d776d766d756d746d736d726d716d680f000102030405060708090a0b0c0d0e0201000365666703656667036500660067000365000000660000006700000003650000000000000066000000000000006700000000000000039b7f9a7f997f039b9a99039bff9aff99ff039bffffff9affffff99ffffff039bffffffffffffff9affffffffffffff99ffffffffffffff03ae4781bf5c8f82bf0ad783bf03295c8fc2f528f0bf52b81e85eb51f0bf7b14ae47e17af0bf030948656c6c6f203130310948656c6c6f203130320948656c6c6f203130330301010001020102011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c0f6d7e6d7d6d7b6d7a6d796d786d7c6d776d766d756d746d736d726d716d680f000102030405060708090a0b0c0d0e0201000365666703656667036500660067000365000000660000006700000003650000000000000066000000000000006700000000000000039b7f9a7f997f039b9a99039bff9aff99ff039bffffff9affffff99ffffff039bffffffffffffff9affffffffffffff99ffffffffffffff03ae4781bf5c8f82bf0ad783bf03295c8fc2f528f0bf52b81e85eb51f0bf7b14ae47e17af0bf030948656c6c6f203130310948656c6c6f203130320948656c6c6f203130330301010001020102011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602"
    assert response == expected_response


def test__roundtrip_opt_nat(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat",
        canister_argument="(opt (101 : nat))",
        network=network,
    )
    expected_response = "(opt (101 : nat))"
    assert response == expected_response


def test__roundtrip_opt_nat_nat_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat_nat",
        canister_argument="(opt (101 : nat), 102 : nat)",
        network=network,
    )
    expected_response = "(102 : nat)"
    assert response == expected_response


def test__roundtrip_opt_nat_nat_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat_nat",
        # canister_argument="(opt (null : null), 102 : nat)", # dfx complains
        canister_argument="4449444c016e7f02007d0166",
        canister_input="raw",
        canister_output="idl",
        network=network,
    )
    expected_response = "(102 : nat)"
    assert response == expected_response


def test__roundtrip_opt_nat_nat_3(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat_nat",
        # '(102 : nat)': arguments are positional, so the nat is coerced to the
        # opt nat, and the nat that follows is missing
        canister_argument="4449444c00017d66",
        canister_input="raw",
        canister_output="idl",
        network=network,
    )
    assert "Argument 1 is missing" in response, response


def test__roundtrip_opt_nat_no_value(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat_no_value",
        canister_argument="(null)",
        network=network,
    )
    expected_response = "(null)"
    assert response == expected_response


def test__roundtrip_opt_nat16(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat16",
        canister_argument="(opt (101 : nat16))",
        network=network,
    )
    expected_response = "(opt (101 : nat16))"
    assert response == expected_response


def test__roundtrip_opt_nat16_no_value(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat16_no_value",
        canister_argument="(null)",
        network=network,
    )
    expected_response = "(null)"
    assert response == expected_response


# The raw bytes returned represent an opt : nat16 without a value.
# There is no IDL representation for this.
# didc decodes it to '(null)'
def test__roundtrip_opt_nat16_no_value_raw(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_nat16_no_value",
        canister_argument="4449444c016e7a010000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c016e7a010000"
    assert response == expected_response


def test__roundtrip_opt_record(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_record",
        canister_argument="4449444c026e016c02b79cba840871b89cba84087a0100010568656c6c6f1000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c026e016c02b79cba840871b89cba84087a0100010568656c6c6f1000"
    )
    assert response == expected_response


def test__roundtrip_opt_vec_nat16(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_vec_nat16",
        canister_argument="4449444c026e016d7a01000103650066006700",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026e016d7a01000103650066006700"
    assert response == expected_response


def test__roundtrip_opt_vec_nat16_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_vec_nat16",
        canister_argument="4449444c026d7a6e0001010103650066006700",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026e016d7a01000103650066006700"
    assert response == expected_response


def test__roundtrip_opt_record_no_value(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_record_no_value",
        canister_argument="4449444c0000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c0000"
    assert response == expected_response


def test__roundtrip_opt_variant_ok(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_variant_ok",
        canister_argument="4449444c026e016b01bc8a017f01000100",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026e016b01bc8a017f01000100"
    assert response == expected_response


def test__roundtrip_opt_variant_ok_no_value(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_variant_ok_no_value",
        canister_argument="4449444c0000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c0000"
    assert response == expected_response


def test__roundtrip_opt_variant_err(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_variant_err",
        canister_argument="4449444c026e016b01c5fed2017101000100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026e016b01c5fed2017101000100054572726f72"
    assert response == expected_response


def test__roundtrip_opt_variant_err_no_value(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_variant_err_no_value",
        canister_argument="4449444c0000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c0000"
    assert response == expected_response


def test__roundtrip_opt_record_variant(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_record_variant",
        canister_argument="4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01fc9cba84087c0100010568656c6c6f001003627965",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01fc9cba84087c0100010568656c6c6f001003627965"
    assert response == expected_response


# def test__roundtrip_opt_record_variant_no_value_1(
# network: str, principal: str
# ) -> None:
# response = call_canister_api(
# icp_yaml_path=ICP_YAML_PATH,
# canister_name=CANISTER_NAME,
# canister_method="roundtrip_opt_record_variant_no_value",
# canister_argument="4449444c026e016c01b69cba8408710100010757726f6e674964",
# canister_input="raw",
# canister_output="raw",
# network=network,
# )
# expected_response = "4449444c0000"
# assert response == expected_response


# def test__roundtrip_opt_record_variant_no_value_2(
# network: str, principal: str
# ) -> None:
# response = call_canister_api(
# icp_yaml_path=ICP_YAML_PATH,
# canister_name=CANISTER_NAME,
# canister_method="roundtrip_opt_record_variant_no_value",
# canister_argument="4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01b4bcb8e10f7c0100010568656c6c6f001003627965",
# canister_input="raw",
# canister_output="raw",
# network=network,
# )
# expected_response = "4449444c0000"
# assert response == expected_response


def test__roundtrip_opt_vec_record(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_vec_record",
        canister_argument="4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533"
    assert response == expected_response


def test__roundtrip_opt_vec_record_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_vec_record",
        canister_argument="4449444c096c02b79cba840801b89cba8408016d716c006c02b79cba840871b89cba8408716d036c02b79cba840871b89cba8408716c02b79cba840871b89cba8408716c02b79cba840871b89cba8408716e04010801030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533"
    assert response == expected_response


def test__roundtrip_opt_all_raw(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_opt_all",
        canister_argument="4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f0000000101020203030404050506060707080809090a0a0b0b0c0c0d0d0e0e01010100000165000166000167000001680000000001690000000000000000019b7f00019a000199ff000198ffffff000197ffffffffffffff0001ae4781bf000152b81e85eb51f0bf00010948656c6c6f203130310001011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d60200",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f0000000101020203030404050506060707080809090a0a0b0b0c0c0d0d0e0e01010100000165000166000167000001680000000001690000000000000000019b7f00019a000199ff000198ffffff000197ffffffffffffff0001ae4781bf000152b81e85eb51f0bf00010948656c6c6f203130310001011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d60200"
    assert response == expected_response


def test__roundtrip_record(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record",
        canister_argument='(record {"name" = "C++ Developer"; "secret float64" = 0.01 : float64; "secret int" = 11 : int;})',
        network=network,
    )
    # Sometimes we see slightly different quotation. Just strip it out before assert
    # icp-cli pretty-prints records over several lines, so flatten it as well.
    expected_response = '( record { "secret float64" = 0.01 : float64; greeting = "Hello C++ Developer!"; "secret int" = 11 : int; message = "Your secret numbers are:"; }, )'
    assert flatten_candid_text(response).replace('"', "") == expected_response.replace(
        '"', ""
    )


def test__roundtrip_record_record_record_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_record_record",
        canister_argument="4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531"
    )
    assert response == expected_response


def test__roundtrip_record_record_record_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_record_record",
        canister_argument="4449444c036c01b4c39bb804716c01b3c39bb804006c01b2c39bb8040101020676616c756531",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531"
    )
    assert response == expected_response


def test__roundtrip_record_record_record_3(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_record_record",
        canister_argument="4449444c046c006c01b4c39bb804716c01b3c39bb804016c01b2c39bb8040201030676616c756531",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531"
    )
    assert response == expected_response


def test__roundtrip_record_vec_text_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_vec_text",
        canister_argument="4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e"
    assert response == expected_response


def test__roundtrip_record_vec_text_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_vec_text",
        canister_argument="4449444c036c006d716c02e287dcfd0401c89f92b409010102020348315603483256020348314e0348324e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e"
    assert response == expected_response


# ------------------------------------------------------------------------
# Record with Opt fields
def test__roundtrip_record_opt_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c036c02b79cba840801b99cba8408026e7a6e71027b0001011000010568656c6c6f",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_2a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c026c02b79cba840801b99cba8408016e7f027b00020101",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_2b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c016c00027b0002",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_3a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c036c02b79cba840801b99cba8408026e7a6e7f027b000301100001",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_3b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c026c01b79cba8408016e7a027b0003011000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_4a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c036c02b79cba840801b99cba8408026e7f6e71027b000401010568656c6c6f",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_4b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c026c01b99cba8408016e71027b0004010568656c6c6f",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


# ------------------------------------------------------------------------
# Record with Opt Variant fields
def test__roundtrip_record_opt_variant_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171027b000101000100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_2a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c026c02b79cba840801b99cba8408016e7f027b00020101",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_2b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c016c00027b0002",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_3a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c046c02b79cba840801b99cba8408036e026b01bc8a017f6e7f027b0003010001",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_3b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c036c01b79cba8408016e026b01bc8a017f027b00030100",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_4a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c046c02b79cba840801b99cba8408026e7f6e036b01c5fed20171027b0004010100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


def test__roundtrip_record_opt_variant_4b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt_variant",
        canister_argument="4449444c036c01b99cba8408016e026b01c5fed20171027b00040100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72"
    assert response == expected_response


# ------------------------------------------------------------------------
# Record with Vec Record field (headers of http_request)
def test__roundtrip_record_vec_record_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_vec_record",
        canister_argument="4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e"
    assert response == expected_response


def test__roundtrip_record_vec_record_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_vec_record",
        canister_argument="4449444c096c02f1fee18d0301cbe4fdc704016d716c006c02f1fee18d0371cbe4fdc704716d036c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc704716c01c6a4a1980604010803034831560348314e034832560348324e034833560348334e",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e"
    assert response == expected_response


# Record with Vec Record field (headers of http_request)
def test__roundtrip_http_headers(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_http_headers",
        canister_argument="4449444c036c01c6a4a19806016d026c020071017101000704686f73742735756772762d7a716161612d61616161672d6163666e612d6361692e7261772e696370302e696f09782d7265616c2d69700d32312e39382e3234312e3234350f782d666f727761726465642d666f720d32312e39382e3234312e32343511782d666f727761726465642d70726f746f0568747470730c782d726571756573742d69642464396234316462342d346539372d383237362d313466312d3664623764303037623537640a757365722d6167656e740b6375726c2f372e38312e3006616363657074032a2f2a",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036c01c6a4a19806016d026c020071017101000704686f73742735756772762d7a716161612d61616161672d6163666e612d6361692e7261772e696370302e696f09782d7265616c2d69700d32312e39382e3234312e3234350f782d666f727761726465642d666f720d32312e39382e3234312e32343511782d666f727761726465642d70726f746f0568747470730c782d726571756573742d69642464396234316462342d346539372d383237362d313466312d3664623764303037623537640a757365722d6167656e740b6375726c2f372e38312e3006616363657074032a2f2a"
    assert response == expected_response


# ------------------------------------------------------------------------
# Variant
def test__roundtrip_variant_ok(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant_ok",
        canister_argument="4449444c016b01bc8a017f010000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c016b01bc8a017f010000"
    assert response == expected_response


def test__roundtrip_variant_err(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant_err",
        canister_argument="4449444c016b01c5fed20171010000054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c016b01c5fed20171010000054572726f72"
    assert response == expected_response


def test__roundtrip_variant_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant",
        canister_argument="4449444c046b01bc8a017f6b01c5fed2017a6b01bc8a01716b01c5fed2017106000102010203000094010008416c6c20676f6f6400f4010008416c6c20676f6f6400054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72"
    assert response == expected_response


def test__roundtrip_variant_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant",
        canister_argument="4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72"
    assert response == expected_response


def test__roundtrip_variant_3(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant",
        canister_argument="4449444c066b02bc8a017fc5fed2017a6b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed201716b02bc8a0171c5fed2017106000102030405000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72"
    assert response == expected_response


# ------------------------------------------------------------------------
# Variant with Opt field
def test__roundtrip_variant_opt_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant_opt",
        canister_argument="4449444c026b01c5fed201016e71027b00010001054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026b01c5fed201016e7101000001054572726f72"
    assert response == expected_response


def test__roundtrip_variant_opt_2a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_variant_opt",
        canister_argument="4449444c026b01c5fed201016e7f027b00020001",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026b01c5fed201016e7101000001054572726f72"
    assert response == expected_response


# ----------------------------------------------------------------------------------
# Forward Compatibility testing  (Additional Opts)
def test__roundtrip_bool_true_w_opt_1(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c016e7f037e0000010101",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_2(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c026e716e7b037e0001010107657874726120310165",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_3(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c036e016c02b79cba84087ab89cba8408716e7b037e0002010110000266320165",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_4(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c046e016b01bc8a017f6e036b01c5fed20171037e00020101000100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_5(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c046e016b01c5fed201716e036b01bc8a017f037e0002010100054572726f720100",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_6(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c086e016c01b79cba8408716e036b01c5fed201716e056b01bc8a017f6e076c01b89cba840871057e0002040601010568656c6c6f0100054572726f7201000103627965",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_7(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c0c6e016c0100026e036b01b79cba8408716e056b01c5fed201716e076b01bc8a017f6e096c01000a6e0b6b01b89cba840871057e00040608010101000568656c6c6f0100054572726f72010001010003627965",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_8(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c066e016b01c5fed201026e036b01c5fed201716e056b01bc8a017f047e0004000101000100054572726f72010001000100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_9(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c086e016c0100026e036b01c5fed201046e056b01c5fed201716e076b01bc8a017f057e00040600010101000100054572726f720100054572726f7201000101000100054572726f72",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_10(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c026e016d7a037e00000101036500660067000103650066006700",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_11(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c036e016d026c02b79cba840871b89cba840871037e00000101030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f32046279653301030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f320462796533",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_bool_true_w_opt_12(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_bool_true",
        canister_argument="4449444c046e016d026c03b79cba840871b89cba840803b99cba8408716b01fc9cba84087c037e00000101030668656c6c6f31000104627965310668656c6c6f32000204627965320668656c6c6f320002046279653201030668656c6c6f31000104627965310668656c6c6f32000204627965320668656c6c6f3200020462796532",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c00017e01"
    assert response == expected_response


def test__roundtrip_record_opt_1_fwc_a(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c036c05b69cba840801b79cba840802b89cba840801b99cba840801ba9cba8408016e716e7a027b000101097374617274206f7074011000010a6d6964646c65206f7074010568656c6c6f0107656e64206f7074",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_record_opt_1_fwc_b(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record_opt",
        canister_argument="4449444c046c05b69cba840801b79cba840802b89cba840801b99cba840803ba9cba8408016e7f6e7a6e71027b00010101100001010568656c6c6f01",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = (
        "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f"
    )
    assert response == expected_response


def test__roundtrip_vec_record_w_opts(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_vec_record",
        canister_argument="4449444c036d016c05e1bde70202f1fee18d03718094ebdc0302cbe4fdc70471b49f92b409026e710100030109626567696e206f707403483156010a6d6964646c65206f70740348314e0107656e64206f70740109626567696e206f707403483256010a6d6964646c65206f70740348324e0107656e64206f70740109626567696e206f707403483356010a6d6964646c65206f70740348334e0107656e64206f7074",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    expected_response = "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e"
    assert response == expected_response


# ----------------------------------------------------------------------------------
# Trap testing
#
# Verify that a Deserialization traps if the number of arguments is wrong
def test__trap_wrong_number_of_args(network: str, principal: str) -> None:
    """Verify that a Deserialization traps if the number of arguments is wrong"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="trap_wrong_number_of_args",
        # '()', where '(bool)' is expected. Additional arguments, as in
        # '(true, true)', are skipped, as the spec says
        canister_argument="4449444c0000",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert "Failed call to api" in response


# Verify that a canister traps if from_wire is called more than once
def test__trap_multiple_calls_from_wire(network: str, principal: str) -> None:
    """Verify that api traps if from_wire is called more than once"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="trap_multiple_calls_from_wire",
        canister_argument="4449444c00017e01",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert "Failed call to api" in response


# Verify that a canister traps if to_wire is called more than once
def test__trap_multiple_calls_to_wire(network: str, principal: str) -> None:
    """Verify that api traps if to_wire is called more than once"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="trap_multiple_calls_to_wire",
        canister_argument="4449444c00017e01",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert "Failed call to api" in response


# Verify that a record traps if one of the records's id (hash) on wire does not match expected
def test__trap_roundtrip_record(network: str, principal: str) -> None:
    """Verify that a record traps if one of the records's id (hash) on wire does not match expected"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="roundtrip_record",
        canister_argument="4449444c016c03e3d2a2c10172cbe4fdc70471bfce83fe077c01007b14ae47e17a843f0d432b2b20446576656c6f7065720b",
        canister_input="raw",
        canister_output="raw",
        network=network,
    )
    assert "Failed call to api" in response


# CandidTypeVecOf: icp encodes the argument and decodes the reply, so both
# directions are checked against Rust's candid
VEC_OF_ITEMS = (
    '(vec { record { id = 1 : nat64; note = opt "n1"; kind = variant { a }; tags = vec { "x"; "y" }; inner = record { q = "q1" } };'
    ' record { id = 2 : nat64; note = null; kind = variant { b = 300 : nat }; tags = vec {}; inner = record { q = "q2" } } })'
)


def roundtrip_idl(network: str, method: str, argument: str) -> str:
    """Calls method with argument (Candid text), and returns the reply as text"""
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method=method,
        canister_argument=argument,
        canister_output="idl",
        network=network,
    )
    return " ".join(response.split())


def test__roundtrip_vec_of_items(network: str) -> None:
    assert roundtrip_idl(network, "roundtrip_vec_of_items", VEC_OF_ITEMS) == (
        '( vec { record { id = 1 : nat64; kind = variant { a }; note = opt "n1"; tags = vec { "x"; "y" }; inner = record { q = "q1" }; }; record { id = 2 : nat64; kind = variant { b = 300 : nat }; note = null; tags = vec {}; inner = record { q = "q2" }; }; }, )'
    )


def test__roundtrip_vec_of_items_empty(network: str) -> None:
    assert roundtrip_idl(network, "roundtrip_vec_of_items", "(vec {})") == ("(vec {})")


def test__roundtrip_vec_of_variants(network: str) -> None:
    argument = (
        "(vec { variant { i32 = -2147483648 : int32 }; variant { f64 = 1.5 : float64 };"
        " variant { v128 = 340282366920938463463374607431768211455 : nat };"
        ' variant { t = "hi" }; variant { u } })'
    )
    assert roundtrip_idl(network, "roundtrip_vec_of_variants", argument) == (
        '( vec { variant { i32 = -2_147_483_648 : int32 }; variant { f64 = 1.5 : float64 }; variant { v128 = 340_282_366_920_938_463_463_374_607_431_768_211_455 : nat }; variant { t = "hi" }; variant { u }; }, )'
    )


def test__roundtrip_vec_of_nested(network: str) -> None:
    argument = (
        '(vec { record { ts = 10 : nat64; items = vec { record { id = principal "aaaaa-aa"; n = 1 : nat64; m = opt (9 : nat) };'
        ' record { id = principal "2vxsx-fae"; n = 2 : nat64; m = null } } };'
        " record { ts = 20 : nat64; items = vec {} } })"
    )
    assert roundtrip_idl(network, "roundtrip_vec_of_nested", argument) == (
        '( vec { record { ts = 10 : nat64; items = vec { record { m = opt (9 : nat); n = 1 : nat64; id = principal "aaaaa-aa" }; record { m = null; n = 2 : nat64; id = principal "2vxsx-fae" }; }; }; record { ts = 20 : nat64; items = vec {} }; }, )'
    )


def test__roundtrip_vec_of_shared(network: str) -> None:
    argument = "(record { r1 = vec { record { k = opt (1 : nat) } }; r2 = vec {} })"
    assert roundtrip_idl(network, "roundtrip_vec_of_shared", argument) == (
        "(record { r1 = vec { record { k = opt (1 : nat) } }; r2 = vec {} })"
    )
