// A class to mimic the IC canister runtime, so we can compile,
// develop and debug using a native executable, including
// setting breakpoints in our IDE.

#include "candid_assert.h"
#include "candid_serialize.h"
#include "candid_type.h"
#include "candid_type_all_includes.h"
#include "current_entry.h"
#include "global.h"
#include "ic0.h"
#include "ic_api.h"
#include "ic_timers.h"
#include "mock_ic_.h"
#include "mock_ic_constants.h"

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

#include <iterator>
#include <limits>
#include <numeric>
#include <sstream>
#include <utility>

#if defined(__cpp_impl_coroutine)
extern "C" void icpp_call_callback(uintptr_t env); // ic_async.cpp
#endif

// IC_API::calls_in_flight counts the calls of ic_async.cpp, and not those that
// a canister makes with ic0_call_new itself
static bool is_async_call(uintptr_t fun) {
#if defined(__cpp_impl_coroutine)
  return fun == reinterpret_cast<uintptr_t>(&icpp_call_callback);
#else
  (void)fun;
  return false;
#endif
}

extern "C" void icpp_timer_callback(uintptr_t env); // ic_timers.cpp

// A call of __icpp_timer by the timers of icpp-pro, and not one that a canister
// makes with ic0_call_new itself
static bool is_timer_call(uintptr_t fun) {
  return fun == reinterpret_cast<uintptr_t>(&icpp_timer_callback);
}

MockIC::MockIC(const bool &exit_on_fail) {
  m_tests_total = 0;
  m_tests_failed = 0;
  m_B_in.clear();
  m_B_out.clear();
  m_exit_on_fail = exit_on_fail;

  global_mockIC = this;

  // Runs the callback of a timer: see ic_timers.h
  register_method("__icpp_timer", icpp_timer);
  // A test may call an entry point, e.g. canister_global_timer, before its
  // first run_test: the calls it makes need a call context
  m_canister_self = CandidTypePrincipal(std::string(MOCKIC_CANISTER_SELF));
  start_root_context("", false);
}

// template <typename Function>
// int MockIC::run_test(const std::string &test_name, Function api,
//                      const std::string &candid_in,
//                      const std::string &candid_out_expected) {

int MockIC::run_test(const std::string &test_name, void (*api_callback)(),
                     const std::string &candid_in,
                     const std::string &candid_out_expected,
                     const bool silent_on_trap, const std::string &caller) {
  // Assert the candid_out_expected, which is a string in "hex" format
  return run_test_checked(
      test_name, api_callback, candid_in, silent_on_trap, caller, [&]() {
        return candid_out_expected.empty() ||
               (reply_sent() && assert_candid_out(candid_out_expected) == 0);
      });
}

int MockIC::run_test_checked(const std::string &test_name,
                             void (*api_callback)(),
                             const std::string &candid_in,
                             const bool silent_on_trap,
                             const std::string &caller,
                             const std::function<bool()> &reply_ok) {
  ++m_tests_total;
  std::cout << "\n----------\n";
  std::cout << "MockIC run_test: " << test_name << ": \n";
  start_message(test_name, candid_in, caller, true);

  m_silent_on_trap = silent_on_trap;
  try {
    // Now call the API we're testing. It will trap if something fails.
    run_message(api_callback);

    // Deliver the calls it made. A reply sent from a callback is the reply
    // of the test.
    if (m_auto_drain && !m_events.empty()) {
      drain();
      if (m_contexts[m_root_context].done) {
        m_B_out = m_contexts[m_root_context].reply;
      }
    }
    // A trap after a co_await fails the test, like a trap before it
    if (m_contexts[m_root_context].trapped) {
      std::cout << "\nTest: '" << test_name
                << "' Failed with a trap after a co_await, or in a timer:\n";
      std::cerr << m_contexts[m_root_context].trap_message << '\n';
      return count_failure();
    }

    if (!reply_ok()) {
      std::cout << "\nTest: '" << test_name << "' Failed\n";
      return count_failure();
    }

    std::cout << "Test: " << test_name << ": Passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cout << "\nTest: '" << test_name << "' Failed with Exception:\n";
    std::cerr << e.what() << '\n';
    return count_failure();
  }
}

