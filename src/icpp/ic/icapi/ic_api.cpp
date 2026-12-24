// API functions to be called by a C++ application to interact with ic0
// functions
//
// References:
//  -
//  https://smartcontracts.org/docs/interface-spec/index.html#system-api-imports
//  - https://github.com/dfinity/candid/blob/master/spec/Candid.md#binary-format

#include "ic_api.h"
#include "candid_deserialize.h"
#include "candid_serialize.h"
#include "candid_type.h"
#include "candid_type_all_includes.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <limits.h>
#include <string>
#include <utility>

#include "current_entry.h"
#include "entry_contexts.h"
#include "ic0.h"
#include "ic_timers.h"

// ----------------------------------------------------------

namespace {
// The ic0 "size/copy" idiom: allocate from the size call, fill with the copy
// call. Templated because the real ic0.h declares uint32_t pointers (wasm32)
// while the mock declares uintptr_t (64-bit native).
template <typename SizeFn, typename CopyFn>
std::vector<uint8_t> read_size_copy(SizeFn size_fn, CopyFn copy_fn) {
  std::vector<uint8_t> bytes(size_fn());
  copy_fn(reinterpret_cast<uintptr_t>(bytes.data()), 0, (uint32_t)bytes.size());
  return bytes;
}

// Entry-context guard: the replica only permits each system API in specific
// entry points and traps otherwise. Trapping here gives the same outcome
// with a clearer message, and makes native MockIC runs fail the same way
// the IC does.
void check_entry(CanisterBase entry, bool allowed, const char *method,
                 const char *allowed_desc) {
  if (!allowed) {
    IC_API::trap(std::string(method) + " is not available in a " +
                 entry.get_entry_type() +
                 " entry point. Allowed entry points: " + allowed_desc + ".");
  }
}

// Same guard for IC_API's static methods, which have no instance: they
// consult the process-global current entry. When no IC_API has been
// constructed yet, current_entry() is nullptr and the guard is skipped
// (permissive fallback - never stricter than before).
// The same guard for a static method permitted by an entry_contexts rule.
void check_current_entry(bool (*rule)(CanisterBase &), const char *method,
                         const char *allowed_desc) {
  CanisterBase *entry = current_entry();
  if (entry != nullptr) check_entry(*entry, rule(*entry), method, allowed_desc);
}

void check_timer_entry(const char *method) {
  CanisterBase *entry = current_entry();
  if (entry != nullptr && (entry->is_entry_Q() || entry->is_entry_F() ||
                           entry->is_entry_s() || entry->is_composite())) {
    IC_API::trap(std::string(method) + " is not available in a " +
                 entry->get_entry_type() +
                 " entry point - ic0.global_timer_set is refused there. "
                 "Allowed entry points: init, pre/post_upgrade, update, "
                 "reply & reject callbacks, cleanup, heartbeat & timer.");
  }
}
} // namespace

IC_API::IC_API() : IC_API(CanisterQuery("-unknown-"), false) {}
IC_API::IC_API(const bool &debug_print)
    : IC_API(CanisterQuery("-unknown-"), debug_print) {}

