#pragma once

#include <cstdint>

#include "wasm_symbol.h"

// Counters and ids exposed for the native test driver to inspect directly,
// without round-tripping through Candid.
extern uint64_t g_one_shot_count;
extern uint64_t g_recurring_count;
extern uint64_t g_inline_count;

void canister_init() WASM_SYMBOL_EXPORTED("canister_init");

void start_one_shot() WASM_SYMBOL_EXPORTED("canister_update start_one_shot");
void start_recurring() WASM_SYMBOL_EXPORTED("canister_update start_recurring");
void start_recurring_inline()
    WASM_SYMBOL_EXPORTED("canister_update start_recurring_inline");
void start_trapping_one_shot()
    WASM_SYMBOL_EXPORTED("canister_update start_trapping_one_shot");
void start_trapping_recurring()
    WASM_SYMBOL_EXPORTED("canister_update start_trapping_recurring");
void start_recurring_and_trapping_inline()
    WASM_SYMBOL_EXPORTED("canister_update start_recurring_and_trapping_inline");
void fill_call_queue() WASM_SYMBOL_EXPORTED("canister_update fill_call_queue");
void start_filling_call_queue()
    WASM_SYMBOL_EXPORTED("canister_update start_filling_call_queue");
void release_call_queue()
    WASM_SYMBOL_EXPORTED("canister_update release_call_queue");
void is_call_queue_full()
    WASM_SYMBOL_EXPORTED("canister_query is_call_queue_full");
void stop_timer() WASM_SYMBOL_EXPORTED("canister_update stop_timer");
void reset_counts() WASM_SYMBOL_EXPORTED("canister_update reset_counts");

void get_one_shot_count()
    WASM_SYMBOL_EXPORTED("canister_query get_one_shot_count");
void get_recurring_count()
    WASM_SYMBOL_EXPORTED("canister_query get_recurring_count");
void get_inline_count() WASM_SYMBOL_EXPORTED("canister_query get_inline_count");
void get_timer_count() WASM_SYMBOL_EXPORTED("canister_query get_timer_count");