int MockIC::run_test(const std::string &test_name, void (*api_callback)(),
                     const std::string &candid_in,
                     const std::string &candid_out_expected,
                     const bool silent_on_trap, const std::string &caller,
                     std::string *candid_out) {

  int result = run_test(test_name, api_callback, candid_in, candid_out_expected,
                        silent_on_trap, caller);
  if (candid_out) {
    // Only a reply that was sent, not data the call appended and kept
    const CallContext &root = m_contexts[m_root_context];
    *candid_out =
        root.done && !root.rejected ? m_B_out.as_hex_string() : std::string{};
  }

  return result;
}

int MockIC::run_trap_test(const std::string &test_name, void (*api_callback)(),
                          const std::string &candid_in,
                          const bool silent_on_trap, const std::string &caller,
                          const std::string &expected_trap_message) {
  ++m_tests_total;
  std::cout << "\n----------\n";
  std::cout << "MockIC run_trap_test: " << test_name << ": \n";
  start_message(test_name, candid_in, caller, true);

  m_silent_on_trap = silent_on_trap;
  bool trapped{false};
  std::string trap_message;
  try {
    // Now call the API we're testing. It must trap, before or after a
    // co_await.
    run_message(api_callback);
    if (m_auto_drain) drain();
    if (m_contexts[m_root_context].trapped) {
      trapped = true;
      trap_message = m_contexts[m_root_context].trap_message;
    }
  } catch (const std::exception &e) {
    trapped = true;
    trap_message = e.what();
  }

  if (trapped &&
      (expected_trap_message.empty() ||
       trap_message.find(expected_trap_message) != std::string::npos)) {
    std::cout << "Test: " << test_name << ": Passed\n";
    return 0;
  }

  // If it did not trap, or with another message, give an error message
  if (trapped) {
    std::cout << "Trapped with:\n"
              << trap_message << "\nExpecting a trap message with:\n"
              << expected_trap_message << "\n";
  }
  std::cout << "\nTest: '" << test_name << "' Failed\n";
  return count_failure();
}