IC_API::IC_API(const CanisterBase &canister_entry, const bool &dbug)
    : m_canister_entry(canister_entry), m_debug_print(dbug) {
  // Record the entry point for IC_API's static methods (timers, time),
  // which have no instance and consult current_entry() for their guards.
  set_current_entry(m_canister_entry);

  // An upgrade while calls are in flight would run their callbacks against
  // the new code, with the heap of this version gone.
  if (m_canister_entry.is_entry_G()) icpp_check_no_calls_in_flight();

  // Read only what the replica provides in this entry point - calling a
  // size/copy pair in a refused context traps on the IC:
  // - msg_arg_data: only init/post_upgrade (I), update (U), query (Q),
  //   reply callback (Ry) and inspect_message (F) carry an argument payload.
  //   NOT pre_upgrade (G), reject callback (Rt), cleanup (C), timer/
  //   heartbeat (T) or start (s).
  // - msg_caller: everywhere except start - including T, where the IC
  //   reports the system/management caller.
  // - canister_self: everywhere except start.
  const bool has_arg_data =
      m_canister_entry.is_entry_I() || m_canister_entry.is_entry_U() ||
      m_canister_entry.is_entry_Q() || m_canister_entry.is_entry_Ry() ||
      m_canister_entry.is_entry_F() || m_canister_entry.is_entry_CQ() ||
      m_canister_entry.is_entry_CRy();
  const bool has_caller = !m_canister_entry.is_entry_s();

  if (has_arg_data) {
    // Fill 'm_B_in' with the bytes of msg_arg_data
    m_B_in.store(read_size_copy(ic0_msg_arg_data_size, ic0_msg_arg_data_copy));
  }

  if (has_caller) {
    // Get the principal of caller
    m_caller = CandidTypePrincipal(
        read_size_copy(ic0_msg_caller_size, ic0_msg_caller_copy));

    // Get  canister id
    m_canister_self = CandidTypePrincipal(
        read_size_copy(ic0_canister_self_size, ic0_canister_self_copy));
  }

  if (m_debug_print) {
    debug_print("\n--");
    if (has_caller) {
      debug_print("IC_API caller's principal       :" + m_caller.get_text());
      debug_print("IC_API canister_self's principal:" +
                  m_canister_self.get_text());
    }
    if (has_arg_data) {
      debug_print("IC_API received these bytes over the wire:");
      m_B_in.debug_print();
    }
  }

  // Registered last: a constructor that traps (in a native build, it throws)
  // never runs the destructor, so it must not leave a pointer behind.
  register_ic_api(this);
}

IC_API::~IC_API() {
  // The recorded entry must not outlive this instance: an invocation that
  // never constructs an IC_API would otherwise inherit a stale entry and
  // its guards could falsely trap correct code.
  clear_current_entry();
  unregister_ic_api(this);
}

void IC_API::async_attach(const CanisterBase &entry) {
  m_canister_entry = entry;
  set_current_entry(m_canister_entry);
  set_live_ic_api(this);
}

uint32_t IC_API::calls_in_flight() { return ::calls_in_flight(); }

uint64_t IC_API::get_msg_deadline() {
  check_entry(m_canister_entry, entry_contexts::msg_deadline(m_canister_entry),
              "IC_API::get_msg_deadline",
              "update, query, reply & reject callbacks");
  return ic0_msg_deadline();
}

void icpp_check_no_calls_in_flight() {
  uint32_t n = calls_in_flight() + IcTimers::instance().calls_open();
  // A stopped canister has no open call contexts: always allow it, so a
  // miscounted call can never block the upgrade for good. A stopping one
  // still has them, and their callbacks would get pointers into the old heap.
  if (n > 0 && ic0_canister_status() != 3) {
    IC_API::trap(
        "canister_pre_upgrade: " + std::to_string(n) +
        " inter-canister call(s) in flight. Their callbacks would run against "
        "the new code. Stop the canister (icp canister stop) or wait for the "
        "calls to finish, then upgrade.");
  }
}

// A canister refuses to upgrade while its calls are in flight, those of its
// timers included: their callbacks would run against the new code.
// Weak: a canister_pre_upgrade of the canister itself takes precedence, and
// its IC_API(CanisterPreUpgrade{...}) runs the same check.
// Defined here, because this file is linked into every canister: the timer
// dispatcher needs it.
__attribute__((weak)) void icpp_default_pre_upgrade()
    WASM_SYMBOL_EXPORTED("canister_pre_upgrade");
__attribute__((weak)) void icpp_default_pre_upgrade() {
  icpp_check_no_calls_in_flight();
}

void IC_API::debug_print(const char *message) {

  // https:
  // //wiki.sei.cmu.edu/confluence/display/c/INT36-C.+Converting+a+pointer+to+integer+or+integer+to+pointer
  //
  // Use `(uintptr_t)(void *)message` instead of `(uintptr_t)(void *)message`:
  // -> Either way works in IC canister, because target=wasm32 uses 32 bit
  // pointers.
  // -> The first approach is portable, and also works for:
  //     (-) native executable with 64 bit pointers
  //     (-) ports to wasm64 with 64 bit pointers

  ic0_debug_print((uintptr_t)(void *)message, (uint32_t)strlen(message));
}

bool IC_API::is_controller(const CandidTypePrincipal &principal) {
  const std::vector<uint8_t> &principal_bytes =
      principal.get_v_bytes().vec_uint8_t();
  uint32_t principal_size = static_cast<uint32_t>(principal_bytes.size());
  uint32_t result = ic0_is_controller(
      reinterpret_cast<uintptr_t>(principal_bytes.data()), principal_size);
  return result == 1;
}

