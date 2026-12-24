// API functions to be called by a C++ application to interact with ic0
// functions
//
// References:
//  -
//  https://smartcontracts.org/docs/interface-spec/index.html#system-api-imports
//  - https://github.com/dfinity/candid/blob/master/spec/Candid.md#binary-format

#pragma once

#include <array>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ic_http.h"
#include "candid_type.h"
#include "candid_type_all_includes.h"
#include "canister.h"
#include "vec_bytes.h"

class IC_API {
public:
  IC_API();

  [[deprecated("Replace with: IC_API ic_api(CanisterQuery{std::string(__func__)}, false)")]] IC_API(
      const bool &debug_print);

  // docs start: ic_api
  IC_API(const CanisterBase &canister_entry,
         const bool &debug_print); // docs end: ic_api

  ~IC_API();

  // docs start: demo_debug_print
  static void debug_print(const char *msg);
  static void debug_print(const std::string &msg); // docs end: demo_debug_print

  // docs start: demo_trap
  [[noreturn]] static void trap(const char *msg);
  [[noreturn]] static void trap(const std::string &msg); // docs end: demo_trap

  // docs start: demo_time
  static uint64_t time(); // docs end: demo_time

  // Multi-timer scheduler layered on ic0.global_timer_set. Returns a
  // non-zero id usable with cancel_timer.
  // docs start: set_timer
  // The timer methods trap in query, inspect_message & canister_start
  // entry points - ic0.global_timer_set is refused there by the IC. The
  // guard uses the entry recorded by the live IC_API instance (cleared
  // when it destructs); while no IC_API is alive the guard is skipped.
  //
  // Each callback runs in its own message, a call of the canister to itself,
  // with its own instruction limit. When a callback traps, only its message
  // is rolled back: a recurring timer fires again at its next period, a
  // one-shot is dropped, and all other timers go on. A recurring timer skips
  // a period while its previous call is still open. When the canister can't
  // make the call (too few cycles, a full queue), the timer is tried again
  // later; when the canister is stopping, a one-shot fires after a restart.
  // An upgrade is refused while such a call is open: stop the canister first.
  static uint64_t set_timer(uint64_t delay_ns, std::function<void()> cb);
  static uint64_t set_timer_recurring(uint64_t period_ns,
                                      std::function<void()> cb);

  // How a timer runs its callback. Inline is the opt-out for a timer that
  // fires often: it runs in the canister_global_timer message, without the
  // cycles of a call. Use it only for a callback that can't trap: a trap
  // rolls back the whole message, after which NO timer of the canister fires,
  // until that timer is cancelled, or the canister upgraded and its timers
  // set again. Inline callbacks that are due together share one instruction
  // limit.
  enum class TimerCallback { SelfCall, Inline };
  static uint64_t set_timer(uint64_t delay_ns, std::function<void()> cb,
                            TimerCallback how);
  static uint64_t set_timer_recurring(uint64_t period_ns,
                                      std::function<void()> cb,
                                      TimerCallback how);
  static bool cancel_timer(uint64_t id); // docs end: set_timer

  // docs start: cancel_all_timers
  // Cancels every currently registered timer (one-shot and recurring) and
  // disarms the IC's global timer.
  //
  // Valid entry points: canister_init, canister_post_upgrade,
  // canister_pre_upgrade, canister_update, canister_heartbeat,
  // canister_global_timer, and reply / reject / cleanup callbacks. Not
  // valid from canister_query, canister_inspect_message or canister_start
  // — ic0.global_timer_set is refused in those contexts per the IC
  // interface spec (and query mutations would be discarded anyway); the
  // timer methods enforce this with a clear trap. Caveat: a reply/reject
  // callback executing within a composite query is also refused by the IC,
  // which the entry model cannot detect - that case traps on the replica.
  //
  // Current-dispatch semantics: if called from inside a timer callback,
  // any due timer in the same dispatch batch that has NOT yet executed
  // is also cancelled — dispatch_due() looks each id up in the registry
  // at execute time and skips entries that have been removed. (Recurring
  // timers had their next deadline rescheduled during the batch's gather
  // phase; cancel_all_timers() removes them too, so they don't fire then
  // or later.) The currently-executing callback is not interrupted and
  // any callbacks that have already returned in this batch keep their
  // observable effects. The IC's global timer is disarmed and stays
  // disarmed until something else calls a set_timer* API.
  //
  // Raw-call interaction: users can still call ic0_global_timer_set
  // directly via #include "ic0.h". cancel_all_timers() only clears the
  // IcTimers registry and disarms the IC at the moment it runs — a
  // subsequent direct ic0_global_timer_set(t) call from user code can
  // re-arm the IC outside the registry's knowledge. Mixing the two is
  // the user's responsibility; the registry's correctness boundary does
  // not extend across that fence.
  static void cancel_all_timers(); // docs end: cancel_all_timers