namespace {
// A word for the shell: in single quotes, which keep everything but a quote
std::string shell_quote(const std::string &s) {
  std::string quoted = "'";
  for (char c : s) {
    if (c == '\'') {
      quoted += "'\\''";
    } else {
      quoted += c;
    }
  }
  return quoted + "'";
}

// A new empty file in the temporary folder, removed when it goes out of scope
struct TempFile {
  std::string path;
  TempFile()
      : path((std::filesystem::temp_directory_path() / "icpp-didc-XXXXXX")
                 .string()) {
    int fd = mkstemp(path.data());
    if (fd == -1) {
      throw std::runtime_error("didc: cannot create a temporary file");
    }
    close(fd);
  }
  ~TempFile() {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
  }
  TempFile(const TempFile &) = delete;
  TempFile &operator=(const TempFile &) = delete;
};

// Runs `didc <args>` with input on its standard input, and returns what it
// writes to its standard output. Throws with its error output when it fails.
std::string run_didc(const std::string &args, const std::string &input) {
  const TempFile in;
  const TempFile err;
  std::string output;
  int status = -1;
  if (std::ofstream(in.path, std::ios::binary) << input) {
    std::string cmd = "didc " + args + " < " + shell_quote(in.path) + " 2> " +
                      shell_quote(err.path);
    if (FILE *pipe = popen(cmd.c_str(), "r")) {
      char buffer[4096];
      size_t n;
      while ((n = fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
        output.append(buffer, n);
      }
      status = pclose(pipe);
    }
  }
  std::stringstream errors;
  errors << std::ifstream(err.path).rdbuf();
  if (status != 0) {
    const bool not_found = WIFEXITED(status) && WEXITSTATUS(status) == 127;
    throw std::runtime_error("`didc " + args + "` failed" +
                             (not_found ? std::string(": is didc on the PATH?")
                                        : ":\n" + errors.str()));
  }
  while (!output.empty() && std::isspace((unsigned char)output.back())) {
    output.pop_back();
  }
  return output;
}

// Every run of white space as one space
std::string squeeze_spaces(const std::string &s) {
  std::string squeezed;
  for (char c : s) {
    if (std::isspace((unsigned char)c)) {
      if (!squeezed.empty() && squeezed.back() != ' ') squeezed += ' ';
    } else {
      squeezed += c;
    }
  }
  if (!squeezed.empty() && squeezed.back() == ' ') squeezed.pop_back();
  return squeezed;
}

std::string didc_types(const std::string &did_path, const std::string &method) {
  return "-d " + shell_quote(did_path) + " -m " + shell_quote(method);
}
} // namespace

bool MockIC::reply_sent() {
  const CallContext &root = m_contexts[m_root_context];
  if (root.rejected) {
    std::cout << "The call was rejected"
              << (root.reject_message.empty() ? "" : ": " + root.reject_message)
              << "\n";
    return false;
  }
  if (!root.done) {
    std::cout << "The call did not reply\n";
    return false;
  }
  return true;
}

int MockIC::count_failure() {
  ++m_tests_failed;
  if (m_exit_on_fail) {
    test_summary();
    exit(1);
  }
  return 1;
}

bool MockIC::encode_text_arg(const std::string &test_name,
                             const std::string &did_path,
                             const std::string &method,
                             const std::string &arg_text,
                             std::string *candid_in) {
  try {
    *candid_in = run_didc("encode " + didc_types(did_path, method), arg_text);
    return true;
  } catch (const std::exception &e) {
    ++m_tests_total;
    std::cout << "\n----------\n";
    std::cout << "Test: '" << test_name << "' Failed:\n" << e.what() << "\n";
    count_failure();
    return false;
  }
}

int MockIC::run_test_text(const std::string &test_name, void (*api_callback)(),
                          const std::string &did_path,
                          const std::string &method,
                          const std::string &arg_text,
                          const std::string &reply_expected,
                          const bool silent_on_trap, const std::string &caller,
                          std::string *reply_out) {
  // Before the call, which may change it
  const std::string expected = squeeze_spaces(reply_expected);
  // Written to *reply_out last, which may be any of the arguments
  std::string decoded;
  std::string candid_in;
  int result = 1;
  if (encode_text_arg(test_name, did_path, method, arg_text, &candid_in)) {
    result = run_test_checked(
        test_name, api_callback, candid_in, silent_on_trap, caller, [&]() {
          if (!reply_sent()) return false;
          decoded = run_didc("decode " + didc_types(did_path, method),
                             m_contexts[m_root_context].reply.as_hex_string());
          if (expected.empty() ||
              squeeze_spaces(decoded).find(expected) != std::string::npos) {
            return true;
          }
          std::cout << "The reply:\n"
                    << decoded << "\ndoes not contain:\n"
                    << expected << "\n";
          return false;
        });
  }
  if (reply_out) *reply_out = std::move(decoded);
  return result;
}

int MockIC::run_trap_test_text(
    const std::string &test_name, void (*api_callback)(),
    const std::string &did_path, const std::string &method,
    const std::string &arg_text, const bool silent_on_trap,
    const std::string &caller, const std::string &expected_trap_message) {
  std::string candid_in;
  if (!encode_text_arg(test_name, did_path, method, arg_text, &candid_in)) {
    return 1;
  }
  return run_trap_test(test_name, api_callback, candid_in, silent_on_trap,
                       caller, expected_trap_message);
}

MockIC::CallHandle MockIC::start_call(const std::string &name,
                                      void (*api_callback)(),
                                      const std::string &candid_in,
                                      const std::string &caller) {
  std::cout << "\n----------\n";
  std::cout << "MockIC start_call: " << name << ": \n";
  // Never forgets the earlier calls: their handles stay valid
  start_message(name, candid_in, caller, false);
  CallHandle handle{m_generation, m_root_context};
  try {
    run_message(api_callback);
  } catch (const std::exception &e) {
    std::cout << "Mock IC: '" << name << "' trapped: " << e.what() << "\n";
    if (!m_contexts[handle.context].done) {
      respond(handle.context, false, {}, 5,
              std::string("trapped: ") + e.what());
    }
  }
  return handle;
}

MockIC::CallContext &MockIC::context(CallHandle h) {
  if (h.generation != m_generation || h.context >= m_contexts.size()) {
    IC_API::trap("MockIC: a stale CallHandle - a run_test or run_trap_test "
                 "forgot its call");
  }
  return m_contexts[h.context];
}

int MockIC::test_summary() {
  std::cout << "\n----------\n";
  std::cout << "Total tests: " << m_tests_total << std::endl;
  std::cout << "- Passed   : " << m_tests_total - m_tests_failed << std::endl;
  std::cout << "- Failed   : " << m_tests_failed << std::endl;

  if (m_tests_failed > 0) {
    return 1;
  }
  return 0;
}

void MockIC::msg_reply_data_append(uintptr_t src, uint32_t size) {
  uint8_t *bytes = (uint8_t *)(void *)src;
  m_B_out.append_bytes(bytes, size);
}

// Assert the serialized candid VecBytes against a string in "hex" format (didc encode)
int MockIC::assert_candid_out(const std::string &candid_out_expected) {
  return CandidAssert::assert_candid(m_B_out, candid_out_expected, true);
}

// ---------------------------------------------------------------------------
// Inter-canister calls

MockIC::MockResponse MockIC::MockResponse::reply(const std::string &hex,
                                                 __uint128_t accept) {
  MockResponse response;
  response.reply_hex = hex;
  response.accept_cycles = accept;
  return response;
}

MockIC::MockResponse MockIC::MockResponse::reject(uint32_t code,
                                                  const std::string &message) {
  MockResponse response;
  response.is_reply = false;
  response.reject_code = code;
  response.reject_message = message;
  return response;
}

MockIC::MockResponse MockIC::MockResponse::timeout() {
  return reject(6, "IC0506: deadline expired before the response arrived");
}

void MockIC::register_method(const std::string &name, void (*fn)(),
                             MethodKind kind) {
  m_methods[name] = Method{fn, kind};
}

void MockIC::expect_call(const std::string &callee, const std::string &method,
                         const MockResponse &response) {
  m_expected[{callee, method}] = response;
}

void MockIC::start_message(const std::string &test_name,
                           const std::string &candid_in,
                           const std::string &caller, bool reset) {
  m_B_in.clear();
  m_B_out.clear();
  m_B_in.store_hex_string(candid_in);
  m_caller = CandidTypePrincipal(caller);
  start_root_context(test_name, reset);
}

// A test starts a new root call context. A run_test or run_trap_test forgets
// the earlier calls, unless calls are still queued from a test that turned
// auto_drain off: their contexts must stay valid.
void MockIC::start_root_context(const std::string &method, bool reset) {
  if (reset && m_events.empty()) {
    m_calls.clear();
    m_contexts.clear();
    ++m_generation;
  }
  CallContext context;
  context.caller = m_caller;
  context.method = method;
  context.cycles_available = m_msg_cycles_available;
  m_contexts.push_back(context);
  m_root_context = m_contexts.size() - 1;
  m_current_context = m_root_context;
}

void MockIC::call_new(const std::vector<uint8_t> &callee,
                      const std::string &method, uintptr_t fun, uintptr_t env) {
  m_building = PendingCall{};
  m_building.callee = callee;
  m_building.method = method;
  m_building.fun = fun;
  m_building.env = env;
  m_building.origin = m_current_context;
  CanisterBase *entry = current_entry();
  m_building.origin_composite = entry != nullptr && entry->is_composite();
}

void MockIC::call_data_append(const uint8_t *src, uint32_t size) {
  m_building.args.insert(m_building.args.end(), src, src + size);
}

void MockIC::call_cycles_add(__uint128_t cycles) {
  m_building.cycles += cycles;
}

void MockIC::call_on_cleanup(uintptr_t fun, uintptr_t env) {
  m_building.cleanup_fun = fun;
  m_building.cleanup_env = env;
}

void MockIC::call_with_best_effort_response(uint32_t timeout_seconds) {
  m_building.timeout_seconds = std::min<uint32_t>(timeout_seconds, 300);
}

uint32_t MockIC::call_perform() {
  uint32_t rc = m_next_perform_rc;
  m_next_perform_rc = 0;
  if (rc != 0) return rc;

  // The cycles sent along leave the balance now; what the callee does not
  // accept comes back with the response.
  m_cycles_balance -= m_building.cycles;
  m_calls.push_back(m_building);
  m_contexts[m_current_context].outstanding++;
  Event event;
  event.call = m_calls.size() - 1;
  m_events.push_back(event);
  return 0;
}

// The reply or reject of the current call context answers the call that
// created it.
void MockIC::respond(size_t context, bool is_reply,
                     const std::vector<uint8_t> &reply, uint32_t reject_code,
                     const std::string &reject_message) {
  CallContext &ctx = m_contexts[context];
  ctx.done = true;
  ctx.rejected = !is_reply;
  ctx.reject_message = reject_message;
  if (ctx.from_call < 0) return; // the root context: the reply of the test
  Event event;
  event.is_response = true;
  event.call = (size_t)ctx.from_call;
  event.is_reply = is_reply;
  event.reply = reply;
  event.reject_code = reject_code;
  event.reject_message = reject_message;
  event.refund = m_msg_cycles_available; // not accepted
  m_events.push_back(event);
}

void MockIC::msg_reply() {
  CallContext &ctx = m_contexts[m_current_context];
  ctx.reply = m_B_out;
  respond(m_current_context, true, m_B_out.vec_uint8_t(), 0, "");
}

void MockIC::msg_reject(const std::string &message) {
  respond(m_current_context, false, {}, 4, message); // CANISTER_REJECT
}

void MockIC::refuse_if_answered(const char *api) {
  if (m_in_message && m_contexts[m_current_context].done) {
    IC_API::trap(std::string("\"") + api +
                 "\": the call was already answered, with a reply or a reject");
  }
}

void MockIC::run_message(const std::function<void()> &message) {
  // A message only appends to these
  const size_t calls = m_calls.size();
  const size_t events = m_events.size();
  const size_t context = m_current_context;
  const bool was_done = m_contexts[context].done;
  const __uint128_t balance = m_cycles_balance;
  const __uint128_t cycles_available = m_msg_cycles_available;
  m_in_message = true;
  try {
    message();
    m_in_message = false;
  } catch (...) {
    m_in_message = false;
    // The coroutine that made a dropped call never resumes: its frame leaks,
    // where the IC restores the heap
    for (size_t i = calls; i < m_calls.size(); ++i) {
      const PendingCall &call = m_calls[i];
      m_contexts[context].outstanding--;
      if (is_timer_call(call.fun)) {
        IcTimers::instance().call_done((uint32_t)call.env, true);
        continue;
      }
      if (is_async_call(call.fun) && !call.origin_composite) {
        add_calls_in_flight(-1);
      }
    }
    m_calls.erase(m_calls.begin() + (std::ptrdiff_t)calls, m_calls.end());
    m_events.erase(m_events.begin() + (std::ptrdiff_t)events, m_events.end());
    // The cycles sent along with the calls, accepted or burned
    m_cycles_balance = balance;
    m_msg_cycles_available = cycles_available;
    CallContext &ctx = m_contexts[context];
    if (!was_done && ctx.done) {
      ctx.done = false;
      ctx.rejected = false;
      ctx.reject_message.clear();
    }
    throw;
  }
}

void MockIC::record_trap(size_t index, const std::string &message) {
  while (true) {
    CallContext &ctx = m_contexts[index];
    if (!ctx.trapped) {
      ctx.trapped = true;
      ctx.trap_message = message;
    }
    if (ctx.from_call < 0) return;
    const PendingCall &call = m_calls[(size_t)ctx.from_call];
    if (!is_timer_call(call.fun)) return;
    index = call.origin;
  }
}

void MockIC::drain() {
  while (drain_one()) {
  }
}

bool MockIC::drain_one() {
  if (m_in_message) {
    IC_API::trap("MockIC::drain: a message is running, and the IC delivers no "
                 "calls or responses before it ends");
  }
  if (m_events.empty()) return false;
  Event event = m_events.front();
  m_events.pop_front();
  if (event.is_response) {
    deliver_response(event);
  } else {
    deliver_request(event.call);
  }
  return true;
}

namespace {
// The Mock IC's state of the message being executed, saved around a nested
// message execution.
struct SavedMessage {
  VecBytes B_in, B_out;
  CandidTypePrincipal caller;
  size_t context;
  __uint128_t cycles_available, cycles_refunded;
  uint32_t reject_code;
  std::string reject_message, method_name;
  uint64_t deadline;
  std::optional<CanisterBase> entry;
  IC_API *ic_api;
};
} // namespace

bool MockIC::management_reply(const std::string &method,
                              std::vector<uint8_t> &reply) {
  ++m_management_counter;
  // Deterministic bytes that differ per call
  auto bytes = [this](size_t n) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i)
      v[i] = (uint8_t)(m_management_counter * 31 + i);
    return v;
  };
  CandidArgs out;
  if (method == "update_settings" || method == "start_canister" ||
      method == "stop_canister" || method == "delete_canister" ||
      method == "deposit_cycles" || method == "install_code" ||
      method == "install_chunked_code" || method == "uninstall_code" ||
      method == "clear_chunk_store" || method == "load_canister_snapshot" ||
      method == "delete_canister_snapshot" ||
      method == "upload_canister_snapshot_data" ||
      method == "provisional_top_up_canister") {
    // An empty reply: '()'
  } else if (method == "raw_rand") {
    out.append(CandidTypeVecNat8{bytes(32)});
  } else if (method == "create_canister" ||
             method == "provisional_create_canister_with_cycles") {
    // A new principal, like those of the local network's canisters
    std::vector<uint8_t> id{
        0, 0, 0, 0, 0, 0x10, 0, (uint8_t)m_management_counter, 1, 1};
    CandidTypeRecord result;
    result.append("canister_id", CandidTypePrincipal{id});
    out.append(result);
  } else if (method == "ecdsa_public_key" || method == "schnorr_public_key") {
    CandidTypeRecord result;
    result.append("public_key", CandidTypeVecNat8{bytes(33)});
    result.append("chain_code", CandidTypeVecNat8{bytes(32)});
    out.append(result);
  } else if (method == "sign_with_ecdsa" || method == "sign_with_schnorr") {
    CandidTypeRecord result;
    result.append("signature", CandidTypeVecNat8{bytes(64)});
    out.append(result);
  } else if (method == "vetkd_public_key") {
    CandidTypeRecord result;
    result.append("public_key", CandidTypeVecNat8{bytes(96)});
    out.append(result);
  } else if (method == "vetkd_derive_key") {
    CandidTypeRecord result;
    result.append("encrypted_key", CandidTypeVecNat8{bytes(192)});
    out.append(result);
  } else {
    return false;
  }
  reply = CandidSerialize(std::move(out)).get_B().vec_uint8_t();
  return true;
}