CandidTypePrincipal IC_API::get_caller() { return m_caller; }

CandidTypePrincipal IC_API::get_canister_self() { return m_canister_self; }

__uint128_t IC_API::get_canister_self_cycle_balance() {
  check_entry(m_canister_entry, !m_canister_entry.is_entry_s(),
              "IC_API::get_canister_self_cycle_balance",
              "all except canister_start");
  __uint128_t cycles_balance;
  ic0_canister_cycle_balance128(reinterpret_cast<uintptr_t>(&cycles_balance));
  return cycles_balance;
}

__uint128_t IC_API::get_canister_liquid_cycle_balance() {
  __uint128_t liquid_balance;
  ic0_canister_liquid_cycle_balance128(
      reinterpret_cast<uintptr_t>(&liquid_balance));
  return liquid_balance;
}

__uint128_t IC_API::get_msg_cycles_available() {
  check_entry(m_canister_entry,
              m_canister_entry.is_entry_U() || m_canister_entry.is_entry_Q() ||
                  m_canister_entry.is_entry_Ry() ||
                  m_canister_entry.is_entry_Rt(),
              "IC_API::get_msg_cycles_available",
              "update, query, reply & reject callbacks");
  __uint128_t available;
  ic0_msg_cycles_available128(reinterpret_cast<uintptr_t>(&available));
  return available;
}

__uint128_t IC_API::get_msg_cycles_refunded() {
  check_entry(m_canister_entry,
              m_canister_entry.is_entry_Ry() || m_canister_entry.is_entry_Rt(),
              "IC_API::get_msg_cycles_refunded", "reply & reject callbacks");
  __uint128_t refunded;
  ic0_msg_cycles_refunded128(reinterpret_cast<uintptr_t>(&refunded));
  return refunded;
}

__uint128_t IC_API::accept_msg_cycles(__uint128_t max_amount) {
  check_entry(
      m_canister_entry,
      m_canister_entry.is_entry_U() || m_canister_entry.is_entry_Q() ||
          m_canister_entry.is_entry_Ry() || m_canister_entry.is_entry_Rt(),
      "IC_API::accept_msg_cycles", "update, query, reply & reject callbacks");
  __uint128_t accepted;
  ic0_msg_cycles_accept128((uint64_t)(max_amount >> 64), (uint64_t)max_amount,
                           reinterpret_cast<uintptr_t>(&accepted));
  return accepted;
}

__uint128_t IC_API::burn_cycles(__uint128_t amount) {
  check_entry(
      m_canister_entry,
      !m_canister_entry.is_entry_F() && !m_canister_entry.is_entry_s() &&
          !m_canister_entry.is_composite(),
      "IC_API::burn_cycles",
      "all except inspect_message, canister_start, composite queries and "
      "their callbacks");
  __uint128_t burned;
  ic0_cycles_burn128((uint64_t)(amount >> 64), (uint64_t)amount,
                     reinterpret_cast<uintptr_t>(&burned));
  return burned;
}

std::string IC_API::get_msg_method_name() {
  check_entry(m_canister_entry, m_canister_entry.is_entry_F(),
              "IC_API::get_msg_method_name", "inspect_message");
  std::vector<uint8_t> bytes =
      read_size_copy(ic0_msg_method_name_size, ic0_msg_method_name_copy);
  return std::string(bytes.begin(), bytes.end());
}

void IC_API::accept_message() {
  check_entry(m_canister_entry, m_canister_entry.is_entry_F(),
              "IC_API::accept_message", "inspect_message");
  ic0_accept_message();
}

void IC_API::set_certified_data(const std::vector<uint8_t> &data) {
  check_entry(
      m_canister_entry,
      m_canister_entry.is_entry_I() || m_canister_entry.is_entry_G() ||
          m_canister_entry.is_entry_U() || m_canister_entry.is_entry_Ry() ||
          m_canister_entry.is_entry_Rt() || m_canister_entry.is_entry_T(),
      "IC_API::set_certified_data",
      "init, pre/post_upgrade, update, reply & reject callbacks, "
      "heartbeat & timer");
  // Fail fast with a clear message; the IC enforces the same limit.
  if (data.size() > 32) {
    trap("IC_API::set_certified_data: at most 32 bytes can be certified. "
         "Certify a hash of your data instead.");
  }
  ic0_certified_data_set(reinterpret_cast<uintptr_t>(data.data()),
                         (uint32_t)data.size());
}

