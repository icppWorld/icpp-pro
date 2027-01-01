"""Test canister APIs for canister_timers.

First deploy the canister, then run:

$ pytest --network=[local/ic]
"""

# pylint: disable=missing-function-docstring, unused-import, wildcard-import, unused-wildcard-import

import re
import time
from pathlib import Path
from typing import Callable

import pytest

from icpp.smoketest import call_canister_api

ICP_YAML_PATH = Path(__file__).parent / "../icp.yaml"
CANISTER_NAME = "my_canister"


def _parse_nat64(response: str) -> int:
    # Candid output looks like: "(123 : nat64)"  — possibly with underscores
    # in the integer literal for grouping.
    m = re.search(r"\(\s*([0-9_]+)\s*:\s*nat64\s*\)", response)
    if not m:
        pytest.fail(f"could not parse nat64 from response: {response!r}")
    return int(m.group(1).replace("_", ""))


def _parse_bool(response: str) -> bool:
    # Candid `(bool)` reply renders as exactly "(true)" or "(false)" (with
    # optional surrounding whitespace). A substring check on "true" / "false"
    # would also match unrelated text in error responses, so anchor the match.
    m = re.search(r"\(\s*(true|false)\s*\)", response)
    if not m:
        pytest.fail(f"could not parse bool from response: {response!r}")
    return m.group(1) == "true"


def _call(network: str, method: str, argument: str = "()") -> str:
    return call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method=method,
        canister_argument=argument,
        network=network,
    )


def _get_count(network: str, method: str) -> int:
    return _parse_nat64(_call(network, method))


def _poll_count(
    network: str,
    method: str,
    predicate: Callable[[int], bool],
    timeout_s: float = 10.0,
    interval_s: float = 0.2,
) -> int:
    """Repeatedly query a `() -> (nat64) query` method until `predicate(count)`
    returns True or the deadline is reached. Returns the last observed count.

    Avoids fixed sleeps that have to be tuned to the slowest realistic
    replica. CI pytest runs on shared infrastructure where a 3 s sleep can
    be both flaky-too-short on a busy box and wasteful on a quiet one;
    polling adapts."""
    deadline = time.time() + timeout_s
    count = 0
    while time.time() < deadline:
        count = _get_count(network, method)
        if predicate(count):
            return count
        time.sleep(interval_s)
    return count


def _reset(network: str) -> None:
    _call(network, "reset_counts")


def test__one_shot_fires(network: str, principal: str) -> None:
    _reset(network)

    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="start_one_shot",
        network=network,
    )
    timer_id = _parse_nat64(response)
    assert timer_id > 0

    count = _poll_count(network, "get_one_shot_count", lambda c: c >= 1)
    assert count == 1, f"one-shot did not fire (count={count})"


def test__recurring_fires_and_can_be_cancelled(network: str, principal: str) -> None:
    _reset(network)

    # Schedule a recurring timer with period 1s.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="start_recurring",
        canister_argument="(1_000_000_000 : nat64)",
        network=network,
    )
    timer_id = _parse_nat64(response)
    assert timer_id > 0

    # Poll until we observe at least 3 firings (or hit the deadline).
    after_three = _poll_count(
        network, "get_recurring_count", lambda c: c >= 3, timeout_s=15.0
    )
    assert after_three >= 3, f"expected >=3 firings, got {after_three}"

    # Cancel.
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="stop_timer",
        canister_argument=f"({timer_id} : nat64)",
        network=network,
    )
    assert _parse_bool(response) is True

    def recurring_count() -> int:
        return _parse_nat64(
            call_canister_api(
                icp_yaml_path=ICP_YAML_PATH,
                canister_name=CANISTER_NAME,
                canister_method="get_recurring_count",
                network=network,
            )
        )

    # The baseline is read after the cancel returned: on a slow runner the
    # timer keeps firing while the cancel call is in flight.
    at_cancel = recurring_count()
    assert at_cancel >= after_three

    # Quietness check still requires a wall-clock wait — there's no faster
    # way to be sure something *isn't* happening — but we keep it short and
    # allow at most one additional in-flight firing tick that may have been
    # in the pipeline when cancel landed.
    time.sleep(2.5)
    after_cancel = recurring_count()
    assert after_cancel <= at_cancel + 1, (
        f"recurring did not stop after cancel: "
        f"at_cancel={at_cancel}, after_cancel={after_cancel}"
    )


def test__cancel_unknown_returns_false(network: str, principal: str) -> None:
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="stop_timer",
        canister_argument="(999_999 : nat64)",
        network=network,
    )
    assert _parse_bool(response) is False