const MockIC::PendingCall *MockIC::last_call(const std::string &callee,
                                             const std::string &method) {
  for (auto it = m_calls.rbegin(); it != m_calls.rend(); ++it) {
    if (it->method == method &&
        CandidTypePrincipal(it->callee).get_text() == callee) {
      return &*it;
    }
  }
  return nullptr;
}

std::string MockIC::last_call_arg_hex(const std::string &callee,
                                      const std::string &method) {
  const PendingCall *call = last_call(callee, method);
  if (!call) return "";
  VecBytes bytes;
  bytes.store(call->args.data(), (uint32_t)call->args.size());
  return bytes.as_hex_string();
}

__uint128_t MockIC::last_call_cycles(const std::string &callee,
                                     const std::string &method) {
  const PendingCall *call = last_call(callee, method);
  return call ? call->cycles : 0;
}

std::optional<uint32_t> MockIC::last_call_timeout(const std::string &callee,
                                                  const std::string &method) {
  const PendingCall *call = last_call(callee, method);
  return call ? call->timeout_seconds : std::nullopt;
}

void MockIC::deliver_request(size_t call_index) {
  PendingCall call = m_calls[call_index];
  std::string callee = CandidTypePrincipal(call.callee).get_text();

  // Another canister: the programmed response, if any
  if (callee != m_canister_self.get_text()) {
    Event event;
    event.is_response = true;
    event.call = call_index;
    auto it = m_expected.find({callee, call.method});
    std::vector<uint8_t> management;
    if (it == m_expected.end() && callee == "aaaaa-aa" &&
        management_reply(call.method, management)) {
      // The management canister: what the Mock IC knows of it. The cycles
      // sent along pay for the operation.
      event.is_reply = true;
      event.reply = management;
      event.refund = 0;
    } else if (it == m_expected.end()) {
      event.is_reply = false;
      event.reject_code = 3; // DESTINATION_INVALID
      event.reject_message = "Mock IC: no response for " + callee + "." +
                             call.method + " - set one with expect_call";
      event.refund = call.cycles;
    } else {
      const MockResponse &response = it->second;
      event.is_reply = response.is_reply;
      if (response.is_reply) {
        VecBytes bytes;
        bytes.store_hex_string(response.reply_hex);
        event.reply = bytes.vec_uint8_t();
      }
      event.reject_code = response.reject_code;
      event.reject_message = response.reject_message;
      __uint128_t accepted =
          response.is_reply ? std::min(response.accept_cycles, call.cycles) : 0;
      event.refund = call.cycles - accepted;
    }
    m_events.push_back(event);
    return;
  }

  // The canister itself. Stopping or stopped, it rejects every call, like
  // the IC: "Canister <id> is stopping".
  if (m_canister_status != MOCKIC_CANISTER_STATUS_RUNNING) {
    Event event;
    event.is_response = true;
    event.call = call_index;
    event.is_reply = false;
    event.reject_code = 5; // CANISTER_ERROR
    event.reject_message =
        "Canister " + callee +
        (m_canister_status == MOCKIC_CANISTER_STATUS_STOPPED ? " is stopped"
                                                             : " is stopping");
    event.refund = call.cycles;
    m_events.push_back(event);
    return;
  }
  // Run the method, in a new call context.
  // ic_api.yield_fresh_budget() calls __icpp_yield, which only replies.
  if (call.method == "__icpp_yield" && m_methods.count(call.method) == 0) {
    Event event;
    event.is_response = true;
    event.call = call_index;
    event.reply = {'D', 'I', 'D', 'L', 0, 0};
    event.refund = call.cycles;
    m_events.push_back(event);
    return;
  }
  auto method = m_methods.find(call.method);
  if (method == m_methods.end()) {
    Event event;
    event.is_response = true;
    event.call = call_index;
    event.is_reply = false;
    event.reject_code = 5; // CANISTER_ERROR
    event.reject_message = "Mock IC: the canister has no method '" +
                           call.method + "' - register it with register_method";
    event.refund = call.cycles;
    m_events.push_back(event);
    return;
  }
  // The rules of composite queries, as the replica enforces them
  std::string refused;
  if (call.origin_composite && method->second.kind == MethodKind::Update) {
    refused = "Mock IC: a composite query can only call query and composite "
              "query methods, and '" +
              call.method + "' is an update method";
  } else if (!call.origin_composite &&
             method->second.kind == MethodKind::CompositeQuery) {
    refused = "Mock IC: the composite query '" + call.method +
              "' cannot be called in replicated mode";
  }
  if (!refused.empty()) {
    Event event;
    event.is_response = true;
    event.call = call_index;
    event.is_reply = false;
    event.reject_code = 5; // CANISTER_ERROR
    event.reject_message = refused;
    event.refund = call.cycles;
    m_events.push_back(event);
    return;
  }

  SavedMessage saved{m_B_in,
                     m_B_out,
                     m_caller,
                     m_current_context,
                     m_msg_cycles_available,
                     m_msg_cycles_refunded,
                     m_msg_reject_code,
                     m_msg_reject_message,
                     m_msg_method_name,
                     m_msg_deadline,
                     std::nullopt,
                     live_ic_api()};
  if (current_entry() != nullptr) saved.entry = *current_entry();

  CallContext context;
  context.caller = m_canister_self;
  context.method = call.method;
  context.from_call = (int)call_index;
  // A deadline: ns since the epoch, from the timeout of a bounded-wait call
  if (call.timeout_seconds) {
    context.deadline =
        ic0_time() + (uint64_t)*call.timeout_seconds * 1'000'000'000;
  }
  m_contexts.push_back(context);
  m_current_context = m_contexts.size() - 1;
  m_B_in.store(call.args.data(), (uint32_t)call.args.size());
  m_B_out.clear();
  m_caller = m_canister_self;
  m_msg_cycles_available = call.cycles;
  m_msg_reject_code = 0;
  m_msg_reject_message.clear();
  m_msg_method_name = call.method;
  m_msg_deadline = m_contexts[m_current_context].deadline;

  size_t index = m_current_context;
  try {
    run_message(method->second.fn);
  } catch (const std::exception &e) {
    std::cout << "Mock IC: '" << call.method << "' trapped: " << e.what()
              << "\n";
    if (!m_contexts[index].done) {
      respond(index, false, {}, 5, std::string("trapped: ") + e.what());
    }
    if (is_timer_call(call.fun)) {
      record_trap(index, std::string("trapped: ") + e.what());
    }
  }
  CallContext &ctx = m_contexts[index];
  ctx.cycles_available = m_msg_cycles_available;
  if (!ctx.done && ctx.outstanding == 0) {
    respond(index, false, {}, 5, "the canister did not reply to the call");
  }

  m_B_in = saved.B_in;
  m_B_out = saved.B_out;
  m_caller = saved.caller;
  m_current_context = saved.context;
  m_msg_cycles_available = saved.cycles_available;
  m_msg_cycles_refunded = saved.cycles_refunded;
  m_msg_reject_code = saved.reject_code;
  m_msg_reject_message = saved.reject_message;
  m_msg_method_name = saved.method_name;
  m_msg_deadline = saved.deadline;
  if (saved.entry) {
    set_current_entry(*saved.entry);
  } else {
    clear_current_entry();
  }
  set_live_ic_api(saved.ic_api);
}