bool IC_API::data_certificate_present() {
  return ic0_data_certificate_present() == 1;
}

std::vector<uint8_t> IC_API::get_data_certificate() {
  check_entry(m_canister_entry,
              m_canister_entry.is_entry_Q() || m_canister_entry.is_entry_CQ(),
              "IC_API::get_data_certificate", "query or composite query");
  if (!data_certificate_present()) {
    trap("IC_API::get_data_certificate: no data certificate present. It is "
         "only available in non-replicated query calls.");
  }
  return read_size_copy(ic0_data_certificate_size, ic0_data_certificate_copy);
}

uint64_t IC_API::get_canister_version() {
  check_entry(m_canister_entry,
              entry_contexts::all_except_start(m_canister_entry),
              "IC_API::get_canister_version", "all except canister_start");
  return ic0_canister_version();
}

IC_API::CanisterStatus IC_API::get_canister_status() {
  check_entry(m_canister_entry,
              entry_contexts::all_except_start(m_canister_entry),
              "IC_API::get_canister_status", "all except canister_start");
  return static_cast<CanisterStatus>(ic0_canister_status());
}

bool IC_API::in_replicated_execution() {
  return ic0_in_replicated_execution() == 1;
}

uint64_t IC_API::performance_counter(PerformanceCounterType type) {
  return ic0_performance_counter(static_cast<uint32_t>(type));
}

uint64_t IC_API::get_stable_size() { return ic0_stable64_size(); }

CandidTypePrincipal IC_API::get_subnet_self() {
  check_entry(m_canister_entry,
              entry_contexts::all_except_start(m_canister_entry),
              "IC_API::get_subnet_self", "all except canister_start");
  return CandidTypePrincipal(
      read_size_copy(ic0_subnet_self_size, ic0_subnet_self_copy));
}

uint32_t IC_API::get_subnet_node_count() {
  check_entry(m_canister_entry,
              entry_contexts::all_except_start(m_canister_entry),
              "IC_API::get_subnet_node_count", "all except canister_start");
  return ic0_subnet_self_node_count();
}

std::vector<uint8_t> IC_API::get_root_key() {
  check_entry(m_canister_entry, entry_contexts::root_key(m_canister_entry),
              "IC_API::get_root_key",
              "init, pre/post_upgrade, update, a replicated query, reply & "
              "reject callbacks, cleanup, heartbeat & timer");
  return read_size_copy(ic0_root_key_size, ic0_root_key_copy);
}

std::vector<uint8_t> IC_API::get_caller_info_data() {
  check_entry(m_canister_entry, entry_contexts::caller_info(m_canister_entry),
              "IC_API::get_caller_info_data",
              "update, query, reply & reject callbacks, cleanup & "
              "inspect_message");
  return read_size_copy(ic0_msg_caller_info_data_size,
                        ic0_msg_caller_info_data_copy);
}

std::optional<CandidTypePrincipal> IC_API::get_caller_info_signer() {
  check_entry(m_canister_entry, entry_contexts::caller_info(m_canister_entry),
              "IC_API::get_caller_info_signer",
              "update, query, reply & reject callbacks, cleanup & "
              "inspect_message");
  std::vector<uint8_t> signer = read_size_copy(ic0_msg_caller_info_signer_size,
                                               ic0_msg_caller_info_signer_copy);
  if (signer.empty()) return std::nullopt;
  return CandidTypePrincipal(signer);
}

std::map<std::string, std::string> IC_API::get_env_vars() {
  check_current_entry(entry_contexts::all_except_start, "IC_API::get_env_vars",
                      "all except canister_start");
  std::map<std::string, std::string> env_vars;
  for (uint32_t i = 0; i < ic0_env_var_count(); ++i) {
    std::vector<uint8_t> name =
        read_size_copy([i]() { return ic0_env_var_name_size(i); },
                       [i](uintptr_t dst, uint32_t off, uint32_t size) {
                         ic0_env_var_name_copy(i, dst, off, size);
                       });
    std::string name_str(name.begin(), name.end());
    env_vars[name_str] = *get_env_var(name_str);
  }
  return env_vars;
}

