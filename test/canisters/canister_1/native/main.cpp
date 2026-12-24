// Main entry point for a native debug executable.
// Build it with: `icpp build-native` from the parent folder where 'icpp.toml' resides

#include "main.h"

#include <iostream>

#include "../src/my_canister.h"

// The Mock IC
#include "current_entry.h"
#include "global.h"
#include "ic0.h"
#include "ic_api.h"
#include "icpp_hooks.h"
#include "mock_ic.h"
#include "vec_bytes.h"

// Native-only scenarios for the 128-bit cycles & certified-data APIs. Not
// canister exports - they drive IC_API through entry points & mock state
// that an ingress message cannot.
static void native_cycles_accept_flow() {
  IC_API ic_api(CanisterUpdate{"native_cycles_accept_flow"}, false);
  if (ic_api.get_msg_cycles_available() != 5000)
    ICPP_HOOKS::trap("available != 5000");
  if (ic_api.accept_msg_cycles(2000) != 2000)
    ICPP_HOOKS::trap("accepted != 2000");
  if (ic_api.get_msg_cycles_available() != 3000)
    ICPP_HOOKS::trap("available != 3000 after accept");
  ic_api.to_wire();
}

static void native_refunded_in_reject_callback() {
  IC_API ic_api(CanisterRejectCallback{"native_refunded_in_reject_callback"},
                false);
  if (ic_api.get_msg_cycles_refunded() != 750)
    ICPP_HOOKS::trap("refunded != 750");
  ic_api.to_wire();
}

// The deprecated store_string_orthogonal: the terminator goes right after the
// copied string, inside the allocation
// A vec record whose field is a blob: '(vec record { b : blob })' -> '(vec blob)'
static void native_vec_record_blob() {
  IC_API ic_api(CanisterQuery{"native_vec_record_blob"}, false);
  std::vector<std::vector<uint8_t>> blobs;
  CandidTypeRecord r_in;
  r_in.append("b", CandidTypeVecBlob{&blobs});
  ic_api.from_wire(CandidTypeVecRecord{&r_in});
  ic_api.to_wire(CandidTypeVecBlob{blobs});
}

static void native_store_string_orthogonal() {
  IC_API ic_api(CanisterUpdate{"native_store_string_orthogonal"}, false);
  char *p_data = nullptr;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  ic_api.store_string_orthogonal("abc", &p_data);
  ic_api.store_string_orthogonal("de", &p_data);
#pragma clang diagnostic pop
  if (std::string(p_data) != "de") ICPP_HOOKS::trap("stored string != de");
  delete[] p_data;
  ic_api.to_wire();
}

static void native_refunded_from_update() {
  IC_API ic_api(CanisterUpdate{"native_refunded_from_update"}, false);
  (void)ic_api.get_msg_cycles_refunded(); // must trap: wrong entry point
}

static void native_certified_data_33_bytes() {
  IC_API ic_api(CanisterUpdate{"native_certified_data_33_bytes"}, false);
  std::vector<uint8_t> data(33, 0xab);
  ic_api.set_certified_data(data); // must trap: max 32 bytes
}

static void native_get_certificate_from_update() {
  IC_API ic_api(CanisterUpdate{"native_get_certificate_from_update"}, false);
  (void)ic_api.get_data_certificate(); // must trap: only valid in a query
}

// Step-02b scenarios: entry-context retrofit of the pre-existing wrappers.
// The constructor must only read what the replica provides per entry point,
// so constructing IC_API in pre_upgrade / reject-callback / cleanup entries
// (no msg_arg_data there) must not trap.
static void native_ctor_pre_upgrade() {
  IC_API ic_api(CanisterPreUpgrade{"native_ctor_pre_upgrade"}, false);
  (void)ic_api.get_caller(); // caller IS available in G
}

static void native_ctor_reject_callback() {
  IC_API ic_api(CanisterRejectCallback{"native_ctor_reject_callback"}, false);
  ic_api.to_wire(); // Rt may reply
}

static void native_ctor_cleanup_callback() {
  IC_API ic_api(CanisterCleanupCallback{"native_ctor_cleanup_callback"}, false);
}

// The IC provides msg_caller in heartbeat/timer entries - get_caller() must
// return the real caller there, not a silent default principal.
static void native_caller_in_heartbeat() {
  IC_API ic_api(CanisterHeartbeat{"native_caller_in_heartbeat"}, false);
  if (ic_api.get_caller().get_text() !=
      "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae")
    ICPP_HOOKS::trap("get_caller in heartbeat != mock caller");
}

// The timer family reaches ic0.global_timer_set, which the IC refuses in
// query / inspect_message entries - the guards must trap.
static void native_set_timer_from_query() {
  IC_API ic_api(CanisterQuery{"native_set_timer_from_query"}, false);
  (void)IC_API::set_timer(1000000000, []() {});
}