def test__reset_counts_cancels_recurring_timer(network: str, principal: str) -> None:
    """Leak-proof reset (commit 4): reset_counts now cancels every
    registered timer in addition to zeroing counters. After reset, a
    previously-registered recurring timer must NOT continue to fire."""
    _reset(network)

    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="start_recurring",
        canister_argument="(1_000_000_000 : nat64)",
        network=network,
    )
    timer_id = _parse_nat64(response)
    assert timer_id > 0

    initial_count = _poll_count(
        network, "get_recurring_count", lambda c: c >= 2, timeout_s=10.0
    )
    assert initial_count >= 2, (
        f"recurring timer was not firing; expected >=2 ticks within poll window, "
        f"got {initial_count}"
    )

    # reset_counts now also calls IC_API::cancel_all_timers().
    call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="reset_counts",
        network=network,
    )

    # Quietness check: wait long enough that, if the timer leaked, the
    # count would advance. Fixed sleep is the right shape here — we're
    # asserting non-occurrence, not waiting for an event.
    time.sleep(3.0)
    after_reset_count = _parse_nat64(
        call_canister_api(
            icp_yaml_path=ICP_YAML_PATH,
            canister_name=CANISTER_NAME,
            canister_method="get_recurring_count",
            network=network,
        )
    )
    assert after_reset_count == 0, (
        f"recurring timer leaked across reset: count grew to "
        f"{after_reset_count} after reset_counts"
    )


def _start(network: str, method: str, argument: str = "()") -> int:
    timer_id = _parse_nat64(_call(network, method, argument))
    assert timer_id > 0
    return timer_id


def test__trapping_callback_does_not_stop_the_other_timers(
    network: str, principal: str
) -> None:
    """A callback that traps rolls back only its own message. In icpp-pro 7.5.0
    it stopped every timer of the canister."""
    _reset(network)
    _start(network, "start_recurring", "(1_000_000_000 : nat64)")
    _start(network, "start_trapping_one_shot")

    # The trapped one-shot is dropped: only the recurring timer is left
    timers = _poll_count(network, "get_timer_count", lambda c: c == 1)
    assert timers == 1, f"the trapped one-shot is still registered ({timers})"
    dropped_at = _get_count(network, "get_recurring_count")
    count = _poll_count(
        network, "get_recurring_count", lambda c: c >= dropped_at + 3, timeout_s=20.0
    )
    assert count >= dropped_at + 3, f"stuck at {count} after the one-shot trapped"

    # A recurring timer that always traps, next to it, stays registered
    _start(network, "start_trapping_recurring", "(1_000_000_000 : nat64)")
    count = _get_count(network, "get_recurring_count")
    later = _poll_count(
        network, "get_recurring_count", lambda c: c >= count + 4, timeout_s=20.0
    )
    assert later >= count + 4, f"stuck at {later} next to a trapping recurring timer"
    assert _poll_count(network, "get_timer_count", lambda c: c == 2) == 2
    _reset(network)


def test__inline_callback_fires(network: str, principal: str) -> None:
    _reset(network)
    _start(network, "start_recurring_inline", "(1_000_000_000 : nat64)")
    count = _poll_count(network, "get_inline_count", lambda c: c >= 3, timeout_s=15.0)
    assert count >= 3, f"expected >=3 inline firings, got {count}"
    _reset(network)


def test__trapping_inline_callback_stops_all_until_cancelled(
    network: str, principal: str
) -> None:
    """The limit of the opt-out, and the documented way to recover."""
    _reset(network)
    timer_id = _start(
        network, "start_recurring_and_trapping_inline", "(1_000_000_000 : nat64)"
    )
    count = _poll_count(network, "get_recurring_count", lambda c: c >= 1, timeout_s=5.0)
    assert count == 0, f"expected no firing next to a trapping inline one, got {count}"

    call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="stop_timer",
        canister_argument=f"({timer_id} : nat64)",
        network=network,
    )
    count = _poll_count(
        network, "get_recurring_count", lambda c: c >= 2, timeout_s=15.0
    )
    assert count >= 2, f"the other timer did not recover, count {count}"
    _reset(network)


def test__refused_timer_call_is_retried(network: str, principal: str) -> None:
    """The IC refuses the call that runs a timer's callback while the canister has
    too many calls to itself open. The timer is kept, and tried again later."""
    if network != "local":
        pytest.skip("tops up the canister, which only a local network allows")
    _reset(network)
    try:
        assert _parse_bool(_call(network, "start_filling_call_queue"))
        deadline = time.time() + 90
        while not _parse_bool(_call(network, "is_call_queue_full")):
            assert time.time() < deadline, "the IC did not refuse a call"
            time.sleep(0.5)

        # The inline timer, due after the one-shot, makes no call. Once it has
        # fired, the one-shot was due too, and its call was refused
        _start(network, "start_one_shot")
        _start(network, "start_recurring_inline", "(1_000_000_000 : nat64)")
        fired = _poll_count(
            network, "get_inline_count", lambda c: c >= 2, timeout_s=30.0
        )
        assert fired >= 2, f"the timers were not dispatched, count {fired}"
        assert _parse_bool(_call(network, "is_call_queue_full"))
        assert _get_count(network, "get_one_shot_count") == 0
        assert _get_count(network, "get_timer_count") == 2
    finally:
        _call(network, "release_call_queue")

    # Tried again 10 s after the refusal
    count = _poll_count(network, "get_one_shot_count", lambda c: c >= 1, timeout_s=60.0)
    assert count == 1, f"the refused one-shot did not run, count {count}"
    _reset(network)


def test__timer_method_refuses_other_callers(network: str, principal: str) -> None:
    # Also the controller: the method is only for the canister itself
    response = call_canister_api(
        icp_yaml_path=ICP_YAML_PATH,
        canister_name=CANISTER_NAME,
        canister_method="__icpp_timer",
        network=network,
    )
    assert "only the canister itself may call it" in response, response