std::optional<std::string> IC_API::get_env_var(const std::string &name) {
  check_current_entry(entry_contexts::all_except_start, "IC_API::get_env_var",
                      "all except canister_start");
  uintptr_t src = reinterpret_cast<uintptr_t>(name.data());
  uint32_t size = (uint32_t)name.size();
  // The value calls trap on a name that is not set, so check first.
  if (ic0_env_var_name_exists(src, size) == 0) return std::nullopt;
  std::vector<uint8_t> value = read_size_copy(
      [src, size]() { return ic0_env_var_value_size(src, size); },
      [src, size](uintptr_t dst, uint32_t off, uint32_t len) {
        ic0_env_var_value_copy(src, size, dst, off, len);
      });
  return std::string(value.begin(), value.end());
}

__uint128_t IC_API::cost_call(uint64_t method_name_size,
                              uint64_t payload_size) {
  __uint128_t cycles;
  ic0_cost_call(method_name_size, payload_size,
                reinterpret_cast<uintptr_t>(&cycles));
  return cycles;
}

__uint128_t IC_API::cost_create_canister() {
  __uint128_t cycles;
  ic0_cost_create_canister(reinterpret_cast<uintptr_t>(&cycles));
  return cycles;
}

__uint128_t IC_API::cost_http_request(uint64_t request_size,
                                      uint64_t max_response_bytes) {
  __uint128_t cycles;
  ic0_cost_http_request(request_size, max_response_bytes,
                        reinterpret_cast<uintptr_t>(&cycles));
  return cycles;
}

// The parameters are the Candid record the replica decodes:
// record { request_bytes : nat64; http_roundtrip_time_ms : nat64;
//   raw_response_bytes : nat64; transformed_response_bytes : nat64;
//   transform_instructions : nat64; outcall_type : opt variant {
//     fully_replicated : reserved; non_replicated : reserved;
//     flexible : opt record { total_requests : nat32; min_responses : nat32;
//                             max_responses : nat32 } } }
// A reserved payload is sent as null, the way the replica expects it.
__uint128_t IC_API::cost_http_request_v2(const HttpOutcallCostParams &params) {
  CandidTypeVariant outcall_type;
  switch (params.outcall_type) {
  case HttpOutcallType::FullyReplicated:
    outcall_type = CandidTypeVariant{"fully_replicated", CandidTypeNull{}};
    break;
  case HttpOutcallType::NonReplicated:
    outcall_type = CandidTypeVariant{"non_replicated", CandidTypeNull{}};
    break;
  case HttpOutcallType::Flexible:
    if (params.flexible_counts.has_value()) {
      CandidTypeRecord counts;
      counts.append("total_requests",
                    CandidTypeNat32{params.flexible_counts->total_requests});
      counts.append("min_responses",
                    CandidTypeNat32{params.flexible_counts->min_responses});
      counts.append("max_responses",
                    CandidTypeNat32{params.flexible_counts->max_responses});
      outcall_type = CandidTypeVariant{"flexible", CandidTypeOptRecord{counts}};
    } else {
      // opt record { ... } without a value (null): the IC's default counts.
      // CandidTypeOptRecord always encodes a value, so CandidTypeOptOf.
      CandidTypeRecord counts;
      counts.append("total_requests", CandidTypeNat32{});
      counts.append("min_responses", CandidTypeNat32{});
      counts.append("max_responses", CandidTypeNat32{});
      outcall_type = CandidTypeVariant{"flexible", CandidTypeOptOf{counts}};
    }
    break;
  }
  CandidTypeRecord record;
  record.append("request_bytes", CandidTypeNat64{params.request_bytes});
  record.append("http_roundtrip_time_ms",
                CandidTypeNat64{params.http_roundtrip_time_ms});
  record.append("raw_response_bytes",
                CandidTypeNat64{params.raw_response_bytes});
  record.append("transformed_response_bytes",
                CandidTypeNat64{params.transformed_response_bytes});
  record.append("transform_instructions",
                CandidTypeNat64{params.transform_instructions});
  record.append("outcall_type", CandidTypeOptVariant{outcall_type});
  CandidArgs args;
  args.append(std::move(record));
  std::vector<uint8_t> bytes =
      CandidSerialize(std::move(args)).get_B().vec_uint8_t();

  __uint128_t cycles;
  ic0_cost_http_request_v2(reinterpret_cast<uintptr_t>(bytes.data()),
                           (uint32_t)bytes.size(),
                           reinterpret_cast<uintptr_t>(&cycles));
  return cycles;
}

