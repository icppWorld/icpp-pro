#pragma once

#include "wasm_symbol.h"

// The same wasm is deployed three times, as canister_a, canister_b and
// canister_c, so the tests can make calls between canisters. Every method is available on
// both: the "callee" methods are called by the "caller" methods.

// Callee methods
void greet() WASM_SYMBOL_EXPORTED("canister_update greet");
void profile() WASM_SYMBOL_EXPORTED("canister_update profile");
void reject_me() WASM_SYMBOL_EXPORTED("canister_update reject_me");
void trap_me() WASM_SYMBOL_EXPORTED("canister_update trap_me");
void accept_half() WASM_SYMBOL_EXPORTED("canister_update accept_half");
void slow() WASM_SYMBOL_EXPORTED("canister_update slow");
void hold() WASM_SYMBOL_EXPORTED("canister_update hold");
void release() WASM_SYMBOL_EXPORTED("canister_update release");

// Caller methods
void call_greet() WASM_SYMBOL_EXPORTED("canister_update call_greet");
void call_profile() WASM_SYMBOL_EXPORTED("canister_update call_profile");
void call_reject() WASM_SYMBOL_EXPORTED("canister_update call_reject");
void call_trap() WASM_SYMBOL_EXPORTED("canister_update call_trap");
void call_then_trap() WASM_SYMBOL_EXPORTED("canister_update call_then_trap");
void trap_with_guard() WASM_SYMBOL_EXPORTED("canister_update trap_with_guard");
void is_busy() WASM_SYMBOL_EXPORTED("canister_query is_busy");
void two_coroutines() WASM_SYMBOL_EXPORTED("canister_update two_coroutines");
void call_with_cycles()
    WASM_SYMBOL_EXPORTED("canister_update call_with_cycles");
void call_bounded() WASM_SYMBOL_EXPORTED("canister_update call_bounded");
void call_sequence() WASM_SYMBOL_EXPORTED("canister_update call_sequence");
void call_chain() WASM_SYMBOL_EXPORTED("canister_update call_chain");
void call_oneway() WASM_SYMBOL_EXPORTED("canister_update call_oneway");
void task_greet() WASM_SYMBOL_EXPORTED("canister_update task_greet");
void task_nested() WASM_SYMBOL_EXPORTED("canister_update task_nested");
void task_then_trap() WASM_SYMBOL_EXPORTED("canister_update task_then_trap");
void task_not_awaited()
    WASM_SYMBOL_EXPORTED("canister_update task_not_awaited");
void call_all() WASM_SYMBOL_EXPORTED("canister_update call_all");
void call_all_then_trap()
    WASM_SYMBOL_EXPORTED("canister_update call_all_then_trap");
void yield_loop() WASM_SYMBOL_EXPORTED("canister_update yield_loop");
void yield_until_stop()
    WASM_SYMBOL_EXPORTED("canister_update yield_until_stop");
void budget_probe() WASM_SYMBOL_EXPORTED("canister_update budget_probe");
void start_held_call() WASM_SYMBOL_EXPORTED("canister_update start_held_call");
void compute() WASM_SYMBOL_EXPORTED("canister_update compute");
void compute_no_yield()
    WASM_SYMBOL_EXPORTED("canister_update compute_no_yield");
void get_job() WASM_SYMBOL_EXPORTED("canister_query get_job");
void get_run_log() WASM_SYMBOL_EXPORTED("canister_query get_run_log");
void clear_run_log() WASM_SYMBOL_EXPORTED("canister_update clear_run_log");
void get_state() WASM_SYMBOL_EXPORTED("canister_query get_state");

// Composite queries
void greet_q() WASM_SYMBOL_EXPORTED("canister_query greet_q");
void cq_name() WASM_SYMBOL_EXPORTED("canister_composite_query cq_name");
void cq_greet() WASM_SYMBOL_EXPORTED("canister_composite_query cq_greet");
void cq_all() WASM_SYMBOL_EXPORTED("canister_composite_query cq_all");
void cq_all_cycles()
    WASM_SYMBOL_EXPORTED("canister_composite_query cq_all_cycles");
void cq_call_update()
    WASM_SYMBOL_EXPORTED("canister_composite_query cq_call_update");
void call_cq() WASM_SYMBOL_EXPORTED("canister_update call_cq");
void cq_in_callback()
    WASM_SYMBOL_EXPORTED("canister_composite_query cq_in_callback");
void cq_then_trap()
    WASM_SYMBOL_EXPORTED("canister_composite_query cq_then_trap");
void info() WASM_SYMBOL_EXPORTED("canister_update info");
void info_cq() WASM_SYMBOL_EXPORTED("canister_composite_query info_cq");
void cq_via() WASM_SYMBOL_EXPORTED("canister_composite_query cq_via");
void timer_call() WASM_SYMBOL_EXPORTED("canister_update timer_call");
void timer_result() WASM_SYMBOL_EXPORTED("canister_query timer_result");