  // Note: rev0 also exposed `IC_API::global_timer_set_raw(timestamp_ns)`
  // as a thin pass-through to ic0.global_timer_set. It was removed in
  // rev1 because mixing it with the IcTimers registry desynchronized the
  // armed-deadline cache (the wrapper bypassed IcTimers but was named as
  // if it composed with it). Callers that genuinely want raw access can
  // `#include "ic0.h"` and call `ic0_global_timer_set` directly — the
  // conflict with IcTimers is then explicit at the call site.

  // docs start: get_caller
  CandidTypePrincipal get_caller(); // docs end: get_caller

  CandidTypePrincipal get_canister_self();
  __uint128_t get_canister_self_cycle_balance();
  bool is_controller(const CandidTypePrincipal &principal);

  // 128-bit cycles attached to the current message.
  // docs start: msg_cycles
  // Available in update, query, reply- & reject-callback entry points;
  // get_msg_cycles_refunded only in reply- & reject-callbacks.
  // Query nuance: the IC provides these only in REPLICATED query execution.
  // CanisterQuery cannot see the execution mode, so the guard admits it and
  // a non-replicated query call traps on the IC itself - excluding query
  // here would wrongly block the legitimate replicated case.
  __uint128_t get_msg_cycles_available();
  __uint128_t get_msg_cycles_refunded();
  // Accepts min(max_amount, available); returns the amount accepted.
  __uint128_t accept_msg_cycles(__uint128_t max_amount); // docs end: msg_cycles

  // docs start: burn_cycles
  // Burns up to `amount` cycles from the canister's own balance; returns the
  // amount actually burned. Not available in inspect_message.
  __uint128_t burn_cycles(__uint128_t amount); // docs end: burn_cycles

  // docs start: liquid_cycle_balance
  // The cycles spendable without the canister dropping below its freezing
  // threshold (<= get_canister_self_cycle_balance()).
  __uint128_t
  get_canister_liquid_cycle_balance(); // docs end: liquid_cycle_balance

  // Ingress message inspection. Only available in a canister_inspect_message
  // entry point (IC_API constructed with CanisterInspectMessage). The
  // message is rejected unless accept_message() is called exactly once.
  // docs start: inspect_message
  std::string get_msg_method_name();
  void accept_message(); // docs end: inspect_message

  // Certified data: at most 32 bytes, set in update-like entry points; the
  // certificate is only present in a (non-replicated) query call.
  // docs start: certified_data
  void set_certified_data(const std::vector<uint8_t> &data);
  bool data_certificate_present();
  std::vector<uint8_t> get_data_certificate(); // docs end: certified_data

  // docs start: canister_version
  // Incremented on every code install, upgrade & settings change. Not
  // available in canister_start.
  uint64_t get_canister_version(); // docs end: canister_version

  // docs start: canister_status
  // Not available in canister_start. In canister_post_upgrade, Stopped tells
  // that the canister was fully stopped before the upgrade.
  enum class CanisterStatus : uint32_t {
    Running = 1,
    Stopping = 2,
    Stopped = 3
  };
  CanisterStatus get_canister_status(); // docs end: canister_status

  // docs start: in_replicated_execution
  // False in a query call & in inspect_message, which run on a single node.
  // Available in every entry point.
  static bool in_replicated_execution(); // docs end: in_replicated_execution

  // docs start: performance_counter
  // Instructions executed so far in the current message (Instructions), or
  // in the whole call context (CallContextInstructions). Available in every
  // entry point. The limit of one message is 40B instructions for the first
  // message of an update, and 38B in a reply or reject callback - e.g. after
  // co_await ic_api.yield_fresh_budget(): an instruction guard in a yield
  // loop needs a lower ceiling after a yield. The Mock IC cannot count wasm
  // instructions; it returns an increasing nanosecond count, so the
  // difference of two readings still profiles the code in between. A native
  // test can feed its own counter with mockIC.set_performance_counter.
  enum class PerformanceCounterType : uint32_t {
    Instructions = 0,
    CallContextInstructions = 1
  };
  static uint64_t performance_counter(
      PerformanceCounterType type = PerformanceCounterType::Instructions);
  // docs end: performance_counter