namespace {
// The three sign & derive cost calls share their shape: key name, a curve or
// algorithm, the cycles at dst on success.
template <typename CostFn>
IC_API::SignCost sign_cost(CostFn cost_fn, const std::string &key_name,
                           uint32_t curve) {
  __uint128_t cycles{0};
  uint32_t error = cost_fn(reinterpret_cast<uintptr_t>(key_name.data()),
                           (uint32_t)key_name.size(), curve,
                           reinterpret_cast<uintptr_t>(&cycles));
  return IC_API::SignCost{static_cast<IC_API::SignCostError>(error), cycles};
}
} // namespace

IC_API::SignCost IC_API::cost_sign_with_ecdsa(const std::string &key_name,
                                              EcdsaCurve curve) {
  return sign_cost(ic0_cost_sign_with_ecdsa, key_name,
                   static_cast<uint32_t>(curve));
}

IC_API::SignCost IC_API::cost_sign_with_schnorr(const std::string &key_name,
                                                SchnorrAlgorithm algorithm) {
  return sign_cost(ic0_cost_sign_with_schnorr, key_name,
                   static_cast<uint32_t>(algorithm));
}

IC_API::SignCost IC_API::cost_vetkd_derive_key(const std::string &key_name,
                                               VetKdCurve curve) {
  return sign_cost(ic0_cost_vetkd_derive_key, key_name,
                   static_cast<uint32_t>(curve));
}

void IC_API::debug_print(const std::string &s) {
  IC_API::debug_print(s.c_str());
}

void IC_API::trap(const char *message) {
  ic0_trap((uintptr_t)(void *)message, (uint32_t)strlen(message));
}

void IC_API::trap(const std::string &s) { IC_API::trap(s.c_str()); }

uint64_t IC_API::time() {
  CanisterBase *entry = current_entry();
  if (entry != nullptr && entry->is_entry_s()) {
    trap("IC_API::time is not available in a CanisterStart entry point.");
  }
  return ic0_time();
}

uint64_t IC_API::set_timer(uint64_t delay_ns, std::function<void()> cb) {
  return set_timer(delay_ns, std::move(cb), TimerCallback::SelfCall);
}

uint64_t IC_API::set_timer(uint64_t delay_ns, std::function<void()> cb,
                           TimerCallback how) {
  check_timer_entry("IC_API::set_timer");
  return IcTimers::instance().add_one_shot(delay_ns, std::move(cb),
                                           how == TimerCallback::Inline);
}

uint64_t IC_API::set_timer_recurring(uint64_t period_ns,
                                     std::function<void()> cb) {
  return set_timer_recurring(period_ns, std::move(cb), TimerCallback::SelfCall);
}

uint64_t IC_API::set_timer_recurring(uint64_t period_ns,
                                     std::function<void()> cb,
                                     TimerCallback how) {
  check_timer_entry("IC_API::set_timer_recurring");
  return IcTimers::instance().add_recurring(period_ns, std::move(cb),
                                            how == TimerCallback::Inline);
}

bool IC_API::cancel_timer(uint64_t id) {
  check_timer_entry("IC_API::cancel_timer");
  return IcTimers::instance().cancel(id);
}

void IC_API::cancel_all_timers() {
  check_timer_entry("IC_API::cancel_all_timers");
  IcTimers::instance().clear();
}

