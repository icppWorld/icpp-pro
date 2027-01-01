// A minimal canister demonstrating IC_API timer support.
//
// - start_one_shot()           : schedules a one-shot that increments
//                                g_one_shot_count after a tiny delay.
// - start_recurring(period_ns) : schedules a recurring timer that
//                                increments g_recurring_count every period.
// - start_recurring_inline(period_ns) : the same, with an inline callback.
// - start_trapping_one_shot()  : schedules a one-shot whose callback traps.
// - start_trapping_recurring(period_ns) : a recurring one that always traps.
// - start_recurring_and_trapping_inline(period_ns) : a recurring timer, and an
//                                inline one that traps. Returns the id of the
//                                second.
// - start_filling_call_queue() : makes calls to itself until the IC refuses
//                                one, and keeps them open. Local network only.
// - release_call_queue()       : lets those calls finish.
// - stop_timer(id)             : cancels a previously registered timer.
// - get_*                      : query counters / registry size.
// - reset_counts()             : zero counters and cancel all timers.

#include "my_canister.h"

#include <string>

#include "ic_api.h"
#include "ic_timers.h"

uint64_t g_one_shot_count{0};
uint64_t g_recurring_count{0};
uint64_t g_inline_count{0};

// One-shot delay used by start_one_shot. Zero so the deadline lands at "now"
// and the next canister_global_timer tick will fire it.
constexpr uint64_t ONE_SHOT_DELAY_NS = 0;

void canister_init() {
  IC_API ic_api(CanisterInit{std::string(__func__)}, false);
}

void start_one_shot() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  ic_api.from_wire();
  uint64_t id =
      IC_API::set_timer(ONE_SHOT_DELAY_NS, []() { ++g_one_shot_count; });
  ic_api.to_wire(CandidTypeNat64{id});
}

void start_recurring() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  uint64_t period_ns{0};
  ic_api.from_wire(CandidTypeNat64{&period_ns});
  uint64_t id =
      IC_API::set_timer_recurring(period_ns, []() { ++g_recurring_count; });
  ic_api.to_wire(CandidTypeNat64{id});
}

void start_recurring_inline() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  uint64_t period_ns{0};
  ic_api.from_wire(CandidTypeNat64{&period_ns});
  uint64_t id = IC_API::set_timer_recurring(
      period_ns, []() { ++g_inline_count; }, IC_API::TimerCallback::Inline);
  ic_api.to_wire(CandidTypeNat64{id});
}

void start_trapping_one_shot() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  ic_api.from_wire();
  uint64_t id = IC_API::set_timer(ONE_SHOT_DELAY_NS, []() {
    IC_API::trap("the one-shot callback traps on purpose");
  });
  ic_api.to_wire(CandidTypeNat64{id});
}

void start_trapping_recurring() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  uint64_t period_ns{0};
  ic_api.from_wire(CandidTypeNat64{&period_ns});
  uint64_t id = IC_API::set_timer_recurring(period_ns, []() {
    IC_API::trap("the recurring callback traps on purpose");
  });
  ic_api.to_wire(CandidTypeNat64{id});
}

void start_recurring_and_trapping_inline() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  uint64_t period_ns{0};
  ic_api.from_wire(CandidTypeNat64{&period_ns});
  // Both are due at the same time
  IC_API::set_timer_recurring(period_ns, []() { ++g_recurring_count; });
  uint64_t id = IC_API::set_timer_recurring(
      period_ns, []() { IC_API::trap("the inline callback traps on purpose"); },
      IC_API::TimerCallback::Inline);
  ic_api.to_wire(CandidTypeNat64{id});
}

namespace {
bool g_call_queue_full{false};
bool g_call_queue_released{false};
} // namespace

// Calls itself before it replies, so each call stays open until the calls after
// it have finished. The one whose own call the IC refuses - the queue holds 500
// calls - keeps them all open until release_call_queue(), or for 2 minutes at
// most. Its calls of raw_rand go to another queue.
IC_Async fill_call_queue_async() {
  IC_API ic_api(CanisterUpdate{"fill_call_queue"}, false);
  ic_api.from_wire();
  IC_CallResult<IC_CallReply> r = co_await IC_Call::bounded_wait(
      ic_api.get_canister_self(), "fill_call_queue");
  if (!r && r.error().kind == IC_CallError::Kind::CallPerformFailed) {
    g_call_queue_full = true;
    uint64_t until = IC_API::time() + 120'000'000'000;
    while (!g_call_queue_released && IC_API::time() < until) {
      (void)co_await IC_Management::raw_rand();
    }
    g_call_queue_full = false;
  }
  ic_api.to_wire();
}
void fill_call_queue() { fill_call_queue_async(); }

// '()' -> '(bool)': whether it started
IC_Async start_filling_call_queue_async() {
  IC_API ic_api(CanisterUpdate{"start_filling_call_queue"}, false);
  ic_api.from_wire();
  g_call_queue_released = false;
  // An open call reserves the cycles for its response
  CandidTypePrincipal self = ic_api.get_canister_self();
  IC_CallResult<void> r = co_await IC_Management::provisional_top_up_canister(
      self, __uint128_t(200'000'000'000'000));
  if (r) r = IC_Call::bounded_wait(self, "fill_call_queue").oneway();
  ic_api.to_wire(CandidTypeBool{r.has_value()});
}
void start_filling_call_queue() { start_filling_call_queue_async(); }

void release_call_queue() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  ic_api.from_wire();
  g_call_queue_released = true;
  ic_api.to_wire();
}

void is_call_queue_full() {
  IC_API ic_api(CanisterQuery{std::string(__func__)}, false);
  ic_api.from_wire();
  ic_api.to_wire(CandidTypeBool{g_call_queue_full});
}

void stop_timer() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  uint64_t id{0};
  ic_api.from_wire(CandidTypeNat64{&id});
  bool ok = IC_API::cancel_timer(id);
  ic_api.to_wire(CandidTypeBool{ok});
}

void reset_counts() {
  IC_API ic_api(CanisterUpdate{std::string(__func__)}, false);
  ic_api.from_wire();
  g_one_shot_count = 0;
  g_recurring_count = 0;
  g_inline_count = 0;
  // Cancel every registered timer too — the docstring at the top of this
  // file says reset_counts "zeros counters and cancels all timers", and
  // pytest scenarios depend on a clean registry between scenarios.
  IC_API::cancel_all_timers();
  ic_api.to_wire();
}

void get_one_shot_count() {
  IC_API ic_api(CanisterQuery{std::string(__func__)}, false);
  ic_api.from_wire();
  ic_api.to_wire(CandidTypeNat64{g_one_shot_count});
}

void get_recurring_count() {
  IC_API ic_api(CanisterQuery{std::string(__func__)}, false);
  ic_api.from_wire();
  ic_api.to_wire(CandidTypeNat64{g_recurring_count});
}

void get_inline_count() {
  IC_API ic_api(CanisterQuery{std::string(__func__)}, false);
  ic_api.from_wire();
  ic_api.to_wire(CandidTypeNat64{g_inline_count});
}

void get_timer_count() {
  IC_API ic_api(CanisterQuery{std::string(__func__)}, false);
  ic_api.from_wire();
  ic_api.to_wire(
      CandidTypeNat64{static_cast<uint64_t>(IcTimers::instance().size())});
}