  // docs start: stable_size
  // The size of all of stable memory in 64 KiB pages, at any size (the
  // 32-bit ic0_stable_size traps above 4 GiB). Most of it is usually the
  // space the file system reserved for its files: its memory manager reserves
  // room in large steps, starting at about 64 MiB, and never gives it back
  // when files are deleted. Pages grown directly with ic0_stable_grow count
  // too. Available in every entry point. Natively it is 0, unless a test sets
  // it with mockIC.set_stable_size.
  static uint64_t get_stable_size(); // docs end: stable_size

  // docs start: subnet
  // The subnet this canister runs on, and its number of nodes. Not available
  // in canister_start.
  CandidTypePrincipal get_subnet_self();
  uint32_t get_subnet_node_count(); // docs end: subnet

  // docs start: root_key
  // The IC root public key (DER-encoded BLS12-381, 133 bytes on mainnet), to
  // verify certificates. Not available in a query call (non-replicated),
  // inspect_message or canister_start.
  std::vector<uint8_t> get_root_key(); // docs end: root_key

  // docs start: caller_info
  // Extra information about a caller authenticated by a canister signature,
  // and the canister that signed it. Empty data & no signer for every other
  // caller. Available in update, query, reply & reject callbacks, cleanup &
  // inspect_message.
  std::vector<uint8_t> get_caller_info_data();
  std::optional<CandidTypePrincipal>
  get_caller_info_signer(); // docs end: caller_info

  // docs start: env_var
  // The canister's environment variables, set with the canister settings
  // (icp.yaml: settings.environment_variables). get_env_var returns no value
  // when the name is not set. Not available in canister_start. In a wasm
  // build, getenv() sees them too.
  static std::map<std::string, std::string> get_env_vars();
  static std::optional<std::string>
  get_env_var(const std::string &name); // docs end: env_var

  // docs start: cost
  // The cycles an operation costs right now, so a canister can attach or
  // reserve enough. cost_call is what a canister needs above its freezing
  // threshold to make the call, including reservations for the largest
  // response; the actual call can cost less, never more. cost_http_request
  // takes the summed byte length of url, headers, body & transform, and the
  // max_response_bytes of the request (2,000,000 when not set). Available in
  // every entry point.
  static __uint128_t cost_call(uint64_t method_name_size,
                               uint64_t payload_size);
  static __uint128_t cost_create_canister();
  static __uint128_t cost_http_request(uint64_t request_size,
                                       uint64_t max_response_bytes);

  // The cost of an HTTPS outcall under pay-as-you-go pricing (the request's
  // pricing_version 2), from the resources it uses. outcall_type is how it is
  // replicated: on all nodes of the subnet, on one node (is_replicated =
  // false), or on a chosen number of nodes (flexible, with the IC's default
  // counts when none are given).
  enum class HttpOutcallType : uint32_t {
    FullyReplicated = 0,
    NonReplicated = 1,
    Flexible = 2
  };
  struct HttpOutcallReplicationCounts {
    uint32_t total_requests;
    uint32_t min_responses;
    uint32_t max_responses;
  };
  struct HttpOutcallCostParams {
    uint64_t request_bytes{0};
    uint64_t http_roundtrip_time_ms{0};
    uint64_t raw_response_bytes{0};
    uint64_t transformed_response_bytes{0};
    uint64_t transform_instructions{0};
    HttpOutcallType outcall_type{HttpOutcallType::FullyReplicated};
    std::optional<HttpOutcallReplicationCounts> flexible_counts; // Flexible
  };
  static __uint128_t cost_http_request_v2(const HttpOutcallCostParams &params);

  // The cost of a threshold signature or vetKD key derivation, for a key
  // name (e.g. "key_1", "test_key_1") and a curve or algorithm. error tells
  // when the curve/algorithm or the key name is not known; cycles is then 0.
  enum class EcdsaCurve : uint32_t { Secp256k1 = 0, Secp256r1 = 1 };
  enum class SchnorrAlgorithm : uint32_t { Bip340Secp256k1 = 0, Ed25519 = 1 };
  enum class VetKdCurve : uint32_t { Bls12_381_G2 = 0 };
  enum class SignCostError : uint32_t {
    None = 0,
    InvalidCurveOrAlgorithm = 1,
    InvalidKeyName = 2
  };
  struct SignCost {
    SignCostError error;
    __uint128_t cycles;
  };
  static SignCost cost_sign_with_ecdsa(const std::string &key_name,
                                       EcdsaCurve curve);
  static SignCost cost_sign_with_schnorr(const std::string &key_name,
                                         SchnorrAlgorithm algorithm);
  static SignCost cost_vetkd_derive_key(const std::string &key_name,
                                        VetKdCurve curve); // docs end: cost