// DeSerialize the byte stream received over the wire
void IC_API::from_wire(CandidArgs A) {
  if (m_called_from_wire) {
    trap("ERROR: The canister is calling ic_api.from_wire() more than once.");
  }
  m_called_from_wire = true;

  CandidDeserialize::decode(m_B_in, A);
}
// DeSerialize the byte stream received over the wire
void IC_API::from_wire(CandidType c) {
  CandidArgs A;
  A.append(std::move(c));
  from_wire(std::move(A));
}
// DeSerialize the byte stream received over the wire, when no arguments are expected
void IC_API::from_wire() {
  CandidArgs A;
  from_wire(A);
}
// DeSerialize an HttpRequest byte stream received over the wire
void IC_API::from_wire(IC_HttpRequest &request) {
  // Define vectors to store the data for the headers (a vec-of-records)
  std::vector<std::string> names;
  std::vector<std::string> values;

  // Pass in a record-of-vecs using the correct keys, and icpp will know what to do ;-)
  // The record is not using a label, so we can use the shortened syntax
  // record { text; text; }
  // which internally results in
  // record { 0: text; 1: text; }
  CandidTypeRecord header_fields_in;
  header_fields_in.append(CandidTypeVecText{&names});
  header_fields_in.append(CandidTypeVecText{&values});
  CandidTypeVecRecord headers_in{&header_fields_in};

  // The HttpRequest
  CandidTypeRecord http_in;
  http_in.append("url", CandidTypeText{&request.url});
  http_in.append("method", CandidTypeText{&request.method});
  http_in.append("body", CandidTypeVecNat8{&request.body});
  http_in.append("headers", std::move(headers_in));
  http_in.append("certificate_version",
                 CandidTypeOptNat16{&request.certificate_version});

  from_wire(std::move(http_in));

  // Map the header vectors `names` and `values` onto `request.headers`
  if (names.size() != values.size()) {
    ICPP_HOOKS::trap(
        "ERROR: names and values vectors must be of the same size." +
        std::string(__func__));
  }

  for (size_t i = 0; i < names.size(); ++i) {
    IC_HeaderField headerField;
    headerField.name = names[i];
    headerField.value = values[i];
    request.headers.push_back(headerField);
  }
}
void IC_API::from_wire(IC_HttpUpdateRequest &request) {
  // The only difference between HttpRequest & HttpUpdateRequest
  // is the optional certificate_version
  IC_HttpRequest temp_request;

  from_wire(temp_request);

  request.body = temp_request.body;
  request.headers = temp_request.headers;
  request.method = temp_request.method;
  request.url = temp_request.url;
}

// The argument of a transform query:
// record { response : record { status : nat; headers : vec record {
//   name : text; value : text }; body : blob }; context : blob }
void IC_API::from_wire(IC_HttpTransformArgs &args) {
  std::vector<std::string> names, values;
  CandidTypeRecord header;
  header.append("name", CandidTypeVecText{&names});
  header.append("value", CandidTypeVecText{&values});
  CandidTypeRecord response;
  response.append("status", CandidTypeNat{&args.response.status});
  response.append("headers", CandidTypeVecRecord{&header});
  response.append("body", CandidTypeVecNat8{&args.response.body});
  CandidTypeRecord record;
  record.append("response", std::move(response));
  record.append("context", CandidTypeVecNat8{&args.context});
  from_wire(std::move(record));

  args.response.headers.clear();
  for (size_t i = 0; i < names.size() && i < values.size(); ++i) {
    args.response.headers.push_back(IC_HeaderField{names[i], values[i]});
  }
}

// The result of a transform query: an http_request_result
void IC_API::to_wire(const IC_HttpOutcallResponse &response) {
  std::vector<std::string> names, values;
  for (const IC_HeaderField &h : response.headers) {
    names.push_back(h.name);
    values.push_back(h.value);
  }
  CandidTypeRecord header;
  header.append("name", CandidTypeVecText{std::move(names)});
  header.append("value", CandidTypeVecText{std::move(values)});
  CandidTypeRecord result;
  result.append("status", CandidTypeNat{response.status});
  result.append("headers", CandidTypeVecRecord{header});
  result.append("body", CandidTypeVecNat8{response.body});
  to_wire(std::move(result));
}

std::optional<__uint128_t> IC_API::string_to_uint128_t(const std::string &str) {
  __uint128_t result = 0;
  for (char c : str) {
    if (c < '0' || c > '9')
      return std::
          nullopt; // return an empty optional if the string contains a non-digit character

    __uint128_t prev_result = result;
    result = result * 10 + (c - '0');

    // If the new result is smaller than the previous result, that means an overflow occurred,
    // so return an empty optional
    if (result < prev_result) return std::nullopt;
  }

  return result;
}

std::optional<__int128_t> IC_API::string_to_int128_t(const std::string &str) {
  bool isNegative = false;
  std::string str_copy = str;

  if (str_copy[0] == '-') {
    isNegative = true;
    str_copy.erase(0, 1); // remove the '-' sign
  }

  // Call the string_to_128 function for __uint128_t
  std::optional<__uint128_t> res = string_to_uint128_t(str_copy);

  // If conversion was unsuccessful, return an empty optional
  if (!res) return std::nullopt;

  if (isNegative) {
    return -static_cast<__int128_t>(
        *res); // convert the result to negative if the original string started with '-'
  } else {
    return static_cast<__int128_t>(*res);
  }
}