void MockIC::deliver_response(const Event &event) {
  PendingCall call = m_calls[event.call];
  size_t origin = call.origin;
  m_contexts[origin].outstanding--;
  m_cycles_balance += event.refund;

  if (!call.has_callback()) return;

  SavedMessage saved{m_B_in,
                     m_B_out,
                     m_caller,
                     m_current_context,
                     m_msg_cycles_available,
                     m_msg_cycles_refunded,
                     m_msg_reject_code,
                     m_msg_reject_message,
                     m_msg_method_name,
                     m_msg_deadline,
                     std::nullopt,
                     live_ic_api()};
  if (current_entry() != nullptr) saved.entry = *current_entry();

  CallContext &ctx = m_contexts[origin];
  m_current_context = origin;
  m_B_in.clear();
  if (event.is_reply) {
    m_B_in.store(event.reply.data(), (uint32_t)event.reply.size());
  }
  m_B_out.clear();
  m_caller = ctx.caller;
  m_msg_cycles_available = ctx.cycles_available;
  m_msg_cycles_refunded = event.refund;
  m_msg_reject_code = event.is_reply ? 0 : event.reject_code;
  m_msg_reject_message = event.is_reply ? "" : event.reject_message;
  m_msg_method_name = ctx.method;
  m_msg_deadline = ctx.deadline; // of the call this context answers

  std::optional<std::string> trap;
  try {
    run_message([&call]() {
      reinterpret_cast<void (*)(uintptr_t)>(call.fun)(call.env);
    });
  } catch (const std::exception &e) {
    std::cout << "Mock IC: the callback of '" << call.method
              << "' trapped: " << e.what() << "\n";
    trap = e.what();
    if (call.cleanup_fun != 0) {
      try {
        reinterpret_cast<void (*)(uintptr_t)>(call.cleanup_fun)(
            call.cleanup_env);
      } catch (const std::exception &e2) {
        std::cout << "Mock IC: the cleanup of '" << call.method
                  << "' trapped: " << e2.what() << "\n";
      }
    }
  }
  CallContext &after = m_contexts[origin];
  after.cycles_available = m_msg_cycles_available;
  // A trap anywhere in the call counts, also when another coroutine of the
  // same call is still waiting for its response
  if (trap) record_trap(origin, "trapped: " + *trap);
  // Also the root context: a call of the test that traps after a co_await
  if (!after.done && after.outstanding == 0) {
    respond(origin, false, {}, 5,
            after.trapped ? after.trap_message
                          : "the canister did not reply to the call");
  }

  m_B_in = saved.B_in;
  m_B_out = saved.B_out;
  m_caller = saved.caller;
  m_current_context = saved.context;
  m_msg_cycles_available = saved.cycles_available;
  m_msg_cycles_refunded = saved.cycles_refunded;
  m_msg_reject_code = saved.reject_code;
  m_msg_reject_message = saved.reject_message;
  m_msg_method_name = saved.method_name;
  m_msg_deadline = saved.deadline;
  if (saved.entry) {
    set_current_entry(*saved.entry);
  } else {
    clear_current_entry();
  }
  set_live_ic_api(saved.ic_api);
}

MockIC::~MockIC() {}