  // docs start: calls_in_flight
  // The inter-canister calls this canister has performed whose callback has
  // not run yet. While it is non-zero, canister_pre_upgrade traps: the
  // callbacks would run against the new code. Stop the canister first.
  // The calls that run the callbacks of timers are not counted here, but
  // canister_pre_upgrade traps for them too.
  static uint32_t calls_in_flight();

  // The deadline of a best-effort (bounded wait) call in ns since the epoch,
  // 0 for a guaranteed-response call. Available in update, query, reply &
  // reject callbacks.
  uint64_t get_msg_deadline(); // docs end: calls_in_flight

#if defined(__cpp_impl_coroutine)
  // docs start: yield_fresh_budget
  // co_await ic_api.yield_fresh_budget() continues the coroutine in a new
  // message, with a fresh instruction limit, by calling the canister itself.
  // A reply or reject callback gets 38B instructions, where the first message
  // of an update gets 40B. On a stopping canister it returns the error
  // CanisterStopping: reply then with what you have. See ic_async.h. Not
  // available in C++17.
  class IC_Yield yield_fresh_budget(); // docs end: yield_fresh_budget
#endif

  // Receive things from the wire in candid format
  // docs start: from_wire
  void from_wire();
  void from_wire(CandidType arg_in);
  void from_wire(CandidArgs args_in);
  void from_wire(IC_HttpRequest &request);
  void from_wire(IC_HttpUpdateRequest &request); // docs end: from_wire

  // Convert string to __uint128_t & __int128_t
  // clang-format off
  // docs start: string_to_128
  static std::optional<__uint128_t> string_to_uint128_t(const std::string &str);
  static std::optional<__int128_t> string_to_int128_t(const std::string &str); // docs end: string_to_128
  // clang-format on

  // Convert __uint128_t & __int128_t to std::string
  // docs start: to_string_128
  static std::string to_string_128(__uint128_t v);
  static std::string to_string_128(__int128_t v); // docs end: to_string_128

  // Send things back over the wire in candid format
  // docs start: to_wire
  void to_wire();
  void to_wire(CandidType arg_out);
  void to_wire(CandidArgs args_out);
  void to_wire(const IC_HttpResponse response); // docs end: to_wire

  // A transform query of an HTTPS outcall: its argument, and its result
  // docs start: http_transform
  void from_wire(IC_HttpTransformArgs &args);
  void
  to_wire(const IC_HttpOutcallResponse &response); // docs end: http_transform

  const VecBytes &get_B_in() const { return m_B_in; }
  const VecBytes &get_B_out() const { return m_B_out; }

  // Orthogonal Persistence
  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_vector_orthogonal(const std::vector<T> &vec, T **p_data,
                          __uint128_t *len) {
    persist_container_sequence(vec, p_data, len, typeid(vec).name());
  }

  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_list_orthogonal(const std::list<T> &lst, T **p_data, __uint128_t *len) {
    persist_container_sequence(lst, p_data, len, typeid(lst).name());
  }

  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_deque_orthogonal(const std::deque<T> &dq, T **p_data,
                         __uint128_t *len) {
    persist_container_sequence(dq, p_data, len, typeid(dq).name());
  }

  template <typename T, size_t N>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_array_orthogonal(const std::array<T, N> &arr, T **p_data,
                         __uint128_t *len) {
    persist_container_sequence(arr, p_data, len, typeid(arr).name());
  }

  template <typename Key, typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_map_orthogonal(const std::map<Key, T> &mp, std::pair<Key, T> **p_data,
                       __uint128_t *len) {
    persist_container_associative(mp, p_data, len, typeid(mp).name());
  }

  template <typename Key, typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_unordered_map_orthogonal(const std::unordered_map<Key, T> &ump,
                                 std::pair<Key, T> **p_data, __uint128_t *len) {
    persist_container_associative(ump, p_data, len, typeid(ump).name());
  }

  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_set_orthogonal(const std::set<T> &st, T **p_data, __uint128_t *len) {
    persist_container_sequence(st, p_data, len, typeid(st).name());
  }

  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_unordered_set_orthogonal(const std::unordered_set<T> &ust, T **p_data,
                                 __uint128_t *len) {
    persist_container_sequence(ust, p_data, len, typeid(ust).name());
  }

  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  store_string_orthogonal(const std::string &str, char **p_data) {
    delete[] *p_data; // Delete previous memory.
    // Allocate enough memory for the string and null terminator.
    size_t len = str.size() + 1;
    *p_data = new char[len];
    std::copy(str.begin(), str.end(), *p_data);
    (*p_data)[str.size()] = '\0'; // Add null terminator.
  }