// to_string for __uint128_t, which is not provided by std::to_string
std::string IC_API::to_string_128(__uint128_t v) {
  // https://stackoverflow.com/a/55970931/5480536
  std::string str;
  do {
    int digit = v % 10;
    str = std::to_string(digit) + str;
    v = (v - digit) / 10;
  } while (v != 0);
  return str;
}

// to_string for __int128_t, which is not provided by std::to_string
std::string IC_API::to_string_128(__int128_t v) {
  std::string str;
  bool isNegative = false;
  if (v < 0) {
    isNegative = true;
    str = to_string_128(__uint128_t(-v));
  } else {
    str = to_string_128(__uint128_t(v));
  }
  if (isNegative) {
    str = "-" + str;
  }
  return str;
}

// Serialize to byte stream & send out over the wire, when no arguments are sent
void IC_API::to_wire() {
  CandidArgs args_out;
  to_wire(args_out);
}

// Serialize to byte stream & send out over the wire
void IC_API::to_wire(CandidType arg_out) {
  CandidArgs args_out;
  args_out.append(std::move(arg_out));
  to_wire(std::move(args_out));
}

void IC_API::to_wire(CandidArgs args_out) {
  if (m_called_to_wire) {
    trap("ERROR: The canister is calling ic_api.to_wire() more than once.");
  }
  if (!entry_contexts::reply(m_canister_entry)) {
    trap(
        "ERROR: The canister function '" +
        m_canister_entry.get_calling_function() +
        "' is calling ic_api.to_wire(), but it is of type '" +
        m_canister_entry.get_entry_type() +
        "'.\nYou can only call ic_api.to_wire() for CanisterQuery, CanisterUpdate, CanisterCompositeQuery and the reply & reject callbacks.\nPlease update the IC_API instantiation.");
  }
  m_called_to_wire = true;

  m_B_out = CandidSerialize(std::move(args_out)).get_B();

  // Optionally, debug print the final result
  if (m_debug_print) {
    debug_print("\n--");
    debug_print("IC_API 'to_wire' is sending these bytes back:");
    m_B_out.debug_print();
  }

  // https://internetcomputer.org/docs/current/references/ic-interface-spec#system-api-imports
  // Only can call msg_reply if entry is `U Q CQ Ry Rt CRy CRt`
  if (entry_contexts::reply(m_canister_entry)) {
    // Send it out over the wire
    msg_reply();
  }
}

// Serialize to byte stream & send out over the wire, when a HttpResponse is sent
void IC_API::to_wire(IC_HttpResponse response) {
  // Define vectors to store the data for the headers (a vec-of-records)
  std::vector<std::string> names;
  std::vector<std::string> values;

  // Map the `response.headers` onto the header vectors `names` and `values`
  for (const IC_HeaderField &headerField : response.headers) {
    names.push_back(headerField.name);
    values.push_back(headerField.value);
  }

  // Pass in a record-of-vecs using the correct keys, and icpp will know what to do ;-)
  // The record is not using a label, so we can use the shortened syntax
  // record { text; text; }
  // which internally results in
  // record { 0: text; 1: text; }
  CandidTypeRecord header_fields_out;
  header_fields_out.append(CandidTypeVecText{std::move(names)});
  header_fields_out.append(CandidTypeVecText{std::move(values)});
  CandidTypeVecRecord headers_out{header_fields_out};

  // The HttpRequest
  CandidTypeRecord http_out;
  http_out.append("status_code", CandidTypeNat16{response.status_code});
  http_out.append("headers", std::move(headers_out));
  http_out.append("body", CandidTypeVecNat8(std::move(response.body)));
  if (response.upgrade.has_value())
    http_out.append("upgrade", CandidTypeOptBool{response.upgrade});

  to_wire(std::move(http_out));
}

// Appends the content of m_B_out, replies over the wire, re-sets the didl vectors
void IC_API::msg_reply() {

  m_B_out.trap_if_vec_does_not_start_with_DIDL();

  ic0_msg_reply_data_append((uintptr_t)(void *)m_B_out.vec_uint8_t().data(),
                            (uint32_t)m_B_out.size());
  // clear the didl vectors
  m_B_in.clear();
  m_B_out.clear();

  // send it
  ic0_msg_reply();
}