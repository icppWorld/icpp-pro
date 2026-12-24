#pragma once

#include "wasm_symbol.h"

// The management canister helpers (ic_management.h), each making its call
void raw_rand() WASM_SYMBOL_EXPORTED("canister_update raw_rand");
void seed_wasi_random()
    WASM_SYMBOL_EXPORTED("canister_update seed_wasi_random");
void wasi_random() WASM_SYMBOL_EXPORTED("canister_query wasi_random");
void create_canister() WASM_SYMBOL_EXPORTED("canister_update create_canister");
void status_with_timeout()
    WASM_SYMBOL_EXPORTED("canister_update status_with_timeout");
void create_with_timeout()
    WASM_SYMBOL_EXPORTED("canister_update create_with_timeout");
void canister_status() WASM_SYMBOL_EXPORTED("canister_update canister_status");
void ecdsa() WASM_SYMBOL_EXPORTED("canister_update ecdsa");
void schnorr() WASM_SYMBOL_EXPORTED("canister_update schnorr");
void vetkd() WASM_SYMBOL_EXPORTED("canister_update vetkd");
void invalid_key() WASM_SYMBOL_EXPORTED("canister_update invalid_key");
void http_get() WASM_SYMBOL_EXPORTED("canister_update http_get");
void transform() WASM_SYMBOL_EXPORTED("canister_query transform");
void cost_http_v2() WASM_SYMBOL_EXPORTED("canister_query cost_http_v2");
void echo_vec_blob() WASM_SYMBOL_EXPORTED("canister_query echo_vec_blob");

// The lifecycle helpers (lifecycle.cpp)
void update_settings() WASM_SYMBOL_EXPORTED("canister_update update_settings");
void start_child() WASM_SYMBOL_EXPORTED("canister_update start_child");
void stop_child() WASM_SYMBOL_EXPORTED("canister_update stop_child");
void delete_child() WASM_SYMBOL_EXPORTED("canister_update delete_child");
void deposit_child() WASM_SYMBOL_EXPORTED("canister_update deposit_child");
void canister_status_full()
    WASM_SYMBOL_EXPORTED("canister_update canister_status_full");
void ecdsa_r1() WASM_SYMBOL_EXPORTED("canister_update ecdsa_r1");

// The code helpers (code.cpp)
void install_child() WASM_SYMBOL_EXPORTED("canister_update install_child");
void upload_chunk_child()
    WASM_SYMBOL_EXPORTED("canister_update upload_chunk_child");
void upload_big_chunk_child()
    WASM_SYMBOL_EXPORTED("canister_update upload_big_chunk_child");
void stored_chunks_child()
    WASM_SYMBOL_EXPORTED("canister_update stored_chunks_child");
void clear_chunks_child()
    WASM_SYMBOL_EXPORTED("canister_update clear_chunks_child");
void install_chunked_child()
    WASM_SYMBOL_EXPORTED("canister_update install_chunked_child");
void uninstall_child() WASM_SYMBOL_EXPORTED("canister_update uninstall_child");
void metadata_child() WASM_SYMBOL_EXPORTED("canister_update metadata_child");
void info_child() WASM_SYMBOL_EXPORTED("canister_update info_child");

// The snapshot helpers (snapshots.cpp)
void take_snapshot_child()
    WASM_SYMBOL_EXPORTED("canister_update take_snapshot_child");
void load_snapshot_child()
    WASM_SYMBOL_EXPORTED("canister_update load_snapshot_child");
void list_snapshots_child()
    WASM_SYMBOL_EXPORTED("canister_update list_snapshots_child");
void delete_snapshot_child()
    WASM_SYMBOL_EXPORTED("canister_update delete_snapshot_child");
void snapshot_metadata_child()
    WASM_SYMBOL_EXPORTED("canister_update snapshot_metadata_child");
void read_snapshot_data_child()
    WASM_SYMBOL_EXPORTED("canister_update read_snapshot_data_child");
void upload_snapshot_data_child()
    WASM_SYMBOL_EXPORTED("canister_update upload_snapshot_data_child");
void copy_snapshot_child()
    WASM_SYMBOL_EXPORTED("canister_update copy_snapshot_child");

// The observability helpers (observability.cpp)
void logs_child() WASM_SYMBOL_EXPORTED("canister_update logs_child");
void metrics_child() WASM_SYMBOL_EXPORTED("canister_update metrics_child");
void subnet_info_of() WASM_SYMBOL_EXPORTED("canister_update subnet_info_of");
void subnet_metrics_of()
    WASM_SYMBOL_EXPORTED("canister_update subnet_metrics_of");
void node_metrics_of() WASM_SYMBOL_EXPORTED("canister_update node_metrics_of");

// The outcall and provisional helpers (outcalls.cpp)
void flexible_get() WASM_SYMBOL_EXPORTED("canister_update flexible_get");
void http_get_v2() WASM_SYMBOL_EXPORTED("canister_update http_get_v2");
void provisional_create()
    WASM_SYMBOL_EXPORTED("canister_update provisional_create");
void provisional_top_up()
    WASM_SYMBOL_EXPORTED("canister_update provisional_top_up");
