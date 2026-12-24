// Multi-timer registry layered on top of the IC's single global timer.
//
// The IC platform exposes one timer per canister via
// ic0.global_timer_set / canister_global_timer. IcTimers extends that into
// a scheduler that supports multiple one-shot and recurring timers, each
// identified by an id that can be passed to cancel().
//
// Each callback runs in its own message: a call of the canister to itself, of
// the method __icpp_timer, like in the Rust CDK and Motoko. A callback that
// traps rolls back only that message, so the other timers go on. A timer set
// with IC_API::TimerCallback::Inline skips the call and runs in the
// canister_global_timer message itself: cheaper, but a trap of its callback
// rolls back the whole dispatch, after which no timer fires.
//
// Inspired by Motoko's prelude/internals.mo. Implemented with std::multimap
// instead of a hand-rolled BST.
//
// Single-threaded: the IC runs one message at a time, so no synchronization
// is needed. Timer state is in-memory only and is not preserved across
// canister upgrades (re-register timers in canister_post_upgrade if needed).

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "wasm_symbol.h"

// The method that runs one timer callback. Only the canister itself may call it
void icpp_timer() WASM_SYMBOL_EXPORTED("canister_update __icpp_timer");

class IcTimers {
public:
  static IcTimers &instance();

  // Schedule a callback to fire once after delay_ns nanoseconds. Returns a
  // non-zero id that can be passed to cancel().
  uint64_t add_one_shot(uint64_t delay_ns, std::function<void()> cb,
                        bool run_inline = false);

  // Schedule a callback to fire repeatedly every period_ns nanoseconds. The
  // first firing is one period after registration. A period of 0 is treated
  // as a one-shot fire-once-at-now timer to match Motoko semantics.
  uint64_t add_recurring(uint64_t period_ns, std::function<void()> cb,
                         bool run_inline = false);

  // Remove a registered timer. Returns true if the id was found.
  bool cancel(uint64_t id);

  // Cancel every registered timer (one-shot and recurring) and unconditionally
  // disarm the IC's global timer. The unconditional disarm — i.e., always
  // calling ic0_global_timer_set(0) regardless of m_armed_deadline — is
  // deliberate: clear() is a reset helper, and prior raw / custom
  // interactions or dispatch edges may have desynchronized the cache.
  // Correctness beats saving one syscall.
  //
  // Current-dispatch semantics: if called from inside a timer callback,
  // due timers in the same batch that have NOT yet executed are also
  // cancelled — each id is looked up in m_by_id when its callback is about
  // to run, and clear() empties m_by_id, so post-clear lookups skip those
  // entries. The currently-executing callback continues to completion.
  void clear();

  // Fire all timers whose deadline is <= now_ns, capped at MAX_PER_TICK: call
  // __icpp_timer for each, or run its callback when it is inline.
  // Recurring timers are rescheduled with Motoko-style catch-up, and skip a
  // period while their previous call is still open.
  // Called from canister_global_timer.
  void dispatch_due(uint64_t now_ns);

  // In __icpp_timer: runs the callback of a timer that dispatch_due called it
  // for, unless the timer was cancelled since.
  void run_called(uint64_t id);

  // The response of that call arrived. low_id: the low 32 bits of the timer's
  // id. never_ran: the IC refused the call, so a one-shot is tried again after
  // RETRY_DELAY_NS; one that is still registered otherwise trapped, and is
  // dropped.
  void call_done(uint32_t low_id, bool never_ran);

  // The calls of __icpp_timer without a response yet. They are not part of
  // IC_API::calls_in_flight(), which would never be 0 in a callback; an upgrade
  // waits for both.
  uint32_t calls_open() const { return m_calls_open; }

  // Number of registered timers (for tests / introspection).
  std::size_t size() const;

private:
  IcTimers() = default;
  IcTimers(const IcTimers &) = delete;
  IcTimers &operator=(const IcTimers &) = delete;

  // Match Motoko's per-tick cap to prevent timer storms from starving other
  // work in the same message budget.
  static constexpr std::size_t MAX_PER_TICK = 10;

  // When a call of __icpp_timer can't be made - too few cycles, or a full
  // queue - its timer is due again after this delay, or as soon as another
  // timer's call is done. The same delay holds for a one-shot whose call was
  // refused after it was made. Not right away: each try costs a message.
  static constexpr uint64_t RETRY_DELAY_NS = 10'000'000'000;

  struct Entry {
    uint64_t id{0};
    uint64_t deadline_ns{0};
    uint64_t period_ns{0}; // 0 = one-shot
    std::function<void()> cb;
    bool run_inline{false};
  };

  using DeadlineIndex = std::multimap<uint64_t, uint64_t>;

  struct Stored {
    Entry entry;
    DeadlineIndex::iterator it;
    // False for a one-shot that is due in the running batch, or whose call is
    // open: it was taken out of the deadline index, and `it` no longer points
    // into it
    bool indexed{true};
    bool call_open{false}; // __icpp_timer was called, without a response yet
  };

  uint64_t insert(uint64_t deadline_ns, uint64_t period_ns,
                  std::function<void()> cb, bool run_inline);
  void arm_next();
  // An inline callback that traps rolls m_armed_deadline back to the deadline
  // that fired, while the IC's timer is off. Makes arm_next arm it again.
  void distrust_overdue_arming();
  // Moves a timer to another place in the deadline index
  void index_at(Stored &stored, uint64_t at_ns);
  void run(uint64_t id);
  static bool call_timer(uint64_t id);

  DeadlineIndex m_by_deadline;
  std::unordered_map<uint64_t, Stored> m_by_id;
  uint64_t m_next_id{1};
  uint64_t m_armed_deadline{0};
  uint32_t m_calls_open{0};
  // The timers whose call could not be made: see RETRY_DELAY_NS
  std::set<uint64_t> m_waiting;
};