// Item by item what the IC refuses once a call was answered, and what it rolls
// back when the message traps
static void native_raw_reply() {
  const uint8_t empty[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append((uintptr_t)empty, sizeof(empty));
  ic0_msg_reply();
}
static void native_raw_reject() { ic0_msg_reject((uintptr_t)"no", 2); }
static void native_append_after_reply() {
  native_raw_reply();
  const uint8_t more[] = {1};
  ic0_msg_reply_data_append((uintptr_t)more, sizeof(more)); // must trap
}
static void native_reply_after_reject() {
  native_raw_reject();
  ic0_msg_reply(); // must trap
}
static void native_reject_after_reply() {
  native_raw_reply();
  native_raw_reject(); // must trap
}
// A oneway call with cycles, by hand: no callbacks
static void native_oneway_call() {
  const uint8_t callee[] = {0, 0, 0, 0, 0, 0, 0, 2, 1, 1}; // another canister
  const char *method = "native_oneway";
  ic0_call_new((uintptr_t)callee, sizeof(callee), (uintptr_t)method, 13,
               UINT32_MAX, 0, UINT32_MAX, 0);
  ic0_call_cycles_add128(0, 1000);
  if (ic0_call_perform() != 0) ICPP_HOOKS::trap("call_perform failed");
}
// A call with a callback, by hand: IC_API::calls_in_flight does not count it
static void native_raw_callback(uintptr_t) {}
static void native_raw_call_then_trap() {
  const uint8_t callee[] = {0, 0, 0, 0, 0, 0, 0, 2, 1, 1};
  const char *method = "native_raw";
  uintptr_t fun = reinterpret_cast<uintptr_t>(&native_raw_callback);
  ic0_call_new((uintptr_t)callee, sizeof(callee), (uintptr_t)method, 10, fun, 0,
               fun, 0);
  if (ic0_call_perform() != 0) ICPP_HOOKS::trap("call_perform failed");
  ICPP_HOOKS::trap("traps after a raw call");
}
static void native_drain_in_message() { global_mockIC->drain(); }
static void native_oneway_then_reply() {
  native_oneway_call();
  native_raw_reply();
}
static void native_oneway_reply_then_trap() {
  native_oneway_then_reply();
  ICPP_HOOKS::trap("traps after a oneway call and a reply");
}

// Appends the reply (), and does not send it
static void native_appends_no_reply() {
  IC_API ic_api(CanisterQuery{"native_appends_no_reply"}, false);
  const uint8_t empty[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append((uintptr_t)empty, sizeof(empty));
}

// Appends the reply (), and rejects the call: the appended data decodes, so
// the test fails only when the reply that was sent is checked
static void native_rejects() {
  IC_API ic_api(CanisterQuery{"native_rejects"}, false);
  const uint8_t empty[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append((uintptr_t)empty, sizeof(empty));
  const std::string message{"no reply for you"};
  ic0_msg_reject((uintptr_t)message.data(), message.size());
}

// The same, and sends it: the control for native_appends_no_reply
static void native_appends_and_replies() {
  IC_API ic_api(CanisterQuery{"native_appends_and_replies"}, false);
  const uint8_t empty[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append((uintptr_t)empty, sizeof(empty));
  ic0_msg_reply();
}

static void native_cancel_all_timers_from_inspect() {
  IC_API ic_api(CanisterInspectMessage{"native_cancel_all_timers_from_inspect"},
                false);
  IC_API::cancel_all_timers();
}

// A destroyed IC_API must not leave its entry behind: code that constructs
// no IC_API (run right after a query-entry test) skips the guard instead of
// taking a stale query-only trap.
static void native_timers_without_ic_api() {
  uint64_t id = IC_API::set_timer(3600ULL * 1000000000ULL, []() {});
  if (id == 0) ICPP_HOOKS::trap("set_timer returned id 0");
  if (!IC_API::cancel_timer(id)) ICPP_HOOKS::trap("cancel_timer failed");
  IC_API::cancel_all_timers();
}

// Positive control: the timer family keeps working from an update entry.
static void native_timers_from_update() {
  IC_API ic_api(CanisterUpdate{"native_timers_from_update"}, false);
  uint64_t id = IC_API::set_timer(3600ULL * 1000000000ULL, []() {});
  if (id == 0) ICPP_HOOKS::trap("set_timer returned id 0");
  if (!IC_API::cancel_timer(id)) ICPP_HOOKS::trap("cancel_timer failed");
  IC_API::cancel_all_timers();
  ic_api.to_wire();
}

// Step-02e scenarios: the Mock IC refuses ic0 calls where the replica does,
// so the step-02b constructor tests above fail natively if the constructor
// ever reads msg_arg_data again in an entry that has none. These call the
// ic0 functions directly to prove that the mock's refusal itself fires.
static void native_arg_data_size_in_pre_upgrade() {
  IC_API ic_api(CanisterPreUpgrade{"native_arg_data_size_in_pre_upgrade"},
                false);
  (void)ic0_msg_arg_data_size(); // must trap
}

static void native_arg_data_copy_in_pre_upgrade() {
  IC_API ic_api(CanisterPreUpgrade{"native_arg_data_copy_in_pre_upgrade"},
                false);
  uint8_t bytes[6];
  ic0_msg_arg_data_copy(reinterpret_cast<uintptr_t>(bytes), 0,
                        sizeof(bytes)); // must trap
}

static void native_arg_data_size_in_reject_callback() {
  IC_API ic_api(
      CanisterRejectCallback{"native_arg_data_size_in_reject_callback"}, false);
  (void)ic0_msg_arg_data_size(); // must trap
}

static void native_arg_data_size_in_cleanup_callback() {
  IC_API ic_api(
      CanisterCleanupCallback{"native_arg_data_size_in_cleanup_callback"},
      false);
  (void)ic0_msg_arg_data_size(); // must trap
}

static void native_arg_data_size_in_heartbeat() {
  IC_API ic_api(CanisterHeartbeat{"native_arg_data_size_in_heartbeat"}, false);
  (void)ic0_msg_arg_data_size(); // must trap
}

static void native_caller_size_in_start() {
  IC_API ic_api(CanisterStart{"native_caller_size_in_start"}, false);
  (void)ic0_msg_caller_size(); // must trap
}

static void native_canister_self_size_in_start() {
  IC_API ic_api(CanisterStart{"native_canister_self_size_in_start"}, false);
  (void)ic0_canister_self_size(); // must trap
}

// Positive controls: the same calls where the replica permits them.
static void native_arg_data_size_in_update() {
  IC_API ic_api(CanisterUpdate{"native_arg_data_size_in_update"}, false);
  if (ic0_msg_arg_data_size() != 6)
    ICPP_HOOKS::trap("msg_arg_data_size in update != 6");
  ic_api.to_wire();
}

static void native_caller_size_in_pre_upgrade() {
  IC_API ic_api(CanisterPreUpgrade{"native_caller_size_in_pre_upgrade"}, false);
  if (ic0_msg_caller_size() == 0)
    ICPP_HOOKS::trap("msg_caller_size in pre_upgrade == 0");
}

static void native_arg_data_size_without_ic_api() {
  if (ic0_msg_arg_data_size() != 6)
    ICPP_HOOKS::trap("msg_arg_data_size without IC_API != 6");
}

// canister_start has neither caller nor self: the constructor must skip both.
static void native_ctor_start() {
  IC_API ic_api(CanisterStart{"native_ctor_start"}, false);
}

// Step-03a scenarios: system introspection, subnet, root key & caller info.
static void native_root_key_in_query() {
  IC_API ic_api(CanisterQuery{"native_root_key_in_query"}, false);
  (void)ic_api.get_root_key(); // must trap: a query call is non-replicated
}

static void native_root_key_size_in_query() {
  IC_API ic_api(CanisterQuery{"native_root_key_size_in_query"}, false);
  (void)ic0_root_key_size(); // must trap: the mock refuses it too
}

static void native_root_key_in_replicated_query() {
  IC_API ic_api(CanisterQuery{"native_root_key_in_replicated_query"}, false);
  if (!IC_API::in_replicated_execution())
    ICPP_HOOKS::trap("query set to replicated is not replicated");
  if (ic_api.get_root_key().size() != 133)
    ICPP_HOOKS::trap("root key size != 133");
  ic_api.to_wire();
}

static void native_root_key_copy_out_of_range() {
  IC_API ic_api(CanisterUpdate{"native_root_key_copy_out_of_range"}, false);
  uint8_t bytes[50];
  ic0_root_key_copy(reinterpret_cast<uintptr_t>(bytes), 100,
                    sizeof(bytes)); // must trap: 150 > 133
}

static void native_subnet_self_size_in_start() {
  IC_API ic_api(CanisterStart{"native_subnet_self_size_in_start"}, false);
  (void)ic0_subnet_self_size(); // must trap
}

static void native_canister_version_in_start() {
  IC_API ic_api(CanisterStart{"native_canister_version_in_start"}, false);
  (void)ic_api.get_canister_version(); // must trap
}

static void native_subnet_self() {
  IC_API ic_api(CanisterUpdate{"native_subnet_self"}, false);
  if (ic_api.get_subnet_self().get_text() != MOCKIC_SUBNET_SELF)
    ICPP_HOOKS::trap("subnet_self != MOCKIC_SUBNET_SELF");
  if (ic_api.get_subnet_node_count() != 34)
    ICPP_HOOKS::trap("subnet node count != 34");
  ic_api.to_wire();
}

static void native_canister_stopping() {
  IC_API ic_api(CanisterPostUpgrade{"native_canister_stopping"}, false);
  if (ic_api.get_canister_status() != IC_API::CanisterStatus::Stopping)
    ICPP_HOOKS::trap("canister status != Stopping");
  if (ic_api.get_canister_version() != 7)
    ICPP_HOOKS::trap("canister version != 7");
}

static void native_in_replicated_in_inspect() {
  IC_API ic_api(CanisterInspectMessage{"native_in_replicated_in_inspect"},
                false);
  if (IC_API::in_replicated_execution())
    ICPP_HOOKS::trap("inspect_message is replicated");
}

static void native_performance_counter_bad_type() {
  IC_API ic_api(CanisterUpdate{"native_performance_counter_bad_type"}, false);
  (void)ic0_performance_counter(2); // must trap: unknown counter type
}

static void native_caller_info() {
  IC_API ic_api(CanisterUpdate{"native_caller_info"}, false);
  if (ic_api.get_caller_info_data() != std::vector<uint8_t>{0xca, 0xfe})
    ICPP_HOOKS::trap("caller info data != cafe");
  std::optional<CandidTypePrincipal> signer = ic_api.get_caller_info_signer();
  if (!signer.has_value() || signer->get_text() != MOCKIC_CANISTER_SELF)
    ICPP_HOOKS::trap("caller info signer != MOCKIC_CANISTER_SELF");
  ic_api.to_wire();
}

static void native_caller_info_in_init() {
  IC_API ic_api(CanisterInit{"native_caller_info_in_init"}, false);
  (void)ic_api.get_caller_info_data(); // must trap
}

static void native_caller_info_signer_size_in_heartbeat() {
  IC_API ic_api(
      CanisterHeartbeat{"native_caller_info_signer_size_in_heartbeat"}, false);
  (void)ic0_msg_caller_info_signer_size(); // must trap
}

// Stable memory size scenarios.
// Above 4 GiB only the 64-bit size works: '()' -> '()'
static void native_stable_size_above_4_gib() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  if (IC_API::get_stable_size() != 64 * 1024 + 1) {
    IC_API::trap(std::string(__func__) + ": wrong size");
  }
  ic_api.to_wire();
}

// ic0_stable_grow grows the size both stable_size calls report, from 3
// pages, and fails past 4 GiB: '()' -> '()'
static void native_stable_grow() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  if (ic0_stable_grow(2) != 3 || ic0_stable_size() != 5 ||
      IC_API::get_stable_size() != 5) {
    IC_API::trap(std::string(__func__) + ": did not grow from 3 to 5 pages");
  }
  if (ic0_stable_grow(64 * 1024) != UINT32_MAX || ic0_stable_size() != 5) {
    IC_API::trap(std::string(__func__) + ": grew past 4 GiB");
  }
  ic_api.to_wire();
}

// Step-03b scenarios: environment variables.
static void native_env_vars() {
  IC_API ic_api(CanisterUpdate{"native_env_vars"}, false);
  std::map<std::string, std::string> expected{{"A_NAME", "a value"},
                                              {"B_EMPTY", ""}};
  if (IC_API::get_env_vars() != expected)
    ICPP_HOOKS::trap("get_env_vars != the mock's variables");
  if (IC_API::get_env_var("A_NAME") != std::optional<std::string>("a value"))
    ICPP_HOOKS::trap("get_env_var(A_NAME) != a value");
  if (IC_API::get_env_var("B_EMPTY") != std::optional<std::string>(""))
    ICPP_HOOKS::trap("get_env_var(B_EMPTY) is not an empty value");
  if (IC_API::get_env_var("NOT_SET").has_value())
    ICPP_HOOKS::trap("get_env_var(NOT_SET) has a value");
  ic_api.to_wire();
}

static void native_env_vars_in_start() {
  IC_API ic_api(CanisterStart{"native_env_vars_in_start"}, false);
  (void)IC_API::get_env_vars(); // must trap
}

static void native_env_var_count_in_start() {
  IC_API ic_api(CanisterStart{"native_env_var_count_in_start"}, false);
  (void)ic0_env_var_count(); // must trap: the mock refuses it too
}

static void native_env_var_name_size_out_of_range() {
  IC_API ic_api(CanisterUpdate{"native_env_var_name_size_out_of_range"}, false);
  (void)ic0_env_var_name_size(2); // must trap: 2 variables
}

static void native_env_var_value_size_not_set() {
  IC_API ic_api(CanisterUpdate{"native_env_var_value_size_not_set"}, false);
  std::string name{"NOT_SET"};
  (void)ic0_env_var_value_size(reinterpret_cast<uintptr_t>(name.data()),
                               (uint32_t)name.size()); // must trap
}

static void native_env_var_name_not_utf8() {
  IC_API ic_api(CanisterUpdate{"native_env_var_name_not_utf8"}, false);
  std::string name{"\xff"};
  (void)ic0_env_var_name_exists(reinterpret_cast<uintptr_t>(name.data()),
                                (uint32_t)name.size()); // must trap
}

// Step-03c scenarios: cycle costs.
static void native_cost_values() {
  IC_API ic_api(CanisterUpdate{"native_cost_values"}, false);
  if (IC_API::cost_call(10, 100) !=
      MOCKIC_COST_CALL_BASE + 110 * MOCKIC_COST_CALL_PER_BYTE)
    ICPP_HOOKS::trap("cost_call != the mock formula");
  if (IC_API::cost_create_canister() != MOCKIC_COST_CREATE_CANISTER)
    ICPP_HOOKS::trap("cost_create_canister != the mock fee");
  if (IC_API::cost_http_request(100, 1000) !=
      MOCKIC_COST_HTTP_REQUEST_BASE +
          100 * MOCKIC_COST_HTTP_REQUEST_PER_REQUEST_BYTE +
          1000 * MOCKIC_COST_HTTP_REQUEST_PER_RESPONSE_BYTE)
    ICPP_HOOKS::trap("cost_http_request != the mock formula");
  if (IC_API::cost_sign_with_schnorr("key_1",
                                     IC_API::SchnorrAlgorithm::Bip340Secp256k1)
          .cycles != MOCKIC_COST_SIGN_KEY_1)
    ICPP_HOOKS::trap("cost_sign_with_schnorr(key_1) != the mock fee");
  if (IC_API::cost_vetkd_derive_key("dfx_test_key",
                                    IC_API::VetKdCurve::Bls12_381_G2)
          .cycles != MOCKIC_COST_SIGN_TEST_KEY)
    ICPP_HOOKS::trap("cost_vetkd_derive_key(dfx_test_key) != the mock fee");
  if (IC_API::cost_sign_with_ecdsa("key_1", IC_API::EcdsaCurve::Secp256r1)
          .cycles != MOCKIC_COST_SIGN_KEY_1)
    ICPP_HOOKS::trap("cost_sign_with_ecdsa(key_1, secp256r1) != the mock fee");
  // secp256k1 is 0 and secp256r1 is 1: 2 is not a curve
  if (IC_API::cost_sign_with_ecdsa("key_1", static_cast<IC_API::EcdsaCurve>(2))
          .error != IC_API::SignCostError::InvalidCurveOrAlgorithm)
    ICPP_HOOKS::trap("ecdsa curve 2 is not an invalid curve");
  ic_api.to_wire();
}

static void native_cost_in_start() {
  IC_API ic_api(CanisterStart{"native_cost_in_start"}, false);
  // Permitted in canister_start, unlike most of the system API
  if (IC_API::cost_create_canister() == 0)
    ICPP_HOOKS::trap("cost_create_canister is 0");
}

int main() {
  bool exit_on_fail = true;
  MockIC mockIC(exit_on_fail);

  // The pretend principals of the caller
  std::string my_principal{
      "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae"};
  std::string anonymous_principal{"2vxsx-fae"};

  bool silent_on_trap = true;

  // PATCH START

  // ------------------------------------------------------------------------
  // TODO:  Implement VecVariant
  //

  // ------------------------------------------------------------------------
  // Debugging this existing test
  // ...

  // ----
  // Forward compatibility

  // ------------------------------------------------------------------------

  // ------------------------------------------------------------------------
  //----------------------------------------------------------------------------------
  // Run all canister tests

  // '()' -> '(record {
  //                    canister_id = "5ugrv-zqaaa-aaaag-acfna-cai" : text;
  //                    canister_cycle_balance = 3_000_000_000_000 : nat;
  //                  }
  //         )'
  mockIC.run_test(
      "get_canister_info", get_canister_info, "4449444c0000",
      "4449444c016c02b3c4b1f20471ebe3c4e30a7d01001b35756772762d7a716161612d61616161672d6163666e612d63616980e0bcefa757",
      silent_on_trap, my_principal);

  // TODO
  //   // opt ( WHATEVER ) should never trap, but always decode things to null
  //   //                  if type within opt does not match
  //   // (See forum: https://forum.dfinity.org/t/question-about-record-variant-with-opt-fields-in-light-of-forward-compatibility/24567/2?u=icpp)
  //   // The general rule for opt is that it becomes null if the types cannot be
  //   // made to match otherwise. That happens at the innermost opt where this
  //   // fallback suffices to make the whole thing match.
  //   //
  //   // Canister expects : '(opt ( variant { Ok } ))'
  //   // Canister receives: '(opt ( variant { New } ))'
  //   //                    Must be decoded to null
  //   // -> '()'
  //   mockIC.run_test("roundtrip_opt_variant_ok_no_value fwc",
  //                   roundtrip_opt_variant_ok_no_value,
  //                   "4449444c026e016b01c090ee017f01000100", "4449444c0000",
  //                   silent_on_trap, my_principal);

  //   // Expecting: '(opt ( record {field1 = "hello" : text; field2 = variant {fieldv = 16 : int}; field3 = "bye" : text; } ))'
  //   // Receiving: '(opt ( record {field0 = "WrongId" : text} ))'
  //   //            type does not match. Do NOT trap, but decode to null (has_value=false)
  //   // -> '()'
  //   mockIC.run_test("roundtrip_opt_record_variant_no_value 1",
  //                   roundtrip_opt_record_variant_no_value,
  //                   "4449444c026e016c01b69cba8408710100010757726f6e674964",
  //                   "4449444c0000", silent_on_trap, my_principal);
  //   // Expecting: '(opt ( record {field1 = "hello" : text; field2 = variant {fieldv = 16 : int}; field3 = "bye" : text; } ))'
  //   // Receiving: '(opt ( record {field1 = "hello" : text; field2 = variant {fieldv0 = 16 : int}; field3 = "bye" : text; } ))'
  //   //                                                                       ^wrong!
  //   //            type does not match. Do NOT trap, but decode to null (has_value=false)
  //   // -> '()'
  //   mockIC.run_test(
  //       "roundtrip_opt_record_variant_no_value 2",
  //       roundtrip_opt_record_variant_no_value,
  //       "4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01b4bcb8e10f7c0100010568656c6c6f001003627965",
  //       "4449444c0000", silent_on_trap, my_principal);

  // PATCH END

  //----------------------------------------------------------------------------------
  // Run all unit tests for vendor libraries

  // '()' -> '(0)'
  mockIC.run_test("test_vendors", test_vendors, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);

  //----------------------------------------------------------------------------------
  // Run all unit tests for candid

  // '()' -> '(0)'
  mockIC.run_test("test_candid", test_candid, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);

  // '()' -> '(0)'
  mockIC.run_test("test_candid_zero_width", test_candid_zero_width,
                  "4449444c0000", "4449444c00017c00", silent_on_trap,
                  my_principal);

  //----------------------------------------------------------------------------------
  // Run all unit tests for ic_api

  // '()' -> '(0)'
  mockIC.run_test("test_ic_api", test_ic_api, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);

  // '()' -> '(0)' : getenv() must not trap and returns NULL for unset names.
  // (Regression guard for ic/wasi_sdk_traps/__wasilibc_initialize_environ.c.)
  mockIC.run_test("test_getenv", test_getenv, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);

  //----------------------------------------------------------------------------------
  // Run all roundtrip tests

  // '(true)' -> '(true)'
  mockIC.run_test("roundtrip_bool_true", roundtrip_bool_true,
                  "4449444c00017e01", "4449444c00017e01", silent_on_trap,
                  my_principal);
  // '(false)' -> '(false)'
  mockIC.run_test("roundtrip_bool_false", roundtrip_bool_false,
                  "4449444c00017e00", "4449444c00017e00", silent_on_trap,
                  my_principal);

  // '(101 : nat)' -> '(101 : nat)'
  mockIC.run_test("roundtrip_nat_101", roundtrip_nat_101, "4449444c00017d65",
                  "4449444c00017d65", silent_on_trap, my_principal);
  // '(1001 : nat)' -> '(1001 : nat)'
  mockIC.run_test("roundtrip_nat_1001", roundtrip_nat_1001,
                  "4449444c00017de907", "4449444c00017de907", silent_on_trap,
                  my_principal);

  // '(101 : int)' -> '(101 : int)'
  mockIC.run_test("roundtrip_int_101", roundtrip_int_101, "4449444c00017ce500",
                  "4449444c00017ce500", silent_on_trap, my_principal);
  // '(1001 : int)' -> '(1001 : int)'
  mockIC.run_test("roundtrip_int_1001", roundtrip_int_1001,
                  "4449444c00017ce907", "4449444c00017ce907", silent_on_trap,
                  my_principal);
  // '(-101 : int)' -> '(-101 : int)'
  mockIC.run_test("roundtrip_int_101_neg", roundtrip_int_101_neg,
                  "4449444c00017c9b7f", "4449444c00017c9b7f", silent_on_trap,
                  my_principal);
  // '(-1001 : int)' -> '(-1001 : int)'
  mockIC.run_test("roundtrip_int_1001_neg", roundtrip_int_1001_neg,
                  "4449444c00017c9778", "4449444c00017c9778", silent_on_trap,
                  my_principal);

  // '(101 : nat8)' -> '(101 : nat8)'
  mockIC.run_test("roundtrip_nat8_101", roundtrip_nat8_101, "4449444c00017b65",
                  "4449444c00017b65", silent_on_trap, my_principal);

  // '(101 : nat16)' -> '(101 : nat16)'
  mockIC.run_test("roundtrip_nat16_101", roundtrip_nat16_101,
                  "4449444c00017a6500", "4449444c00017a6500", silent_on_trap,
                  my_principal);
  // '(1001 : nat16)' -> '(1001 : nat16)'
  mockIC.run_test("roundtrip_nat16_1001", roundtrip_nat16_1001,
                  "4449444c00017ae903", "4449444c00017ae903", silent_on_trap,
                  my_principal);

  // '(101 : nat32)' -> '(101 : nat32)'
  mockIC.run_test("roundtrip_nat32_101", roundtrip_nat32_101,
                  "4449444c00017965000000", "4449444c00017965000000",
                  silent_on_trap, my_principal);
  // '(1_000_000_001 : nat32)' -> '(1_000_000_001 : nat32)'
  mockIC.run_test("roundtrip_nat32_1_000_000_001",
                  roundtrip_nat32_1_000_000_001, "4449444c00017901ca9a3b",
                  "4449444c00017901ca9a3b", silent_on_trap, my_principal);

  // '(101 : nat64)' -> '(101 : nat64)'
  mockIC.run_test("roundtrip_nat64_101", roundtrip_nat64_101,
                  "4449444c0001786500000000000000",
                  "4449444c0001786500000000000000", silent_on_trap,
                  my_principal);
  // '(1_000_000_000_000_000_001 : nat64)' -> '(1_000_000_000_000_000_001 : nat64)'
  mockIC.run_test("roundtrip_nat64_1_000_000_000_000_000_001",
                  roundtrip_nat64_1_000_000_000_000_000_001,
                  "4449444c000178010064a7b3b6e00d",
                  "4449444c000178010064a7b3b6e00d", silent_on_trap,
                  my_principal);

  // '(101 : int8)' -> '(101 : int8)'
  mockIC.run_test("roundtrip_int8_101", roundtrip_int8_101, "4449444c00017765",
                  "4449444c00017765", silent_on_trap, my_principal);
  // '(-101 : int8)' -> '(-101 : int8)'
  mockIC.run_test("roundtrip_int8_101_neg", roundtrip_int8_101_neg,
                  "4449444c0001779b", "4449444c0001779b", silent_on_trap,
                  my_principal);

  // '(101 : int16)' -> '(101 : int16)'
  mockIC.run_test("roundtrip_int16_101", roundtrip_int16_101,
                  "4449444c0001766500", "4449444c0001766500", silent_on_trap,
                  my_principal);
  // '(1001 : int16)' -> '(1001 : int16)'
  mockIC.run_test("roundtrip_int16_1001", roundtrip_int16_1001,
                  "4449444c000176e903", "4449444c000176e903", silent_on_trap,
                  my_principal);
  // '(-101 : int16)' -> '(-101 : int16)'
  mockIC.run_test("roundtrip_int16_101_neg", roundtrip_int16_101_neg,
                  "4449444c0001769bff", "4449444c0001769bff", silent_on_trap,
                  my_principal);
  // '(-1001 : int16)' -> '(-1001 : int16)'
  mockIC.run_test("roundtrip_int16_1001_neg", roundtrip_int16_1001_neg,
                  "4449444c00017617fc", "4449444c00017617fc", silent_on_trap,
                  my_principal);

  // '(101 : int32)' -> '(101 : int32)'
  mockIC.run_test("roundtrip_int32_101", roundtrip_int32_101,
                  "4449444c00017565000000", "4449444c00017565000000",
                  silent_on_trap, my_principal);
  // '(1_000_000_001 : int32)' -> '(1_000_000_001 : int32)'
  mockIC.run_test("roundtrip_int32_1_000_000_001",
                  roundtrip_int32_1_000_000_001, "4449444c00017501ca9a3b",
                  "4449444c00017501ca9a3b", silent_on_trap, my_principal);
  // '(-101 : int32)' -> '(-101 : int32)'
  mockIC.run_test("roundtrip_int32_101_neg", roundtrip_int32_101_neg,
                  "4449444c0001759bffffff", "4449444c0001759bffffff",
                  silent_on_trap, my_principal);
  // '(-1_000_000_001 : int32)' -> '(-1_000_000_001 : int32)'
  mockIC.run_test("roundtrip_int32_1_000_000_001_neg",
                  roundtrip_int32_1_000_000_001_neg, "4449444c000175ff3565c4",
                  "4449444c000175ff3565c4", silent_on_trap, my_principal);

  // '(101 : int64)' -> '(101 : int64)'
  mockIC.run_test("roundtrip_int64_101", roundtrip_int64_101,
                  "4449444c0001746500000000000000",
                  "4449444c0001746500000000000000", silent_on_trap,
                  my_principal);
  // '(1_000_000_000_000_000_001 : int64)' -> '(1_000_000_000_000_000_001 : int64)'
  mockIC.run_test("roundtrip_int64_1_000_000_000_000_000_001",
                  roundtrip_int64_1_000_000_000_000_000_001,
                  "4449444c000174010064a7b3b6e00d",
                  "4449444c000174010064a7b3b6e00d", silent_on_trap,
                  my_principal);
  // '(-101 : int64)' -> '(-101 : int64)'
  mockIC.run_test("roundtrip_int64_101_neg", roundtrip_int64_101_neg,
                  "4449444c0001749bffffffffffffff",
                  "4449444c0001749bffffffffffffff", silent_on_trap,
                  my_principal);
  // '(-1_000_000_000_000_000_001 : int64)' -> '(-1_000_000_000_000_000_001 : int64)'
  mockIC.run_test("roundtrip_int64_1_000_000_000_000_000_001_neg",
                  roundtrip_int64_1_000_000_000_000_000_001_neg,
                  "4449444c000174ffff9b584c491ff2",
                  "4449444c000174ffff9b584c491ff2", silent_on_trap,
                  my_principal);

  // '("Hello C++ Canister")' ->'("Hello C++ Canister")'
  mockIC.run_test("roundtrip_text", roundtrip_text,
                  "4449444c0001711248656c6c6f20432b2b2043616e6973746572",
                  "4449444c0001711248656c6c6f20432b2b2043616e6973746572",
                  silent_on_trap, my_principal);
  // '(blob "ab")' -> '(blob "ab")'
  mockIC.run_test("roundtrip_blob", roundtrip_blob, "4449444c016d7b0100026162",
                  "4449444c016d7b0100026162", silent_on_trap, my_principal);

  // A message that ends before the value it declares: a trap, never a read
  // past its end. One case per fixed-width type, each with fewer bytes than
  // the type's width.
  mockIC.run_trap_test("nat8 truncated (0 of 1 bytes)", roundtrip_nat8_101,
                       "4449444c00017b", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("nat16 truncated (1 of 2 bytes)", roundtrip_nat16_101,
                       "4449444c00017a65", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("nat32 truncated (2 of 4 bytes)", roundtrip_nat32_101,
                       "4449444c0001796500", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("nat64 truncated (5 of 8 bytes)", roundtrip_nat64_101,
                       "4449444c000178650000000000", silent_on_trap,
                       my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("int8 truncated (0 of 1 bytes)", roundtrip_int8_101,
                       "4449444c000177", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("int16 truncated (1 of 2 bytes)", roundtrip_int16_101,
                       "4449444c00017665", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("int32 truncated (3 of 4 bytes)", roundtrip_int32_101,
                       "4449444c000175650000", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("int64 truncated (7 of 8 bytes)", roundtrip_int64_101,
                       "4449444c00017465000000000000", silent_on_trap,
                       my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("float32 truncated (2 of 4 bytes)", roundtrip_float32,
                       "4449444c0001730000", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  mockIC.run_trap_test("float64 truncated (4 of 8 bytes)", roundtrip_float64,
                       "4449444c0001720000000000", silent_on_trap, my_principal,
                       "Not enough bytes for a fixed-width value");
  // A blob whose size is larger than the bytes left: '(blob "ab")' with the
  // size 2 changed to 5
  mockIC.run_trap_test("blob size larger than the bytes left", roundtrip_blob,
                       "4449444c016d7b0100056162", silent_on_trap, my_principal,
                       "The vec length is larger than the bytes left");
  // '(vec { blob "ab" })'
  mockIC.run_test("roundtrip_vec_blob", roundtrip_vec_blob,
                  "4449444c026d016d7b010001026162",
                  "4449444c026d016d7b010001026162", silent_on_trap,
                  my_principal);
  // Malformed messages trap; none is read past its end or out of a table.
  // A vec blob whose blob declares 5 bytes and has 2
  mockIC.run_trap_test("vec blob: blob size larger than the bytes left",
                       roundtrip_vec_blob, "4449444c026d016d7b010001056162",
                       silent_on_trap, my_principal,
                       "The vec length is larger than the bytes left");
  // Shorter than the magic number
  mockIC.run_trap_test("3 bytes, shorter than DIDL", roundtrip_blob, "444944",
                       silent_on_trap, my_principal,
                       "does not start with DIDL");
  // A vec whose content type is index 5, with 1 type table
  mockIC.run_trap_test("content type index not in the type tables",
                       roundtrip_blob, "4449444c016d0500", silent_on_trap,
                       my_principal, "Type index 5 out of range");
  // An argument of type index 5, with no type tables
  mockIC.run_trap_test("argument type index not in the type tables",
                       roundtrip_blob, "4449444c000105", silent_on_trap,
                       my_principal, "Type index 5 out of range");
  // A type table entry that is a type index, not a type constructor
  mockIC.run_trap_test("type table entry that is a type index", roundtrip_blob,
                       "4449444c02016c0000", silent_on_trap, my_principal,
                       "Type table entry 1 is not a type constructor");
  // A type table entry that is a primitive (nat), not a type constructor
  mockIC.run_trap_test("type table entry that is a primitive", roundtrip_blob,
                       "4449444c017d010000", silent_on_trap, my_principal,
                       "Type table entry -3 is not a type constructor");
  // A content type index of 2^32, which would wrap around to 0 as an int
  mockIC.run_trap_test("type index too large for an int", roundtrip_blob,
                       "4449444c016d8080808010010000", silent_on_trap,
                       my_principal, "Type index out of range");
  // '(opt vec { record {} })' to a method that expects an opt vec nat16. It
  // used to dereference a null pointer. The Candid spec decodes an opt whose
  // content does not match as null: the method then traps on its own check
  // of the value
  mockIC.run_trap_test("opt vec record where opt vec nat16 is expected",
                       roundtrip_opt_vec_nat16,
                       "4449444c036e016d026c0001000101", silent_on_trap,
                       my_principal, "ASSERT ERROR - roundtrip_opt_vec_nat16");
  // Limits, so a message cannot make the decoder recurse or loop without end.
  // A record whose only field is of its own type: 'record { 0 : t0 }' for t0,
  // with no value bytes, recursing at the same offset
  mockIC.run_trap_test("record nested in itself", roundtrip_vec_of_shared,
                       "4449444c016c0100000100", silent_on_trap, my_principal,
                       "Expected record");
  // 2,000,000 elements of 'vec record {}', which take no bytes on the wire,
  // to a vec_of and to a vec record decoder
  mockIC.run_trap_test("2,000,000 zero width elements (vec_of)",
                       roundtrip_vec_of_items, "4449444c026d016c00010080897a",
                       silent_on_trap, my_principal,
                       "A vec of more than 1000000 values that take no bytes");
  mockIC.run_trap_test("2,000,000 zero width elements (vec record)",
                       roundtrip_vec_record, "4449444c026d016c00010080897a",
                       silent_on_trap, my_principal,
                       "A vec of more than 1000000 values that take no bytes");
  // '(vec { record { record { ... } } })': a chain of 200 record types, each
  // with one field of the next, ending in 'record {}'. Checking if the vec's
  // elements take no bytes recurses down the chain.
  auto append = [](VecBytes &v, std::initializer_list<uint8_t> bytes) {
    for (uint8_t b : bytes)
      v.append_byte(std::byte{b});
  };
  {
    VecBytes chain;
    append(chain, {'D', 'I', 'D', 'L', 0xca, 0x01, 0x6d, 0x01}); // 202 types
    for (int i = 2; i <= 201; ++i) {
      append(chain, {0x6c, 0x01, 0x00});
      chain.append_sleb128(__int128_t(i));
    }
    append(chain, {0x6c, 0x00, 0x01, 0x00, 0x01});
    mockIC.run_trap_test("chain of 200 record types", roundtrip_vec_of_items,
                         chain.as_hex_string(), silent_on_trap, my_principal,
                         "Values nest more than 128 deep");
  }
  // A chain of 60 record types, each with two fields of the next, ending in
  // 'record {}': 2^60 records to decode from no value bytes. Sent as an
  // additional opt argument after a 'vec nat16', decoded and discarded.
  {
    VecBytes shared;
    append(shared, {'D', 'I', 'D', 'L', 63}); // 63 types
    for (int i = 1; i <= 60; ++i) {
      append(shared, {0x6c, 0x02, 0x00});
      shared.append_sleb128(__int128_t(i));
      append(shared, {0x01});
      shared.append_sleb128(__int128_t(i));
    }
    append(shared, {0x6c, 0x00, 0x6e, 0x00, 0x6d, 0x7a}); // t60, t61, t62
    append(shared, {0x02, 62, 61, 0x01, 0x65, 0x00, 0x01});
    mockIC.run_trap_test("2^60 shared zero width records", roundtrip_vec_nat16,
                         shared.as_hex_string(), silent_on_trap, my_principal,
                         "More than 1000000 values that take no bytes");
  }
  // An additional '(opt vec record { 0 : nat8 })' argument, decoded and
  // discarded, leaves no type behind in the reply:
  // '(vec { 101; 102; 103 } : vec nat16, opt vec { record { 5 : nat8 } })'
  // -> '(vec { 101; 102; 103 } : vec nat16)'
  mockIC.run_test("additional opt vec record argument", roundtrip_vec_nat16,
                  "4449444c046d7a6c01007b6d016e0202000303650066006700010105",
                  "4449444c016d7a010003650066006700", silent_on_trap,
                  my_principal);
  // A vec, or a vec in a record, of another element type than expected:
  // '(vec { "a"; "b" })' to a 'vec nat16', and
  // '(record { names = vec { 1 : nat16 }; values = vec { "a" } })' to a
  // 'record { names : vec text; values : vec text }'
  mockIC.run_trap_test("vec text to vec nat16", roundtrip_vec_nat16,
                       "4449444c016d7101000201610162", silent_on_trap,
                       my_principal, "Fixed-width types must match exactly");
  mockIC.run_trap_test(
      "record vec nat16 to record vec text", roundtrip_record_vec_text,
      "4449444c036c02e287dcfd0401c89f92b409026d716d7a0100010161010100",
      silent_on_trap, my_principal, "Expected text");
  // A vec record with a blob field: '(vec { record { b = blob "\01\02" } })'
  // -> '(vec { blob "\01\02" })'; a 'vec vec nat8' field instead traps
  mockIC.run_test("vec record with a blob field", native_vec_record_blob,
                  "4449444c036d016c0162026d7b010001020102",
                  "4449444c026d016d7b010001020102", silent_on_trap,
                  my_principal);
  mockIC.run_trap_test(
      "vec record with a vec vec nat8 field", native_vec_record_blob,
      "4449444c046d016c0162026d036d7b010001010101", silent_on_trap,
      my_principal, "Fixed-width types must match exactly");
  // '("{\"project\": \"?\", \"C++\": 0}")' -> '("{\"C++\":20,\"project\":\"icpp\"}")'
  mockIC.run_test(
      "roundtrip_text_to_json_to_text", roundtrip_text_to_json_to_text,
      "4449444c0001711a7b2270726f6a656374223a20223f222c2022432b2b223a20307d",
      "4449444c0001711b7b22432b2b223a32302c2270726f6a656374223a2269637070227d",
      silent_on_trap, my_principal);

  // '("{\"C++\":20,\"a_long_message\":\"abcdefghijklmnopqrstuvwxyz01abcdefghijklmnopqrstuvwxyz02abcdefghijklmnopqrstuvwxyz03abcdefghijklmnopqrstuvwxyz04abcdefghijklmnopqrstuvwxyz05abcdefghijklmnopqrstuvwxyz06abcdefghijklmnopqrstuvwxyz07abcdefghijklmnopqrstuvwxyz08abcdefghijklmnopqrstuvwxyz09abcdefghijklmnopqrstuvwxyz10abcdefghijklmnopqrstuvwxyz11\",\"project\":\"icpp\"}")'
  mockIC.run_test(
      "roundtrip_text_to_json_to_text_long_message",
      roundtrip_text_to_json_to_text_long_message,
      "4449444c000171e3027b22432b2b223a32302c22615f6c6f6e675f6d657373616765223a226162636465666768696a6b6c6d6e6f707172737475767778797a30316162636465666768696a6b6c6d6e6f707172737475767778797a30326162636465666768696a6b6c6d6e6f707172737475767778797a30336162636465666768696a6b6c6d6e6f707172737475767778797a30346162636465666768696a6b6c6d6e6f707172737475767778797a30356162636465666768696a6b6c6d6e6f707172737475767778797a30366162636465666768696a6b6c6d6e6f707172737475767778797a30376162636465666768696a6b6c6d6e6f707172737475767778797a30386162636465666768696a6b6c6d6e6f707172737475767778797a30396162636465666768696a6b6c6d6e6f707172737475767778797a31306162636465666768696a6b6c6d6e6f707172737475767778797a3131222c2270726f6a656374223a2269637070227d",
      "4449444c000171e3027b22432b2b223a32302c22615f6c6f6e675f6d657373616765223a226162636465666768696a6b6c6d6e6f707172737475767778797a30316162636465666768696a6b6c6d6e6f707172737475767778797a30326162636465666768696a6b6c6d6e6f707172737475767778797a30336162636465666768696a6b6c6d6e6f707172737475767778797a30346162636465666768696a6b6c6d6e6f707172737475767778797a30356162636465666768696a6b6c6d6e6f707172737475767778797a30366162636465666768696a6b6c6d6e6f707172737475767778797a30376162636465666768696a6b6c6d6e6f707172737475767778797a30386162636465666768696a6b6c6d6e6f707172737475767778797a30396162636465666768696a6b6c6d6e6f707172737475767778797a31306162636465666768696a6b6c6d6e6f707172737475767778797a3131222c2270726f6a656374223a2269637070227d",
      silent_on_trap, my_principal);

  // '(null : reserved)' -> (null : reserved)
  mockIC.run_test("roundtrip_reserved", roundtrip_reserved, "4449444c000170",
                  "4449444c000170", silent_on_trap, my_principal);

  // '(1001.1001 : float32)' -> '(1001.1001 : float32)'
  mockIC.run_test("roundtrip_float32", roundtrip_float32,
                  "4449444c00017368467a44", "4449444c00017368467a44",
                  silent_on_trap, my_principal);
  // '(-1001.1001 : float32)' -> '(-1001.1001 : float32)'
  mockIC.run_test("roundtrip_float32_neg", roundtrip_float32_neg,
                  "4449444c00017368467ac4", "4449444c00017368467ac4",
                  silent_on_trap, my_principal);

  // '(1001.1001 : float64)' -> '(1001.1001 : float64)'
  mockIC.run_test(
      "roundtrip_float64", roundtrip_float64, "4449444c000172a3923a01cd488f40",
      "4449444c000172a3923a01cd488f40", silent_on_trap, my_principal);
  // '(-1001.1001 : float64)' -> '(-1001.1001 : float64)'
  mockIC.run_test("roundtrip_float64_neg", roundtrip_float64_neg,
                  "4449444c000172a3923a01cd488fc0",
                  "4449444c000172a3923a01cd488fc0", silent_on_trap,
                  my_principal);

  // '(principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae")' -> '(principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae")'
  mockIC.run_test(
      "roundtrip_principal", roundtrip_principal,
      "4449444c000168011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
      "4449444c000168011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
      silent_on_trap, my_principal);

  // '()' -> '(false : bool)'
  mockIC.run_test("caller_is_anonymous false", caller_is_anonymous,
                  "4449444c0000", "4449444c00017e00", silent_on_trap,
                  my_principal);

  // '()' -> '(true : bool)'
  mockIC.run_test("caller_is_anonymous true", caller_is_anonymous,
                  "4449444c0000", "4449444c00017e01", silent_on_trap,
                  anonymous_principal);

  // '()' -> '(false : bool)'
  mockIC.run_test("caller_is_controller true", caller_is_controller,
                  "4449444c0000", "4449444c00017e00", silent_on_trap,
                  anonymous_principal);

  // '()' -> '(true : bool)'
  mockIC.run_test("caller_is_controller false", caller_is_controller,
                  "4449444c0000", "4449444c00017e01", silent_on_trap,
                  my_principal);

  // '(vec { 101 : nat16; 102 : nat16; 103 : nat16 })' -> '(vec { 101 : nat16; 102 : nat16; 103 : nat16 })'
  mockIC.run_test("roundtrip_vec_nat16", roundtrip_vec_nat16,
                  "4449444c016d7a010003650066006700",
                  "4449444c016d7a010003650066006700", silent_on_trap,
                  my_principal);

  // '(vec { record {name = "H1N" : text; value = "H1V"}; record {name = "H2N" : text; value = "H2V"}; record {name = "H3N" : text; value = "H3V"}; })'
  // -> same
  // Use compact type table of didc
  mockIC.run_test(
      "roundtrip_vec_record", roundtrip_vec_record,
      "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);
  // Use larger type table of icpp
  mockIC.run_test(
      "roundtrip_vec_record 2", roundtrip_vec_record,
      "4449444c086c02f1fee18d0301cbe4fdc704016d716c006c02f1fee18d0371cbe4fdc704716d036c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc70471010403034831560348314e034832560348324e034833560348334e",
      "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);

  // '(vec { variant { AdminQuery }; variant { AdminUpdate }; variant { AdminQuery } })'
  // -> same (icpp generates a more verbose type table)
  // Use compact type table of didc
  mockIC.run_test("roundtrip_vec_variant", roundtrip_vec_variant,
                  "4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f010003000100",
                  "4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f010003000100",
                  silent_on_trap, my_principal);
  // Use larger type table of icpp
  mockIC.run_test(
      "roundtrip_vec_variant 2", roundtrip_vec_variant,
      "4449444c046b0299d8ddf2087fd8a7f6ae0b7f6b006b0299d8ddf2087fd8a7f6ae0b7f6d02010303000100",
      "4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f010003000100", silent_on_trap,
      my_principal);

  // vec record { "principal": text; role: variant { AdminQuery; AdminUpdate }; assignedBy: text; assignedAt: nat64; note: text }
  // Tests the complex type pattern used in llama_cpp_canister's getAdminRoles
  // Note: The output type table is larger than the input because VecRecord re-encodes
  // each record with its own variant type table entries, but values are semantically equivalent
  mockIC.run_test(
      "roundtrip_vec_record_variant", roundtrip_vec_record_variant,
      "4449444c036d016c05ae9db1900171e1e194b40278c5e394b40271f2afa8c80471f6d6bbdd04026b0299d8ddf2087fd8a7f6ae0b7f010002076162632d313233d2029649000000000a636f6e74726f6c6c65720474657374000778797a2d373839ea16b04c020000000b636f6e74726f6c6c65723205746573743201",
      "4449444c036d016c05ae9db1900171e1e194b40278c5e394b40271f2afa8c80471f6d6bbdd04026b0299d8ddf2087fd8a7f6ae0b7f010002076162632d313233d2029649000000000a636f6e74726f6c6c65720474657374000778797a2d373839ea16b04c020000000b636f6e74726f6c6c65723205746573743201",
      silent_on_trap, my_principal);

  // CandidTypeVecOf: the inputs are from didc encode; the outputs are icpp's,
  // and didc decodes each output to the same value as its input
  // '(vec { record { id = 1; note = opt "n1"; kind = variant { a }; tags = vec { "x"; "y" }; inner = record { q = "q1" } }; record { id = 2; note = null; kind = variant { b = 300 }; tags = vec {}; inner = record { q = "q2" } } })'
  mockIC.run_test(
      "roundtrip_vec_of_items 2", roundtrip_vec_of_items,
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c01717101000201000000000000000001026e310201780179027131020000000000000001ac020000027132",
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c01717101000201000000000000000001026e310201780179027131020000000000000001ac020000027132",
      silent_on_trap, my_principal);
  // '(vec {})'
  mockIC.run_test(
      "roundtrip_vec_of_items 0", roundtrip_vec_of_items,
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c017171010000",
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c017171010000",
      silent_on_trap, my_principal);
  // '(vec { record { id = 7; note = null; kind = variant { b = 5 }; tags = vec { "t" }; inner = record { q = "" } } })'
  mockIC.run_test(
      "roundtrip_vec_of_items 1", roundtrip_vec_of_items,
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c017171010001070000000000000001050001017400",
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c017171010001070000000000000001050001017400",
      silent_on_trap, my_principal);
  // '(vec { variant { i32 = -2147483648 }; variant { f64 = 1.5 }; variant { v128 = 340282366920938463463374607431768211455 }; variant { t = "hi" }; variant { u } })'
  mockIC.run_test(
      "roundtrip_vec_of_variants", roundtrip_vec_of_variants,
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d010005030000008002000000000000f83f04ffffffffffffffffffffffffffffffffffff030002686901",
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d010005030000008002000000000000f83f04ffffffffffffffffffffffffffffffffffff030002686901",
      silent_on_trap, my_principal);
  // '(vec {})'
  mockIC.run_test(
      "roundtrip_vec_of_variants 0", roundtrip_vec_of_variants,
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d010000",
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d010000",
      silent_on_trap, my_principal);
  // '(vec { record { ts = 10; items = vec { record { id = principal "aaaaa-aa"; n = 1; m = opt 9 }; record { id = principal "2vxsx-fae"; n = 2; m = null } } }; record { ts = 20; items = vec {} } })'
  mockIC.run_test(
      "roundtrip_vec_of_nested", roundtrip_vec_of_nested,
      "4449444c056d016c02ffca017880d8b2900c026d036c036d046e78dbb701686e7d0100020a0000000000000002010901000000000000000100000200000000000000010104140000000000000000",
      "4449444c056d016c02ffca017880d8b2900c026d036c036d046e78dbb701686e7d0100020a0000000000000002010901000000000000000100000200000000000000010104140000000000000000",
      silent_on_trap, my_principal);
  // '(record { r1 = vec { record { k = opt 1 } }; r2 = vec {} })'
  // The two fields share one type table, as with didc: 4 type tables
  mockIC.run_test("roundtrip_vec_of_shared", roundtrip_vec_of_shared,
                  "4449444c046c02ffc6010180c701016d026c016b036e7d010001010100",
                  "4449444c046c02ffc6010180c701016d026c016b036e7d010001010100",
                  silent_on_trap, my_principal);

  // CandidTypeVecOf traps
  // A case on the wire that is not expected:
  // '(vec { variant { u }; variant { w = 1 } })' with an additional case w: nat8
  mockIC.run_trap_test(
      "vec_of unknown case", roundtrip_vec_of_variants,
      "4449444c026d016b067471757f777ba4aab60272c8b2bf0275818f92f1047d010002010201",
      silent_on_trap, "", "Variant case 119 is not in the expected type");
  // The wrong payload type: '(vec { variant { t = 5 } })' with t: nat
  mockIC.run_trap_test("vec_of wrong payload type", roundtrip_vec_of_variants,
                       "4449444c026d016b01747d0100010005", silent_on_trap, "",
                       "Expected text");
  // An element without the non-opt field id
  mockIC.run_trap_test(
      "vec_of missing field", roundtrip_vec_of_items,
      "4449444c066d016c04d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c01717101000100000000",
      silent_on_trap, "", "Record field 23515 is missing");
  // Truncated bytes
  mockIC.run_trap_test(
      "vec_of truncated", roundtrip_vec_of_items,
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b056b02617f627d6e716d716c01717101000201000000000000000001026e310201780179027131020000000000000001ac0200",
      silent_on_trap, "", "Cannot read the vec length");
  // A size larger than the bytes left
  mockIC.run_trap_test(
      "vec_of size too large", roundtrip_vec_of_variants,
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d0100ffffffff0f",
      silent_on_trap, "", "is larger than the bytes left");
  // A variant index on the wire outside the cases of its type table:
  // '(vec { variant { AdminQuery } })' with the index 0 changed to 7
  mockIC.run_trap_test("vec_variant index out of range", roundtrip_vec_variant,
                       "4449444c026d016b0299d8ddf2087fd8a7f6ae0b7f01000107",
                       silent_on_trap, "", "Variant index out of range");
  // The same in a CandidTypeVecOf of variants, with the index 9 of 5 cases
  mockIC.run_trap_test(
      "vec_of variant index out of range", roundtrip_vec_of_variants,
      "4449444c026d016b057471757fa4aab60272c8b2bf0275818f92f1047d01000109",
      silent_on_trap, "", "Variant index out of range");
  // A vec of records that are not zero width, with a size larger than the
  // bytes left
  mockIC.run_trap_test(
      "vec_of records size too large", roundtrip_vec_of_items,
      "4449444c066d016c05dbb70178d4c2a7b80402f2afa8c80403d9e9dae7040496e3f0f00b"
      "056b02617f627d6e716d716c0171710100ffffffff0f",
      silent_on_trap, "", "is larger than the bytes left");
  // An element of another type than the element type, when encoding
  mockIC.run_trap_test("vec_of wrong element", vec_of_wrong_element,
                       "4449444c0000", silent_on_trap, "",
                       "does not have the element type");

  // '(vec { true : bool; false : bool }, vec { 101 : nat; 102 : nat; 103 : nat }, vec { 101 : nat8; 102 : nat8; 103 : nat8 }, vec { 101 : nat16; 102 : nat16; 103 : nat16 }, vec { 101 : nat32; 102 : nat32; 103 : nat32 }, vec { 101 : nat64; 102 : nat64; 103 : nat64 }, vec { -101 : int; -102 : int; -103 : int }, vec { -101 : int8; -102 : int8; -103 : int8 }, vec { -101 : int16; -102 : int16; -103 : int16 }, vec { -101 : int32; -102 : int32; -103 : int32 }, vec { -101 : int64; -102 : int64; -103 : int64 }, vec { -1.01 : float32; -1.02 : float32; -1.03 : float32 }, vec { -1.01 : float64; -1.02 : float64; -1.03 : float64 }, vec { "Hello 101" : text; "Hello 102" : text; "Hello 103" : text }, vec { principal "2ibo7-dia"; principal "w3gef-eqbai"; principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae"})'
  // -> same
  mockIC.run_test(
      "roundtrip_vec_all", roundtrip_vec_all,
      "4449444c0f6d7e6d7d6d7b6d7a6d796d786d7c6d776d766d756d746d736d726d716d680f000102030405060708090a0b0c0d0e0201000365666703656667036500660067000365000000660000006700000003650000000000000066000000000000006700000000000000039b7f9a7f997f039b9a99039bff9aff99ff039bffffff9affffff99ffffff039bffffffffffffff9affffffffffffff99ffffffffffffff03ae4781bf5c8f82bf0ad783bf03295c8fc2f528f0bf52b81e85eb51f0bf7b14ae47e17af0bf030948656c6c6f203130310948656c6c6f203130320948656c6c6f203130330301010001020102011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
      "4449444c0f6d7e6d7d6d7b6d7a6d796d786d7c6d776d766d756d746d736d726d716d680f000102030405060708090a0b0c0d0e0201000365666703656667036500660067000365000000660000006700000003650000000000000066000000000000006700000000000000039b7f9a7f997f039b9a99039bff9aff99ff039bffffff9affffff99ffffff039bffffffffffffff9affffffffffffff99ffffffffffffff03ae4781bf5c8f82bf0ad783bf03295c8fc2f528f0bf52b81e85eb51f0bf7b14ae47e17af0bf030948656c6c6f203130310948656c6c6f203130320948656c6c6f203130330301010001020102011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
      silent_on_trap, my_principal);

  // ----------------------------------------------------------------------------------
  // Opt:
  // (-) An expected Opt can be on the wire as either a value or as (null)
  // (-) An expected Opt can be absent from the wire, which must be treated as (null)
  //
  // '(opt (101 : nat))' -> same
  mockIC.run_test("roundtrip_opt_nat", roundtrip_opt_nat,
                  "4449444c016e7d01000165", "4449444c016e7d01000165",
                  silent_on_trap, my_principal);

  // '(opt (101 : nat), 102 : nat)' -> '(102 : nat)'
  mockIC.run_test("roundtrip_opt_nat_nat 1", roundtrip_opt_nat_nat,
                  "4449444c016e7d02007d016566", "4449444c00017d66",
                  silent_on_trap, my_principal);

  // '(opt (null : null), 102 : nat)' -> '(102 : nat)'
  mockIC.run_test("roundtrip_opt_nat_nat 2", roundtrip_opt_nat_nat,
                  "4449444c016e7f02007d0166", "4449444c00017d66",
                  silent_on_trap, my_principal);

  // '(102 : nat)': arguments are positional, so the nat is coerced to the
  // opt nat, and the nat that follows is missing
  mockIC.run_trap_test("roundtrip_opt_nat_nat 3", roundtrip_opt_nat_nat,
                       "4449444c00017d66", silent_on_trap, my_principal,
                       "Argument 1 is missing");

  // '(null)' -> The raw bytes returned represent an opt : nat without a value.
  //             There is no IDL representation for this.
  //             didc decodes it to '(null)'
  mockIC.run_test("roundtrip_opt_nat_no_value", roundtrip_opt_nat_no_value,
                  "4449444c00017f", "4449444c016e7d010000", silent_on_trap,
                  my_principal);
  mockIC.run_test("roundtrip_opt_nat_no_value", roundtrip_opt_nat_no_value,
                  "4449444c016e7d010000", "4449444c016e7d010000",
                  silent_on_trap, my_principal);
  // '()' ->
  mockIC.run_test("roundtrip_opt_nat_no_value", roundtrip_opt_nat_no_value,
                  "4449444c0000", "4449444c016e7d010000", silent_on_trap,
                  my_principal);

  // '(opt (101 : nat16))' -> same
  mockIC.run_test("roundtrip_opt_nat16", roundtrip_opt_nat16,
                  "4449444c016e7a0100016500", "4449444c016e7a0100016500",
                  silent_on_trap, my_principal);

  // '(null)' -> The raw bytes returned represent an opt : nat16 without a value.
  //             There is no IDL representation for this.
  //             didc decodes it to '(null)'
  mockIC.run_test("roundtrip_opt_nat16_no_value", roundtrip_opt_nat16_no_value,
                  "4449444c00017f", "4449444c016e7a010000", silent_on_trap,
                  my_principal);
  mockIC.run_test("roundtrip_opt_nat16_no_value", roundtrip_opt_nat16_no_value,
                  "4449444c016e7a010000", "4449444c016e7a010000",
                  silent_on_trap, my_principal);

  // '(opt ( record {field1 = "hello" : text; field2 = 16 : nat16} ))' -> same
  mockIC.run_test(
      "roundtrip_opt_record", roundtrip_opt_record,
      "4449444c026e016c02b79cba840871b89cba84087a0100010568656c6c6f1000",
      "4449444c026e016c02b79cba840871b89cba84087a0100010568656c6c6f1000",
      silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Opt Vec
  //
  // '(opt (vec { 101 : nat16; 102 : nat16; 103 : nat16 }))'
  // -> same
  mockIC.run_test("roundtrip_opt_vec_nat16", roundtrip_opt_vec_nat16,
                  "4449444c026e016d7a01000103650066006700",
                  "4449444c026e016d7a01000103650066006700", silent_on_trap,
                  my_principal);
  mockIC.run_test("roundtrip_opt_vec_nat16 2", roundtrip_opt_vec_nat16,
                  "4449444c026d7a6e0001010103650066006700",
                  "4449444c026e016d7a01000103650066006700", silent_on_trap,
                  my_principal);

  // '(opt (vec { record {field1 = "hello1" : text; field2 = "bye1" : text}; record {field1 = "hello2" : text; field2 = "bye2" : text}; record {field1 = "hello3" : text; field3 = "bye3" : text} }))'
  // -> same
  mockIC.run_test(
      "roundtrip_opt_vec_record", roundtrip_opt_vec_record,
      "4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
      "4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
      silent_on_trap, my_principal);
  mockIC.run_test(
      "roundtrip_opt_vec_record 2", roundtrip_opt_vec_record,
      "4449444c096c02b79cba840801b89cba8408016d716c006c02b79cba840871b89cba8408716d036c02b79cba840871b89cba8408716c02b79cba840871b89cba8408716c02b79cba840871b89cba8408716e04010801030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
      "4449444c036e016d026c02b79cba840871b89cba840871010001030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f330462796533",
      silent_on_trap, my_principal);

  // TODO: opt_vec_XXX      create a test for every vec_XXX type !!!

  // '()' -> '()'
  mockIC.run_test("roundtrip_opt_record_no_value 1",
                  roundtrip_opt_record_no_value, "4449444c0000", "4449444c0000",
                  silent_on_trap, my_principal);

  // '(null)' -> '()'
  mockIC.run_test("roundtrip_opt_record_no_value 2",
                  roundtrip_opt_record_no_value, "4449444c00017f",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt ( null : null ))' -> ()
  mockIC.run_test("roundtrip_opt_record_no_value 3",
                  roundtrip_opt_record_no_value, "4449444c016e7f010001",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt ( variant { Ok } ))' -> same
  mockIC.run_test("roundtrip_opt_variant_ok (1)", roundtrip_opt_variant_ok,
                  "4449444c026e016b01bc8a017f01000100", // (1)
                  "4449444c026e016b01bc8a017f01000100", silent_on_trap,
                  my_principal);

  // '()' -> '()'
  mockIC.run_test("roundtrip_opt_variant_ok_no_value 1",
                  roundtrip_opt_variant_ok_no_value, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(null)' -> '()'
  mockIC.run_test("roundtrip_opt_variant_ok_no_value 2",
                  roundtrip_opt_variant_ok_no_value, "4449444c00017f",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt ( null : null ))' -> ()
  mockIC.run_test("roundtrip_opt_variant_ok_no_value 3",
                  roundtrip_opt_variant_ok_no_value, "4449444c016e7f010001",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt ( variant { Err = "Error" : text} ))' -> same
  mockIC.run_test("roundtrip_opt_variant_err (1)", roundtrip_opt_variant_err,
                  "4449444c026e016b01c5fed2017101000100054572726f72", // (1)
                  "4449444c026e016b01c5fed2017101000100054572726f72",
                  silent_on_trap, my_principal);

  // '()' -> '()'
  mockIC.run_test("roundtrip_opt_variant_err_no_value 1",
                  roundtrip_opt_variant_err_no_value, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(null)' -> '()'
  mockIC.run_test("roundtrip_opt_variant_err_no_value 2",
                  roundtrip_opt_variant_err_no_value, "4449444c00017f",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt ( null : null ))' -> ()
  mockIC.run_test("roundtrip_opt_variant_err_no_value 3",
                  roundtrip_opt_variant_err_no_value, "4449444c016e7f010001",
                  "4449444c0000", silent_on_trap, my_principal);

  // '(opt (true : bool), opt (false : bool), null, opt (101 : nat), null, opt (102 : nat8), null, opt (103 : nat16), null, opt (104 : nat32), null, opt (105 : nat64), null, opt (-101 : int), null, opt (-102 : int8), null, opt (-103 : int16), null, opt (-104 : int32), null, opt (-105 : int64), null, opt (-1.01 : float32), null, opt (-1.02 : float64), null, opt ("Hello 101" : text), null, opt (principal "expmt-gtxsw-inftj-ttabj-qhp5s-nozup-n3bbo-k7zvn-dg4he-knac3-lae"), null)'
  //-> raw bytes are not using null, but an opt:natXX without a value, as explained in previous
  mockIC.run_test(
      "roundtrip_opt_all", roundtrip_opt_all,
      "4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f00007f017f027f037f047f057f067f077f087f097f0a7f0b7f0c7f0d7f0e7f01010100016501660167000168000000016900000000000000019b7f019a0199ff0198ffffff0197ffffffffffffff01ae4781bf0152b81e85eb51f0bf010948656c6c6f2031303101011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d602",
      "4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f0000000101020203030404050506060707080809090a0a0b0b0c0c0d0d0e0e01010100000165000166000167000001680000000001690000000000000000019b7f00019a000199ff000198ffffff000197ffffffffffffff0001ae4781bf000152b81e85eb51f0bf00010948656c6c6f203130310001011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d60200",
      silent_on_trap, my_principal);
  mockIC.run_test(
      "roundtrip_opt_all", roundtrip_opt_all,
      "4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f0000000101020203030404050506060707080809090a0a0b0b0c0c0d0d0e0e01010100000165000166000167000001680000000001690000000000000000019b7f00019a000199ff000198ffffff000197ffffffffffffff0001ae4781bf000152b81e85eb51f0bf00010948656c6c6f203130310001011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d60200",
      "4449444c0f6e7e6e7d6e7b6e7a6e796e786e7c6e776e766e756e746e736e726e716e681f0000000101020203030404050506060707080809090a0a0b0b0c0c0d0d0e0e01010100000165000166000167000001680000000001690000000000000000019b7f00019a000199ff000198ffffff000197ffffffffffffff0001ae4781bf000152b81e85eb51f0bf00010948656c6c6f203130310001011d779590d2cd339802981dfd935d9a3dbb085cafe6ad19b87229a016d60200",
      silent_on_trap, my_principal);

  // ----------------------------------------------------------------------------------
  // Record
  //
  // from_wire:
  // '(record {"name" = "C++ Developer"; "secret float64" = 0.01 : float64; "secret int" = 11 : int;})'
  // '(record {1_224_700_491 = "C++ Developer"; 1_274_861_098 = 0.01 : float64; 2_143_348_543 = 11 : int;})'
  // to_wire:
  // '(record {"greeting" = "Hello C++ Developer!"; "message" = "Your secret numbers are:"; "secret float64" = 0.01 : float64; "secret int" = 11 : int;})'
  // '(record {1_274_861_098 = 0.01 : float64; 1_583_063_481 = "Hello C++ Developer!"; 2_143_348_543 = 11 : int; 2_584_819_143 = "Your secret numbers are:";})'
  mockIC.run_test(
      "roundtrip_record", roundtrip_record,
      "4449444c016c03cbe4fdc70471aaacf3df0472bfce83fe077c01000d432b2b20446576656c6f7065727b14ae47e17a843f0b",
      "4449444c016c04aaacf3df0472b9c3eef20571bfce83fe077cc7ebc4d0097101007b14ae47e17a843f1448656c6c6f20432b2b20446576656c6f706572210b18596f757220736563726574206e756d62657273206172653a",
      silent_on_trap, my_principal);

  // '(record {"key1"        = record { "key2"        = record {"key3"         = "value1" : text;}}})'
  // '(record {1_191_633_330 = record { 1_191_633_331 = record { 1_191_633_332 = "value1" };
  // -> same
  // Candid with only used type tables, as created by didc, with type tables (record1,2,3)
  mockIC.run_test(
      "roundtrip_record_record_record 1", roundtrip_record_record_record,
      "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531",
      "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531",
      silent_on_trap, my_principal);
  // Candid with only used type tables, as created by icpp-pro, with type tables flipped (record3,2,1)
  mockIC.run_test(
      "roundtrip_record_record_record 2", roundtrip_record_record_record,
      "4449444c036c01b4c39bb804716c01b3c39bb804006c01b2c39bb8040101020676616c756531",
      "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531",
      silent_on_trap, my_principal);
  // candid_in contains unused type tables, as created by older version of icpp. Must work too.
  mockIC.run_test(
      "roundtrip_record_record_record 3", roundtrip_record_record_record,
      "4449444c046c006c01b4c39bb804716c01b3c39bb804016c01b2c39bb8040201030676616c756531",
      "4449444c036c01b2c39bb804016c01b3c39bb804026c01b4c39bb8047101000676616c756531",
      silent_on_trap, my_principal);

  // '(record {"names" = vec { "H1N" : text; "H2N" : text}; "values" = vec { "H1V" : text; "H2V" : text};})'
  // '(record {835_838_106 = ...})'
  // -> same
  // Candid with only used type tables
  mockIC.run_test(
      "roundtrip_record_vec_text 1", roundtrip_record_vec_text,
      "4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e",
      "4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e",
      silent_on_trap, my_principal);
  // candid_in contains unused type table. Also need to be able to decode this.
  mockIC.run_test(
      "roundtrip_record_vec_text 2", roundtrip_record_vec_text,
      "4449444c036c006d716c02e287dcfd0401c89f92b409010102020348315603483256020348314e0348324e",
      "4449444c026c02e287dcfd0401c89f92b409016d710100020348315603483256020348314e0348324e",
      silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Record with Opt fields

  //
  // Test 1: Both fields are provided with actual values
  // from_wire:
  // '(1 : nat8, record {field3 = opt ("hello" : text); field1 = opt (16 : nat16)})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 1", roundtrip_record_opt,
      "4449444c036c02b79cba840801b99cba8408026e7a6e71027b0001011000010568656c6c6f",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 2: Both fields have no value
  //      a: Both fields are provided as 'null'
  // from_wire:
  // '(2 : nat8, record {field3 = opt (null : null); field1 = opt (null : null)})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 2a", roundtrip_record_opt,
      "4449444c026c02b79cba840801b99cba8408016e7f027b00020101",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 2: Both fields have no value
  //      b: Both fields are omitted
  // from_wire:
  // '(2 : nat8, record {})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 2 b", roundtrip_record_opt,
      "4449444c016c00027b0002",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 3: Only field1 has a value
  //      a: field1 is provided with actual value, field3 is provided as null
  // from_wire:
  // '(3 : nat8, record {field3 = opt (null : null); field1 = opt (16 : nat16) })'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 3a", roundtrip_record_opt,
      "4449444c036c02b79cba840801b99cba8408026e7a6e7f027b000301100001",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 3: Only field1 has a value
  //      b: field1 is provided with actual value, field3 is omitted
  // from_wire:
  // '(3 : nat8, record {field1 = opt (16 : nat16) })'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 3b", roundtrip_record_opt,
      "4449444c026c01b79cba8408016e7a027b0003011000",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 4: Only field3 has a value
  //      a: field1 is provided as null, field3 is provided with actual value,
  // from_wire:
  // '(4 : nat8, record {field3 = opt ("hello" : text);field1 = opt (null : null)})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 4a", roundtrip_record_opt,
      "4449444c036c02b79cba840801b99cba8408026e7f6e71027b000401010568656c6c6f",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 4: Only field3 has a value
  //      b: field1 is omitted, field3 is provided with actual value
  // from_wire:
  // '(4 : nat8, record {field3 = opt ("hello" : text);})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 4b", roundtrip_record_opt,
      "4449444c026c01b99cba8408016e71027b0004010568656c6c6f",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Record with Opt Variant fields

  //
  // Test 1: Both fields are provided with actual values
  // from_wire:
  // '(1 : nat8, record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 1", roundtrip_record_opt_variant,
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171027b000101000100054572726f72",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 2: Both fields have no value
  //      a: Both fields are provided as 'null'
  // from_wire:
  // '(2 : nat8, record {field3 = opt (null : null); field1 = opt (null : null)})'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 2a", roundtrip_record_opt_variant,
      "4449444c026c02b79cba840801b99cba8408016e7f027b00020101",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 2: Both fields have no value
  //      b: Both fields are omitted
  // from_wire:
  // '(2 : nat8, record {})'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 2 b", roundtrip_record_opt_variant,
      "4449444c016c00027b0002",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 3: Only field1 has a value
  //      a: field1 is provided with actual value, field3 is provided as null
  // from_wire:
  // '(3 : nat8, record {field3 = opt (null : null); field1 = opt (variant { Ok }) })'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 3a", roundtrip_record_opt_variant,
      "4449444c046c02b79cba840801b99cba8408036e026b01bc8a017f6e7f027b0003010001",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 3: Only field1 has a value
  //      b: field1 is provided with actual value, field3 is omitted
  // from_wire:
  // '(3 : nat8, record {field1 = opt (variant { Ok }) })'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 3b", roundtrip_record_opt_variant,
      "4449444c036c01b79cba8408016e026b01bc8a017f027b00030100",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 4: Only field3 has a value
  //      a: field1 is provided as null, field3 is provided with actual value,
  // from_wire:
  // '(4 : nat8, record {field3 = opt (variant { Err = "Error" : text});field1 = opt (null : null)})'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 4a", roundtrip_record_opt_variant,
      "4449444c046c02b79cba840801b99cba8408026e7f6e036b01c5fed20171027b0004010100054572726f72",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // Test 4: Only field3 has a value
  //      b: field1 is omitted, field3 is provided with actual value
  // from_wire:
  // '(4 : nat8, record {field3 = opt (variant { Err = "Error" : text});})'
  // to_wire:
  // -> '(record {field3 = opt (variant { Err = "Error" : text}); field1 = opt (variant { Ok })})'
  mockIC.run_test(
      "roundtrip_record_opt_variant 4b", roundtrip_record_opt_variant,
      "4449444c036c01b99cba8408016e026b01c5fed20171027b00040100054572726f72",
      "4449444c056c02b79cba840801b99cba8408036e026b01bc8a017f6e046b01c5fed20171010001000100054572726f72",
      silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Record with Vec Record field (headers of http_request)
  // '(record { headers = vec { record {name = "H1N" : text; value = "H1V"}; record {name = "H2N" : text; value = "H2V"}; record {name = "H3N" : text; value = "H3V"}; } })'
  // -> same
  // Use compact type table of didc
  mockIC.run_test(
      "roundtrip_record_vec_record", roundtrip_record_vec_record,
      "4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      "4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);
  // Use larger type table of icpp
  mockIC.run_test(
      "roundtrip_record_vec_record 2", roundtrip_record_vec_record,
      "4449444c096c02f1fee18d0301cbe4fdc704016d716c006c02f1fee18d0371cbe4fdc704716d036c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc704716c02f1fee18d0371cbe4fdc704716c01c6a4a1980604010803034831560348314e034832560348324e034833560348334e",
      "4449444c036c01c6a4a19806016d026c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);

  // Record with Vec Record field (headers of http_request)
  // '(record { headers = vec { record { "host"; "5ugrv-zqaaa-aaaag-acfna-cai.raw.icp0.io" };record { "x-real-ip"; "21.98.241.245" }; record { "x-forwarded-for"; "21.98.241.245" }; record { "x-forwarded-proto"; "https" }; record { "x-request-id"; "d9b41db4-4e97-8276-14f1-6db7d007b57d" }; record { "user-agent"; "curl/7.81.0" }; record { "accept"; "*/*" }; }; })'
  // -> same
  // Use compact type table of didc
  mockIC.run_test(
      "roundtrip_http_headers", roundtrip_http_headers,
      "4449444c036c01c6a4a19806016d026c020071017101000704686f73742735756772762d7a716161612d61616161672d6163666e612d6361692e7261772e696370302e696f09782d7265616c2d69700d32312e39382e3234312e3234350f782d666f727761726465642d666f720d32312e39382e3234312e32343511782d666f727761726465642d70726f746f0568747470730c782d726571756573742d69642464396234316462342d346539372d383237362d313466312d3664623764303037623537640a757365722d6167656e740b6375726c2f372e38312e3006616363657074032a2f2a",
      "4449444c036c01c6a4a19806016d026c020071017101000704686f73742735756772762d7a716161612d61616161672d6163666e612d6361692e7261772e696370302e696f09782d7265616c2d69700d32312e39382e3234312e3234350f782d666f727761726465642d666f720d32312e39382e3234312e32343511782d666f727761726465642d70726f746f0568747470730c782d726571756573742d69642464396234316462342d346539372d383237362d313466312d3664623764303037623537640a757365722d6167656e740b6375726c2f372e38312e3006616363657074032a2f2a",
      silent_on_trap, my_principal);

  // ----------------------------------------------------------------------------------
  // Opt Record Variant
  // '(opt ( record {field1 = "hello" : text; field2 = variant {fieldv = 16 : int}; field3 = "bye" : text; } ))' -> same
  mockIC.run_test(
      "roundtrip_opt_record_variant", roundtrip_opt_record_variant,
      "4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01fc9cba84087c0100010568656c6c6f001003627965",
      "4449444c036e016c03b79cba840871b89cba840802b99cba8408716b01fc9cba84087c0100010568656c6c6f001003627965",
      silent_on_trap, my_principal);

  // ----------------------------------------------------------------------------------
  // Variant
  //
  // Candid's Variant has two options for the Type Table
  // (1) only include the type table of the variant's value
  // (2) include the type table of all the variant's cases

  // '(variant { Ok })' -> same
  mockIC.run_test("roundtrip_variant_ok (1)", roundtrip_variant_ok,
                  "4449444c016b01bc8a017f010000", // (1)
                  "4449444c016b01bc8a017f010000", silent_on_trap, my_principal);
  mockIC.run_test("roundtrip_variant_ok (2)", roundtrip_variant_ok,
                  "4449444c016b02bc8a017fc5fed20171010000", // (2)
                  "4449444c016b01bc8a017f010000", silent_on_trap, my_principal);

  // '(variant { Err = "Error" : text})' -> same
  mockIC.run_test("roundtrip_variant_err (1)", roundtrip_variant_err,
                  "4449444c016b01c5fed20171010000054572726f72", // (1)
                  "4449444c016b01c5fed20171010000054572726f72", silent_on_trap,
                  my_principal);
  mockIC.run_test("roundtrip_variant_err (2)", roundtrip_variant_err,
                  "4449444c016b02bc8a0171c5fed20171010001054572726f72", // (2)
                  "4449444c016b01c5fed20171010000054572726f72", silent_on_trap,
                  my_principal);

  // See my_canister.did for the custom type definitions
  // from_wire:
  //   Result          Result                        Result_1                           Result_1                      Result_2                           Result_2
  // '(variant { Ok }, variant { Err = 404 : nat16}, variant { Ok = "All good" : text}, variant { Err = 500 : nat16}, variant { Ok = "All good" : text}, variant { Err = "Error" : text})'
  // to_wire: same
  /* didc decode shows the hashed ids:
  (
    variant { 17_724 },
    variant { 3_456_837 = 404 : nat16 },
    variant { 17_724 = "All good" },
    variant { 3_456_837 = 500 : nat16 },
    variant { 17_724 = "All good" },
    variant { 3_456_837 = "Error" },
  )
  */
  mockIC.run_test(
      "roundtrip_variant 1", roundtrip_variant,
      "4449444c046b01bc8a017f6b01c5fed2017a6b01bc8a01716b01c5fed2017106000102010203000094010008416c6c20676f6f6400f4010008416c6c20676f6f6400054572726f72",
      "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
      silent_on_trap, my_principal);
  mockIC.run_test(
      "roundtrip_variant 2", roundtrip_variant,
      "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
      "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
      silent_on_trap, my_principal);
  mockIC.run_test(
      "roundtrip_variant 3", roundtrip_variant,
      "4449444c066b02bc8a017fc5fed2017a6b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed201716b02bc8a0171c5fed2017106000102030405000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
      "4449444c036b02bc8a017fc5fed2017a6b02bc8a0171c5fed2017a6b02bc8a0171c5fed2017106000001010202000194010008416c6c20676f6f6401f4010008416c6c20676f6f6401054572726f72",
      silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Variant with Opt field

  //
  // Test 1: Field is provided with a value
  // from_wire:
  // '(1 : nat8, variant {Err = opt ("Error" : text)})'
  // to_wire:
  // -> '(variant { 3_456_837 = opt "Error" })'
  mockIC.run_test("roundtrip_variant_opt 1", roundtrip_variant_opt,
                  "4449444c026b01c5fed201016e71027b00010001054572726f72",
                  "4449444c026b01c5fed201016e7101000001054572726f72",
                  silent_on_trap, my_principal);

  // Test 2: Field has no value
  //      a: Field is provided as 'null'
  // from_wire:
  // '(2 : nat8, variant {Err = opt (null : null)})'
  // to_wire:
  // -> '(variant { 3_456_837 = opt "Error" })'
  mockIC.run_test("roundtrip_variant_opt 2a", roundtrip_variant_opt,
                  "4449444c026b01c5fed201016e7f027b00020001",
                  "4449444c026b01c5fed201016e7101000001054572726f72",
                  silent_on_trap, my_principal);

  // ---------------------------------------------------------------------------------
  // Forward Compatibility Tests
  //
  // See: A Candid explainer: Opt is special
  //      https://www.joachim-breitner.de/blog/784-A_Candid_explainer__Opt_is_special
  //
  // Forward compatibility of service interfaces:
  // Interfaces can evolve without breaking old clients by using Opt:
  //  (-) Additional Opt args
  //  (-) Additional Opt fields in Record or Variant
  //
  //  -> These additional Opts are read & discarded during Candid deserialization
  //
  // Arguments are positional: additional arguments come after the expected
  // ones. An additional argument before an expected one is not skipped.
  mockIC.run_trap_test("roundtrip_bool_true with an additional Opt before it",
                       roundtrip_bool_true, "4449444c016e7f03007e00010101",
                       silent_on_trap, my_principal, "Expected bool");

  // '(true, opt (null: null), opt (null: null))' -> '(true)'
  mockIC.run_test("roundtrip_bool_true with additional Opt 1",
                  roundtrip_bool_true, "4449444c016e7f037e0000010101",
                  "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt ("extra 1": text), opt (101: nat8))' -> '(true)'
  mockIC.run_test("roundtrip_bool_true with additional Opt 2",
                  roundtrip_bool_true,
                  "4449444c026e716e7b037e0001010107657874726120310165",
                  "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt ( record {field2 = "f2" : text; field1 = 16 : nat16} ), opt (101: nat8))' -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 3", roundtrip_bool_true,
      "4449444c036e016c02b79cba84087ab89cba8408716e7b037e0002010110000266320165",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt ( variant { Ok } ), opt (variant { Err = "Error" : text}))' -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 4", roundtrip_bool_true,
      "4449444c046e016b01bc8a017f6e036b01c5fed20171037e00020101000100054572726f72",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (variant { Err = "Error" : text}), opt ( variant { Ok } ))' -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 5", roundtrip_bool_true,
      "4449444c046e016b01c5fed201716e036b01bc8a017f037e0002010100054572726f720100",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt ( record {field1 = "hello" : text} ), opt (variant { Err = "Error" : text}), opt ( variant { Ok } ), opt ( record {field2 = "bye" : text} ))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 6", roundtrip_bool_true,
      "4449444c086e016c01b79cba8408716e036b01c5fed201716e056b01bc8a017f6e076c01b89cba840871057e0002040601010568656c6c6f0100054572726f7201000103627965",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (record {opt (variant {field1 = "hello" : text})}), opt (variant { Err = "Error" : text}), opt ( variant { Ok } ), opt (record {opt (variant {field2 = "bye" : text})}))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 7", roundtrip_bool_true,
      "4449444c0c6e016c0100026e036b01b79cba8408716e056b01c5fed201716e076b01bc8a017f6e096c01000a6e0b6b01b89cba840871057e00040608010101000568656c6c6f0100054572726f72010001010003627965",
      "4449444c00017e01", silent_on_trap, my_principal);

  // Test complex but valid opt variant with opt variant field
  // '(true, opt (variant { Err = opt (variant { Err = "Error" : text}) }), opt ( variant { Ok } ), opt (variant { Err = opt (variant { Err = "Error" : text}) }))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 8", roundtrip_bool_true,
      "4449444c066e016b01c5fed201026e036b01c5fed201716e056b01bc8a017f047e0004000101000100054572726f72010001000100054572726f72",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (record {opt (variant { Err = opt (variant { Err = "Error" : text}) })}), opt (variant { Err = "Error" : text}), opt ( variant { Ok } ), opt (record {opt (variant { Err = opt (variant { Err = "Error" : text}) })}))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 9", roundtrip_bool_true,
      "4449444c086e016c0100026e036b01c5fed201046e056b01c5fed201716e076b01bc8a017f057e00040600010101000100054572726f720100054572726f7201000101000100054572726f72",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (vec { 101 : nat16; 102 : nat16; 103 : nat16 }), opt (vec { 101 : nat16; 102 : nat16; 103 : nat16 }))' -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 10", roundtrip_bool_true,
      "4449444c026e016d7a037e00000101036500660067000103650066006700",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (vec { record {field1 = "hello1" : text; field2 = "bye1" : text}; record {field1 = "hello2" : text; field2 = "bye2" : text}; record {field1 = "hello2" : text; field3 = "bye3" : text} }), opt (vec { record {field1 = "hello1" : text; field2 = "bye1" : text}; record {field1 = "hello2" : text; field2 = "bye2" : text}; record {field1 = "hello2" : text; field3 = "bye3" : text} }))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 11", roundtrip_bool_true,
      "4449444c036e016d026c02b79cba840871b89cba840871037e00000101030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f32046279653301030668656c6c6f3104627965310668656c6c6f3204627965320668656c6c6f320462796533",
      "4449444c00017e01", silent_on_trap, my_principal);

  // '(true, opt (vec { record {field1 = "hello1" : text; field2 = variant {fieldv = 1 : int}; field3 = "bye1" : text}; record {field1 = "hello2" : text; field2 = variant {fieldv = 2 : int}; field3 = "bye2" : text}; record {field1 = "hello2" : text; field2 = variant {fieldv = 2 : int}; field3 = "bye2" : text} }), opt (vec { record {field1 = "hello1" : text; field2 = variant {fieldv = 1 : int}; field3 = "bye1" : text}; record {field1 = "hello2" : text; field2 = variant {fieldv = 2 : int}; field3 = "bye2" : text}; record {field1 = "hello2" : text; field2 = variant {fieldv = 2 : int}; field3 = "bye2" : text} }))'
  // -> '(true)'
  mockIC.run_test(
      "roundtrip_bool_true with additional Opt 12", roundtrip_bool_true,
      "4449444c046e016d026c03b79cba840871b89cba840803b99cba8408716b01fc9cba84087c037e00000101030668656c6c6f31000104627965310668656c6c6f32000204627965320668656c6c6f320002046279653201030668656c6c6f31000104627965310668656c6c6f32000204627965320668656c6c6f3200020462796532",
      "4449444c00017e01", silent_on_trap, my_principal);

  // Test 1: Both fields are provided with actual values
  //  fwc a: Additional Opt fields at the beginning, in the middle and the end
  // from_wire:
  // '(1 : nat8, record {field4 = opt ("end opt" : text); field3 = opt ("hello" : text); field2 = opt ("middle opt" : text); field1 = opt (16 : nat16); field0 = opt ("start opt" : text);})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "hello" })'
  mockIC.run_test(
      "roundtrip_record_opt 1 fwc a", roundtrip_record_opt,
      "4449444c036c05b69cba840801b79cba840802b89cba840801b99cba840801ba9cba8408016e716e7a027b000101097374617274206f7074011000010a6d6964646c65206f7074010568656c6c6f0107656e64206f7074",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Test 1: Both fields are provided with actual values
  //  fwc b: Additional Opt null fields at the beginning, in the middle and the end
  // from_wire:
  // '(1 : nat8, record {field4 = opt (null : null); field3 = opt ("hello" : text); field2 = opt (null : null); field1 = opt (16 : nat16); field0 = opt (null : null);})'
  // to_wire:
  // -> '(record { 2_156_826_167 = opt (16 : nat16); 2_156_826_168 = opt "f2" })'
  mockIC.run_test(
      "roundtrip_record_opt 1 fwc b", roundtrip_record_opt,
      "4449444c046c05b69cba840801b79cba840802b89cba840801b99cba840803ba9cba8408016e7f6e7a6e71027b00010101100001010568656c6c6f01",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // vec record with additional Opt fields in the record
  // '(vec { record {val = opt ("begin opt" : text); 1000000000 = opt ("middle opt" : text); name_ = opt ("end opt" : text); name = "H1N" : text; value = "H1V"}; record {val = opt ("begin opt" : text); 1000000000 = opt ("middle opt" : text); name_ = opt ("end opt" : text); name = "H2N" : text; value = "H2V"}; record {val = opt ("begin opt" : text); 1000000000 = opt ("middle opt" : text); name_ = opt ("end opt" : text); name = "H3N" : text; value = "H3V"}; })'
  //   (
  //     vec {
  //         record {
  //         5_889_761 = opt "begin opt";
  //         834_174_833 = "H1V";
  //         1_000_000_000 = opt "middle opt";
  //         1_224_700_491 = "H1N";
  //         2_525_269_940 = opt "end opt";
  //         };
  //         record {
  //         5_889_761 = opt "begin opt";
  //         834_174_833 = "H2V";
  //         1_000_000_000 = opt "middle opt";
  //         1_224_700_491 = "H2N";
  //         2_525_269_940 = opt "end opt";
  //         };
  //         record {
  //         5_889_761 = opt "begin opt";
  //         834_174_833 = "H3V";
  //         1_000_000_000 = opt "middle opt";
  //         1_224_700_491 = "H3N";
  //         2_525_269_940 = opt "end opt";
  //         };
  //     },
  //   )
  // -> vec with records, but without the opt fields
  mockIC.run_test(
      "roundtrip_vec_record w opts", roundtrip_vec_record,
      "4449444c036d016c05e1bde70202f1fee18d03718094ebdc0302cbe4fdc70471b49f92b409026e710100030109626567696e206f707403483156010a6d6964646c65206f70740348314e0107656e64206f70740109626567696e206f707403483256010a6d6964646c65206f70740348324e0107656e64206f70740109626567696e206f707403483356010a6d6964646c65206f70740348334e0107656e64206f7074",
      "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);

  // vec record with additional Opt fields in the record
  // '(vec { record {val = opt (variant { Okbegin }); 1000000000 = opt (variant { Okmiddle }); name_ = opt (variant { Err = "End" : text}); name = "H1N" : text; value = "H1V"}; record {val = opt (variant { Okbegin }); 1000000000 = opt (variant { Okmiddle }); name_ = opt (variant { Err = "End" : text}); name = "H2N" : text; value = "H2V"}; record {val = opt (variant { Okbegin }); 1000000000 = opt (variant { Okmiddle }); name_ = opt (variant { Err = "End" : text}); name = "H3N" : text; value = "H3V"}; })'
  //   (
  //     vec {
  //         record {
  //         5_889_761 = opt variant { 1_302_670_189 };
  //         834_174_833 = "H1V";
  //         1_000_000_000 = opt variant { 1_416_146_321 };
  //         1_224_700_491 = "H1N";
  //         2_525_269_940 = opt variant { 3_456_837 = "End" };
  //         };
  //         record {
  //         5_889_761 = opt variant { 1_302_670_189 };
  //         834_174_833 = "H2V";
  //         1_000_000_000 = opt variant { 1_416_146_321 };
  //         1_224_700_491 = "H2N";
  //         2_525_269_940 = opt variant { 3_456_837 = "End" };
  //         };
  //         record {
  //         5_889_761 = opt variant { 1_302_670_189 };
  //         834_174_833 = "H3V";
  //         1_000_000_000 = opt variant { 1_416_146_321 };
  //         1_224_700_491 = "H3N";
  //         2_525_269_940 = opt variant { 3_456_837 = "End" };
  //         };
  //     },
  //     )
  // -> vec with records, but without the opt fields
  mockIC.run_test(
      "roundtrip_vec_record w opt variant", roundtrip_vec_record,
      "4449444c086d016c05e1bde70202f1fee18d03718094ebdc0304cbe4fdc70471b49f92b409066e036b01edd694ed047f6e056b0191dba2a3057f6e076b01c5fed2017101000301000348315601000348314e010003456e6401000348325601000348324e010003456e6401000348335601000348334e010003456e64",
      "4449444c026d016c02f1fee18d0371cbe4fdc70471010003034831560348314e034832560348324e034833560348334e",
      silent_on_trap, my_principal);

  // ----------------------------------------------------------------------------------
  // Trap testing
  //

  // Verify that a Deserialization traps if an argument is missing
  // '()' goes in, but it expects '(bool)'. (Additional arguments, such as
  // '(true, true)', are skipped, as the spec says.)
  mockIC.run_trap_test("trap_wrong_number_of_args", trap_wrong_number_of_args,
                       "4449444c0000", silent_on_trap);

  // Verify that a canister traps if from_wire is called more than once
  // '(true)' -> '(true)'  (But it never returns, it traps)
  mockIC.run_trap_test("trap_multiple_calls_from_wire",
                       trap_multiple_calls_from_wire, "4449444c00017e01",
                       silent_on_trap);

  // Verify that a canister traps if to_wire is called more than once
  // '(true)' -> '(true)'  (But it never returns, it traps)
  mockIC.run_trap_test("trap_multiple_calls_to_wire",
                       trap_multiple_calls_to_wire, "4449444c00017e01",
                       silent_on_trap);

  // Verify that a Record traps on hash collission
  try {
    CandidTypeRecord r;
    r.append("syndactyle", CandidTypeText("some text"));
    r.append("rectum", CandidTypeText("another text"));
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 1a");
  } catch (const std::exception &e) {
  }

  // Verify that a record traps if one of the records's id (hash) on wire does not match expected
  // Expecting:
  // '(record {"name" = "C++ Developer"; "secret float64" = 0.01 : float64; "secret int" = 11 : int;})'
  // '(record {1_224_700_491 = "C++ Developer"; 1_274_861_098 = 0.01 : float64; 2_143_348_543 = 11 : int;})'
  // Sending
  // '(record {"name" = "C++ Developer"; "public float64" = 0.01 : float64; "secret int" = 11 : int;})'
  mockIC.run_trap_test(
      "roundtrip_record (trap)", roundtrip_record,
      "4449444c016c03e3d2a2c10172cbe4fdc70471bfce83fe077c01007b14ae47e17a843f0d432b2b20446576656c6f7065720b",
      silent_on_trap);

  // Both fields are provided with actual values, with an additional non-Opt at the beginning,
  // which is decoded & discarded (record width subtyping)
  // from_wire:
  // '(1 : nat8, record {field4 = opt (null : null); field3 = opt ("hello" : text); field2 = opt (null : null); field1 = opt (16 : nat16); field0 = "f0 non opt";})'
  mockIC.run_test(
      "roundtrip_record_opt 1 fwc c", roundtrip_record_opt,
      "4449444c046c05b69cba840871b79cba840801b89cba840802b99cba840803ba9cba8408026e7a6e7f6e71027b00010a6630206e6f6e206f707401100001010568656c6c6f01",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Both fields are provided with actual values, with an additional non-Opt in the middle,
  // which is decoded & discarded (record width subtyping)
  // from_wire:
  // '(1 : nat8, record {field4 = opt (null : null); field3 = opt ("hello" : text); field2 = "f2 non opt"; field1 = opt (16 : nat16); field0 = opt ("start opt" : text);})'
  mockIC.run_test(
      "roundtrip_record_opt 1 fwc d", roundtrip_record_opt,
      "4449444c046c05b69cba840801b79cba840802b89cba840871b99cba840801ba9cba8408036e716e7a6e7f027b000101097374617274206f70740110000a6632206e6f6e206f7074010568656c6c6f01",
      "4449444c036c02b79cba840801b99cba8408026e7a6e710100011000010568656c6c6f",
      silent_on_trap, my_principal);

  // Verify that a variant traps if the variant's id (hash) on wire does not match expected
  // '(variant { Blah = "BlahBlah" : text})' goes in, but it expects a variant option "Err"
  mockIC.run_trap_test("roundtrip_variant_err (trap 1)", roundtrip_variant_err,
                       "4449444c016b01d1bac9df027101000008426c6168426c6168",
                       silent_on_trap);

  // Verify that a variant traps if the variant's id (hash) on wire is ok, but type does not match
  // '(variant { Err = 1 : nat16})' goes in, but it expects a variant option "Err" : text
  mockIC.run_trap_test("roundtrip_variant_err  (trap 1)", roundtrip_variant_err,
                       "4449444c016b01c5fed2017a0100000100", silent_on_trap);

  // ------------------------------------------------------------------------
  // Trap test for variant.
  // Field has a new label, which must trap, even if the field is defined as opt
  // (See forum: https://forum.dfinity.org/t/question-about-record-variant-with-opt-fields-in-light-of-forward-compatibility/24567/2?u=icpp)

  //  -> same
  // from_wire:
  // Expecting: '(variant { Ok  })'
  // Receiving: '(variant { New })'
  // to_wire:
  // -> trap
  mockIC.run_trap_test("roundtrip_variant_ok trap", roundtrip_variant_ok,
                       "4449444c016b01c090ee017f010000", silent_on_trap,
                       my_principal);
  // from_wire:
  // Expecting: '(2 : nat8, variant {Err = opt (---)})'
  // Receiving: '(2 : nat8, variant {New = opt (null : null)})'
  // to_wire:
  // -> trap
  mockIC.run_trap_test("roundtrip_variant_opt 2a trap 1", roundtrip_variant_opt,
                       "4449444c026b01c090ee01016e7f027b00020001",
                       silent_on_trap, my_principal);
  // from_wire:
  // Expecting: '(2 : nat8, variant {Err = opt (---)})'
  // Receiving: '(2 : nat8, variant {New})'
  // to_wire:
  // -> trap
  mockIC.run_trap_test("roundtrip_variant_opt 2a trap 2", roundtrip_variant_opt,
                       "4449444c016b01c090ee017f027b000200", silent_on_trap,
                       my_principal);

  //
  // Verify wrong text representations of of Principal
  // https://internetcomputer.org/docs/current/references/id-encoding-spec#decode
  // {
  //   std::string s = "w3gef-eqbaj";
  //   CandidTypePrincipal p = CandidTypePrincipal(s);
  // }
  try {
    std::string s =
        "aaaaa-aaaaa-bbbbb-bbbbb-22222-22222-33333-33333-44444-44444-5555";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2a");
  } catch (const std::exception &e) {
  }
  try {
    std::string s =
        "aaaaa-aaaaa-bbbbb-bbbbb-22222-22222-33333-33333-44444-44444-555";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2b");
  } catch (const std::exception &e) {
  }
  try {
    std::string s = "a2345-678";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2c");
  } catch (const std::exception &e) {
  }
  try {
    std::string s = "2ibo7-dib";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2d");
  } catch (const std::exception &e) {
  }
  try {
    std::string s = "2ibo7dia";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2e");
  } catch (const std::exception &e) {
  }
  try {
    std::string s = "2ibo-7dia";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2f");
  } catch (const std::exception &e) {
  }
  try {
    std::string s = "2ibo7--dia";
    CandidTypePrincipal p = CandidTypePrincipal(s);
    ICPP_HOOKS::trap(std::string(__func__) + ": did not trap 2g");
  } catch (const std::exception &e) {
  }
  // ------------------------------------------------------------------------
  // 128-bit cycles & certified data (step 02 of the IC0-parity roadmap)

  // '()' -> '(0 : int)' - ingress path: no cycles attached
  mockIC.run_test("test_cycles", test_cycles, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);

  // Accept flow with cycles attached (mock msg-cycles state is sticky)
  mockIC.set_msg_cycles_available(5000);
  mockIC.run_test("native_cycles_accept_flow", native_cycles_accept_flow,
                  "4449444c0000", "4449444c0000", silent_on_trap, my_principal);
  mockIC.set_msg_cycles_available(0);

  mockIC.run_test("native_store_string_orthogonal",
                  native_store_string_orthogonal, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);

  mockIC.set_msg_cycles_refunded(750);
  mockIC.run_test("native_refunded_in_reject_callback",
                  native_refunded_in_reject_callback, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.set_msg_cycles_refunded(0);

  // Entry-context guard: refunded cycles only exist in reply/reject callbacks
  mockIC.run_trap_test("native_refunded_from_update",
                       native_refunded_from_update, "4449444c0000",
                       silent_on_trap, my_principal);

  // '()' -> '()'
  mockIC.run_test("test_certified_data_set", test_certified_data_set,
                  "4449444c0000", "4449444c0000", silent_on_trap, my_principal);
  {
    std::vector<uint8_t> expected(32);
    for (size_t i = 0; i < expected.size(); ++i) {
      expected[i] = (uint8_t)i;
    }
    if (mockIC.get_certified_data() != expected) {
      std::cout << "\nTest: 'certified_data stored in mock' Failed\n";
      return 1;
    }
    std::cout << "Test: certified_data stored in mock: Passed\n";
  }

  // The IC's 32-byte limit on certified data
  mockIC.run_trap_test("native_certified_data_33_bytes",
                       native_certified_data_33_bytes, "4449444c0000",
                       silent_on_trap, my_principal);

  // '()' -> '(1 : int)' - no data certificate in the mock by default
  mockIC.run_test("test_data_certificate absent", test_data_certificate,
                  "4449444c0000", "4449444c00017c01", silent_on_trap,
                  my_principal);

  // '()' -> '(0 : int)' - with a certificate installed in the mock
  mockIC.set_data_certificate(std::vector<uint8_t>{0xde, 0xad, 0xbe, 0xef});
  mockIC.run_test("test_data_certificate present", test_data_certificate,
                  "4449444c0000", "4449444c00017c00", silent_on_trap,
                  my_principal);
  mockIC.clear_data_certificate();

  // Entry-context guard: the certificate is only readable in a query
  mockIC.run_trap_test("native_get_certificate_from_update",
                       native_get_certificate_from_update, "4449444c0000",
                       silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Entry-context retrofit of the pre-existing wrappers (step 02b)

  // Constructing IC_API in entries without msg_arg_data must not trap
  mockIC.run_test("native_ctor_pre_upgrade", native_ctor_pre_upgrade,
                  "4449444c0000", "", silent_on_trap, my_principal);
  mockIC.run_test("native_ctor_reject_callback", native_ctor_reject_callback,
                  "4449444c0000", "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_test("native_ctor_cleanup_callback", native_ctor_cleanup_callback,
                  "4449444c0000", "", silent_on_trap, my_principal);

  // get_caller returns the real caller in heartbeat/timer entries
  mockIC.run_test("native_caller_in_heartbeat", native_caller_in_heartbeat,
                  "4449444c0000", "", silent_on_trap, my_principal);

  // Once a call was answered, it cannot be answered again
  mockIC.run_trap_test("native_append_after_reply", native_append_after_reply,
                       "4449444c0000", silent_on_trap, my_principal,
                       "already answered");
  mockIC.run_trap_test("native_reply_after_reject", native_reply_after_reject,
                       "4449444c0000", silent_on_trap, my_principal,
                       "already answered");
  mockIC.run_trap_test("native_reject_after_reply", native_reject_after_reply,
                       "4449444c0000", silent_on_trap, my_principal,
                       "already answered");
  // A trap drops the calls and the answer of its message
  {
    mockIC.set_auto_drain(false);
    const __uint128_t balance = mockIC.get_canister_self_cycle_balance();
    MockIC::CallHandle trapped = mockIC.start_call(
        "native_oneway_reply_then_trap", native_oneway_reply_then_trap,
        "4449444c0000", my_principal);
    if (mockIC.pending_calls() != 0 || !mockIC.was_rejected(trapped) ||
        mockIC.get_canister_self_cycle_balance() != balance) {
      std::cout << "FAIL: a trap must drop the calls and the reply\n";
      return 1;
    }
    MockIC::CallHandle replied =
        mockIC.start_call("native_oneway_then_reply", native_oneway_then_reply,
                          "4449444c0000", my_principal);
    if (mockIC.pending_calls() != 1 || mockIC.was_rejected(replied) ||
        mockIC.get_canister_self_cycle_balance() != balance - 1000) {
      std::cout << "FAIL: without a trap, the call is queued\n";
      return 1;
    }
    mockIC.drain();
    mockIC.set_auto_drain(true);
  }
  // Another call is in flight: a raw call that is dropped leaves its count
  add_calls_in_flight(1);
  mockIC.run_trap_test("native_raw_call_then_trap", native_raw_call_then_trap,
                       "4449444c0000", silent_on_trap, my_principal,
                       "traps after a raw call");
  if (IC_API::calls_in_flight() != 1) {
    std::cout << "FAIL: a raw call must not change calls_in_flight\n";
    return 1;
  }
  add_calls_in_flight(-1);
  mockIC.run_trap_test("native_drain_in_message", native_drain_in_message,
                       "4449444c0000", silent_on_trap, my_principal,
                       "a message is running");

  // Timer-family guards: refused in query & inspect_message entries
  mockIC.run_trap_test("native_set_timer_from_query",
                       native_set_timer_from_query, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_cancel_all_timers_from_inspect",
                       native_cancel_all_timers_from_inspect, "4449444c0000",
                       silent_on_trap, my_principal);

  // No stale entry after the inspect-entry IC_API above was destroyed
  mockIC.run_test("native_timers_without_ic_api", native_timers_without_ic_api,
                  "4449444c0000", "", silent_on_trap, my_principal);

  // Positive control: timers keep working from an update entry
  mockIC.run_test("native_timers_from_update", native_timers_from_update,
                  "4449444c0000", "4449444c0000", silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // The Mock IC refuses ic0 calls where the replica does (step 02e)

  // msg_arg_data is refused in pre_upgrade, reject, cleanup & heartbeat
  mockIC.run_trap_test("native_arg_data_size_in_pre_upgrade",
                       native_arg_data_size_in_pre_upgrade, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_arg_data_copy_in_pre_upgrade",
                       native_arg_data_copy_in_pre_upgrade, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_arg_data_size_in_reject_callback",
                       native_arg_data_size_in_reject_callback, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_arg_data_size_in_cleanup_callback",
                       native_arg_data_size_in_cleanup_callback, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_arg_data_size_in_heartbeat",
                       native_arg_data_size_in_heartbeat, "4449444c0000",
                       silent_on_trap, my_principal);

  // msg_caller & canister_self are refused in canister_start
  mockIC.run_trap_test("native_caller_size_in_start",
                       native_caller_size_in_start, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_canister_self_size_in_start",
                       native_canister_self_size_in_start, "4449444c0000",
                       silent_on_trap, my_principal);

  // Positive controls
  mockIC.run_test("native_arg_data_size_in_update",
                  native_arg_data_size_in_update, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_test("native_caller_size_in_pre_upgrade",
                  native_caller_size_in_pre_upgrade, "4449444c0000", "",
                  silent_on_trap, my_principal);
  mockIC.run_test("native_arg_data_size_without_ic_api",
                  native_arg_data_size_without_ic_api, "4449444c0000", "",
                  silent_on_trap, my_principal);
  mockIC.run_test("native_ctor_start", native_ctor_start, "4449444c0000", "",
                  silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // System introspection, subnet, root key & caller info (step 03a)

  // '()' -> '(0 : int)'
  mockIC.run_test("test_introspection", test_introspection, "4449444c0000",
                  "4449444c00017c00", silent_on_trap, my_principal);
  mockIC.run_test("test_introspection_query", test_introspection_query,
                  "4449444c0000", "4449444c00017c00", silent_on_trap,
                  my_principal);

  // root_key is refused in a query call, by IC_API & by the mock...
  mockIC.run_trap_test("native_root_key_in_query", native_root_key_in_query,
                       "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_trap_test("native_root_key_size_in_query",
                       native_root_key_size_in_query, "4449444c0000",
                       silent_on_trap, my_principal);
  // ...but permitted in a query executed as a replicated call
  mockIC.set_query_replicated(true);
  mockIC.run_test("native_root_key_in_replicated_query",
                  native_root_key_in_replicated_query, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.set_query_replicated(false);
  mockIC.run_trap_test("native_root_key_copy_out_of_range",
                       native_root_key_copy_out_of_range, "4449444c0000",
                       silent_on_trap, my_principal);

  // Refused in canister_start
  mockIC.run_trap_test("native_subnet_self_size_in_start",
                       native_subnet_self_size_in_start, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_canister_version_in_start",
                       native_canister_version_in_start, "4449444c0000",
                       silent_on_trap, my_principal);

  // Values from the mock state
  mockIC.set_subnet_node_count(34);
  mockIC.run_test("native_subnet_self", native_subnet_self, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.set_subnet_node_count(MOCKIC_SUBNET_NODE_COUNT);

  mockIC.set_canister_status(MOCKIC_CANISTER_STATUS_STOPPING);
  mockIC.set_canister_version(7);
  mockIC.run_test("native_canister_stopping", native_canister_stopping,
                  "4449444c0000", "", silent_on_trap, my_principal);
  mockIC.set_canister_status(MOCKIC_CANISTER_STATUS_RUNNING);
  mockIC.set_canister_version(MOCKIC_INITIAL_CANISTER_VERSION);

  mockIC.run_test("native_in_replicated_in_inspect",
                  native_in_replicated_in_inspect, "4449444c0000", "",
                  silent_on_trap, my_principal);
  mockIC.run_trap_test("native_performance_counter_bad_type",
                       native_performance_counter_bad_type, "4449444c0000",
                       silent_on_trap, my_principal);

  // Caller info of a canister-signature caller
  mockIC.set_caller_info(std::vector<uint8_t>{0xca, 0xfe},
                         CandidTypePrincipal(std::string(MOCKIC_CANISTER_SELF))
                             .get_v_bytes()
                             .vec_uint8_t());
  mockIC.run_test("native_caller_info", native_caller_info, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.clear_caller_info();
  mockIC.run_trap_test("native_caller_info_in_init", native_caller_info_in_init,
                       "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_trap_test("native_caller_info_signer_size_in_heartbeat",
                       native_caller_info_signer_size_in_heartbeat,
                       "4449444c0000", silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Stable memory size

  // '()' -> '(0 : nat64)': natively the file system is not in stable memory
  mockIC.run_test("test_stable_size", test_stable_size, "4449444c0000",
                  "4449444c0001780000000000000000", silent_on_trap,
                  my_principal);
  // '()' -> '(3 : nat64)'
  mockIC.set_stable_size(3);
  mockIC.run_test("test_stable_size (3 pages)", test_stable_size,
                  "4449444c0000", "4449444c0001780300000000000000",
                  silent_on_trap, my_principal);
  mockIC.set_stable_size(3);
  mockIC.run_test("native_stable_grow", native_stable_grow, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  // Above 4 GiB the 32-bit ic0_stable_size traps, as on the IC
  mockIC.set_stable_size(64 * 1024 + 1);
  mockIC.run_test("native_stable_size_above_4_gib",
                  native_stable_size_above_4_gib, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_trap_test("test_stable_size (above 4 GiB)", test_stable_size,
                       "4449444c0000", silent_on_trap, my_principal,
                       "ic0_stable_size: stable memory is larger than 4 GiB");
  mockIC.set_stable_size(0);

  // ------------------------------------------------------------------------
  // Environment variables (step 03b)

  mockIC.set_env_var("B_EMPTY", "");
  mockIC.set_env_var("A_NAME", "a value");
  mockIC.run_test("native_env_vars", native_env_vars, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_trap_test("native_env_var_name_size_out_of_range",
                       native_env_var_name_size_out_of_range, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.clear_env_vars();
  mockIC.run_trap_test("native_env_vars_in_start", native_env_vars_in_start,
                       "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_trap_test("native_env_var_count_in_start",
                       native_env_var_count_in_start, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_env_var_value_size_not_set",
                       native_env_var_value_size_not_set, "4449444c0000",
                       silent_on_trap, my_principal);
  mockIC.run_trap_test("native_env_var_name_not_utf8",
                       native_env_var_name_not_utf8, "4449444c0000",
                       silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Cycle costs (step 03c)

  // '()' -> '(0 : int)'
  mockIC.run_test("test_cost", test_cost, "4449444c0000", "4449444c00017c00",
                  silent_on_trap, my_principal);
  mockIC.run_test("native_cost_values", native_cost_values, "4449444c0000",
                  "4449444c0000", silent_on_trap, my_principal);
  mockIC.run_test("native_cost_in_start", native_cost_in_start, "4449444c0000",
                  "", silent_on_trap, my_principal);

  // ------------------------------------------------------------------------
  // Tests in Candid text, which didc encodes and decodes with the types of the
  // .did file. The path is relative to the canister folder, where
  // `icpp run-native` runs.
  const std::string did_path{"src/my_canister.did"};
  mockIC.run_test_text("roundtrip_text (Candid text)", roundtrip_text, did_path,
                       "roundtrip_text", "(\"Hello C++ Canister\")",
                       "(\"Hello C++ Canister\")", silent_on_trap,
                       my_principal);
  // The reply of a call as the argument of the next, in one string
  std::string chained{"(\"Hello C++ Canister\")"};
  mockIC.run_test_text("roundtrip_text (reply_out is arg_text)", roundtrip_text,
                       did_path, "roundtrip_text", chained, "Hello",
                       silent_on_trap, my_principal, &chained);
  mockIC.run_test_text("roundtrip_text (the reply as argument)", roundtrip_text,
                       did_path, "roundtrip_text", chained,
                       "(\"Hello C++ Canister\")", silent_on_trap,
                       my_principal);
  // Control for the must-fail test "roundtrip_no_arguments (no reply)"
  mockIC.run_test_text("roundtrip_no_arguments (appends and replies)",
                       native_appends_and_replies, did_path,
                       "roundtrip_no_arguments", "()", "()", silent_on_trap,
                       my_principal);
  // The same, for the hex tests "(hex, no reply)" and "(hex, rejected)"
  mockIC.run_test("roundtrip_no_arguments (hex, appends and replies)",
                  native_appends_and_replies, "4449444c0000", "4449444c0000",
                  silent_on_trap, my_principal);
  // An empty expected reply checks nothing in hex, also not that it was sent.
  // candid_out gets only a reply that was sent
  std::string hex_reply;
  mockIC.run_test("roundtrip_no_arguments (hex, reply in candid_out)",
                  native_appends_and_replies, "4449444c0000", "",
                  silent_on_trap, my_principal, &hex_reply);
  if (hex_reply != "4449444c0000") {
    std::cout << "ERROR: run_test gave the reply: " << hex_reply << "\n";
    return 1;
  }
  for (auto method : {native_appends_no_reply, native_rejects}) {
    hex_reply = "stale";
    mockIC.run_test("roundtrip_no_arguments (hex, no reply, not checked)",
                    method, "4449444c0000", "", silent_on_trap, my_principal,
                    &hex_reply);
    if (!hex_reply.empty()) {
      std::cout << "ERROR: run_test left candid_out at: " << hex_reply << "\n";
      return 1;
    }
  }
  // A part of the reply, with other white space than didc prints
  std::string reply;
  mockIC.run_test_text(
      "roundtrip_record (Candid text)", roundtrip_record, did_path,
      "roundtrip_record",
      "(record { name = \"C++ Developer\"; \"secret float64\" = 0.01; "
      "\"secret int\" = 11 })",
      "greeting =\n   \"Hello C++ Developer!\"", silent_on_trap, my_principal,
      &reply);
  if (reply.find("\"secret int\" = 11 : int") == std::string::npos) {
    std::cout << "ERROR: run_test_text gave the reply: " << reply << "\n";
    return 1;
  }
  mockIC.run_trap_test_text("trap_multiple_calls_from_wire (Candid text)",
                            trap_multiple_calls_from_wire, did_path,
                            "trap_multiple_calls_from_wire", "(true)",
                            silent_on_trap, my_principal,
                            "ic_api.from_wire() more than once");

  int result = mockIC.test_summary();

  // Tests that must fail, in a MockIC that does not exit on a failure. It is
  // the last one: it replaces the MockIC above
  MockIC failing(false);
  int failed = 0;
  failed += failing.run_test_text("roundtrip_text (another reply)",
                                  roundtrip_text, did_path, "roundtrip_text",
                                  "(\"Hello C++ Canister\")", "(\"Bye\")",
                                  silent_on_trap, my_principal);
  failed += failing.run_test_text("roundtrip_text (no such method)",
                                  roundtrip_text, did_path, "no_such_method",
                                  "(\"Hello C++ Canister\")", "",
                                  silent_on_trap, my_principal);
  failed += failing.run_test_text("roundtrip_text (not Candid text)",
                                  roundtrip_text, did_path, "roundtrip_text",
                                  "(Hello", "", silent_on_trap, my_principal);
  failed += failing.run_trap_test_text(
      "roundtrip_text (does not trap)", roundtrip_text, did_path,
      "roundtrip_text", "(\"Hello C++ Canister\")", silent_on_trap,
      my_principal);
  // didc not on the PATH
  const char *path = std::getenv("PATH");
  const std::string saved_path{path ? path : ""};
  setenv("PATH", "/nonexistent", 1);
  failed += failing.run_test_text(
      "roundtrip_text (no didc)", roundtrip_text, did_path, "roundtrip_text",
      "(\"Hello C++ Canister\")", "", silent_on_trap, my_principal);
  setenv("PATH", saved_path.c_str(), 1);
  // Another reply, with the expected reply as reply_out too
  std::string expected_and_out{"(\"Bye\")"};
  failed += failing.run_test_text(
      "roundtrip_text (expected reply as reply_out)", roundtrip_text, did_path,
      "roundtrip_text", "(\"Hello C++ Canister\")", expected_and_out,
      silent_on_trap, my_principal, &expected_and_out);
  if (expected_and_out != "(\"Hello C++ Canister\")") {
    std::cout << "ERROR: run_test_text gave the reply: " << expected_and_out
              << "\n";
    return 1;
  }
  // Appended a reply and did not send it. The same call that sends it passes,
  // above, so this one fails for the missing reply
  std::string no_reply{"(\"stale\")"};
  failed += failing.run_test_text("roundtrip_no_arguments (no reply)",
                                  native_appends_no_reply, did_path,
                                  "roundtrip_no_arguments", "()", "()",
                                  silent_on_trap, my_principal, &no_reply);
  if (!no_reply.empty()) {
    std::cout << "ERROR: run_test_text left reply_out at: " << no_reply << "\n";
    return 1;
  }
  // Rejected: no reply either
  failed += failing.run_test_text(
      "roundtrip_no_arguments (rejected)", native_rejects, did_path,
      "roundtrip_no_arguments", "()", "()", silent_on_trap, my_principal);
  // The same two in hex: the expected reply was appended, but never sent
  failed += failing.run_test("roundtrip_no_arguments (hex, no reply)",
                             native_appends_no_reply, "4449444c0000",
                             "4449444c0000", silent_on_trap, my_principal);
  failed += failing.run_test("roundtrip_no_arguments (hex, rejected)",
                             native_rejects, "4449444c0000", "4449444c0000",
                             silent_on_trap, my_principal);
  if (failed != 10 || failing.test_summary() != 1) {
    std::cout << "ERROR: " << 10 - failed
              << " of the 10 tests that must fail passed\n";
    return 1;
  }
  std::cout << "\nThe 10 tests that must fail failed.\n";

  // returns 1 if any tests failed
  return result;
}