  template <typename T>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::vector<T>
  retrieve_vector_orthogonal(const T *p_data, __uint128_t len) {
    return std::vector<T>(p_data, p_data + len);
  }

  template <typename T>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::list<T>
  retrieve_list_orthogonal(const T *p_data, __uint128_t len) {
    return std::list<T>(p_data, p_data + len);
  }

  template <typename T>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::deque<T>
  retrieve_deque_orthogonal(const T *p_data, __uint128_t len) {
    return std::deque<T>(p_data, p_data + len);
  }

  template <typename T, size_t N>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::array<T, N>
  retrieve_array_orthogonal(const T *p_data, __uint128_t len) {
    std::array<T, N> arr;
    std::copy(p_data, p_data + std::min(len, static_cast<__uint128_t>(N)),
              arr.begin());
    return arr;
  }

  template <typename Key, typename T>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::map<Key, T>
  retrieve_map_orthogonal(const std::pair<Key, T> *p_data, __uint128_t len) {
    std::map<Key, T> result;
    for (__uint128_t i = 0; i < len; ++i) {
      result.insert({p_data[i].first, p_data[i].second});
    }
    return result;
  }

  template <typename Key, typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::
      unordered_map<Key, T>
      retrieve_unordered_map_orthogonal(const std::pair<Key, T> *p_data,
                                        __uint128_t len) {
    std::unordered_map<Key, T> result;
    for (__uint128_t i = 0; i < len; ++i) {
      result.insert({p_data[i].first, p_data[i].second});
    }
    return result;
  }

  template <typename T>
  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::set<T>
  retrieve_set_orthogonal(const T *p_data, __uint128_t len) {
    return std::set<T>(p_data, p_data + len);
  }

  template <typename T>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::
      unordered_set<T>
      retrieve_unordered_set_orthogonal(const T *p_data, __uint128_t len) {
    return std::unordered_set<T>(p_data, p_data + len);
  }

  [[deprecated(
      "See GitHub: icppWorld/icpp-demos/canisters/memory)")]] std::string
  retrieve_string_orthogonal(const char *p_data) {
    if (p_data == nullptr) {
      return std::string(); // Return empty string if p_data is nullptr.
    }
    return std::string(p_data);
  }

private:
  // ic_async.cpp re-attaches this instance when an awaited call resumes in a
  // reply or reject callback: the entry becomes that callback.
  friend struct IC_AsyncAccess;
  void async_attach(const CanisterBase &entry);

  CanisterBase m_canister_entry;
  bool m_debug_print{false};
  VecBytes m_B_in;
  VecBytes m_B_out;
  CandidTypePrincipal m_caller;
  CandidTypePrincipal m_canister_self;
  void msg_reply();

  bool m_called_from_wire{false};
  bool m_called_to_wire{false};

  // For sequence containers (array, list, vec, string)
  template <typename Container>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  persist_container_sequence(const Container &container,
                             typename Container::value_type **p_data,
                             __uint128_t *len,
                             const std::string container_type) {
    if (*p_data) {
      delete[] *p_data;
    }
    *len = container.size();
    *p_data = new typename Container::value_type[*len];
    if (*p_data == nullptr) {
      IC_API::trap("persist_container_sequence: Out of memory when storing " +
                   container_type);
    }
    std::copy(container.begin(), container.end(), *p_data);
  }

  // For associative containers whose data is stored using an a key (map, unordered_map)
  template <typename Container, typename NonConstValueType>
  [[deprecated("See GitHub: icppWorld/icpp-demos/canisters/memory)")]] void
  persist_container_associative(const Container &container,
                                NonConstValueType **p_data, __uint128_t *len,
                                const std::string container_type) {
    if (*p_data) {
      delete[] *p_data;
    }
    *len = container.size();
    *p_data = new NonConstValueType[*len];
    if (*p_data == nullptr) {
      IC_API::trap(
          "persist_container_associative: Out of memory when storing " +
          container_type);
    }
    auto it = container.begin();
    for (uint64_t i = 0; i < *len; ++i, ++it) {
      (*p_data)[i] = {it->first, it->second};
    }
  }
};

#include "ic_async.h"
#include "ic_management.h"
