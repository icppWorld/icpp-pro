#include "ic_timers.h"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "current_entry.h"
#include "ic0.h"
#include "ic_api.h"

namespace {
// Saturating uint64_t addition. Used everywhere we add a delay/period to a
// nanosecond timestamp so a near-UINT64_MAX argument can't wrap the deadline
// into the past and fire immediately. Saturating to UINT64_MAX is acceptable
// because the IC's global timer accepts any uint64_t and "the very far
// future" is the right behavior for absurd delays.
inline uint64_t saturating_add_u64(uint64_t a, uint64_t b) {
  uint64_t max = std::numeric_limits<uint64_t>::max();
  return (b > max - a) ? max : a + b;
}

std::vector<uint8_t> canister_self() {
  std::vector<uint8_t> bytes(ic0_canister_self_size());
  ic0_canister_self_copy(reinterpret_cast<uintptr_t>(bytes.data()), 0,
                         (uint32_t)bytes.size());
  return bytes;
}
} // namespace

// The reply and reject callback of a call of __icpp_timer. env is the timer's
// id, on the heap: an env has 32 bits on the IC, an id 64.
extern "C" void icpp_timer_callback(uintptr_t env) {
  uint64_t *p_id = reinterpret_cast<uint64_t *>(env);
  uint64_t id = *p_id;
  delete p_id;
  add_calls_in_flight(-1);

  // A trap and the refusal of a canister that is stopping have the same reject
  // code. When the canister is not running, take it for a refusal: a one-shot
  // that did trap while a stop began then fires once more after a restart,
  // which is better than losing one that never ran.
  constexpr uint32_t SYS_TRANSIENT = 2;
  constexpr uint32_t RUNNING = 1;
  uint32_t code = ic0_msg_reject_code();
  IcTimers::instance().call_done(
      id,
      code == SYS_TRANSIENT || (code != 0 && ic0_canister_status() != RUNNING));
}

void icpp_timer() {
  std::vector<uint8_t> caller(ic0_msg_caller_size());
  ic0_msg_caller_copy(reinterpret_cast<uintptr_t>(caller.data()), 0,
                      (uint32_t)caller.size());
  uint64_t id{0};
  if (caller != canister_self() || ic0_msg_arg_data_size() != sizeof(id)) {
    std::string message = "__icpp_timer: only the canister itself may call it";
    ic0_msg_reject(reinterpret_cast<uintptr_t>(message.data()),
                   (uint32_t)message.size());
    return;
  }
  ic0_msg_arg_data_copy(reinterpret_cast<uintptr_t>(&id), 0, sizeof(id));
  {
    // The entry point that a callback sees is the timer's, also here
    IC_API ic_api(CanisterGlobalTimer{"canister_global_timer"}, false);
    IcTimers::instance().run_called(id);
  }
  const uint8_t reply[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append(reinterpret_cast<uintptr_t>(reply), sizeof(reply));
  ic0_msg_reply();
}

// A canister refuses to upgrade while its calls are in flight, those of its
// timers included: their callbacks would run against the new code.
// Weak: a canister_pre_upgrade of the canister itself takes precedence, and
// its IC_API(CanisterPreUpgrade{...}) runs the same check.
// Defined here, because this file is linked into every canister.
__attribute__((weak)) void icpp_default_pre_upgrade()
    WASM_SYMBOL_EXPORTED("canister_pre_upgrade");
__attribute__((weak)) void icpp_default_pre_upgrade() {
  icpp_check_no_calls_in_flight();
}

IcTimers &IcTimers::instance() {
  static IcTimers s;
  return s;
}

uint64_t IcTimers::insert(uint64_t deadline_ns, uint64_t period_ns,
                          std::function<void()> cb, bool run_inline) {
  uint64_t id = m_next_id++;
  auto it = m_by_deadline.insert({deadline_ns, id});
  Stored s;
  s.entry.id = id;
  s.entry.deadline_ns = deadline_ns;
  s.entry.period_ns = period_ns;
  s.entry.cb = std::move(cb);
  s.entry.run_inline = run_inline;
  s.it = it;
  m_by_id.emplace(id, std::move(s));
  arm_next();
  return id;
}

uint64_t IcTimers::add_one_shot(uint64_t delay_ns, std::function<void()> cb,
                                bool run_inline) {
  uint64_t deadline = saturating_add_u64(ic0_time(), delay_ns);
  return insert(deadline, 0, std::move(cb), run_inline);
}

uint64_t IcTimers::add_recurring(uint64_t period_ns, std::function<void()> cb,
                                 bool run_inline) {
  uint64_t deadline = saturating_add_u64(ic0_time(), period_ns);
  return insert(deadline, period_ns, std::move(cb), run_inline);
}

bool IcTimers::cancel(uint64_t id) {
  auto sit = m_by_id.find(id);
  if (sit == m_by_id.end()) return false;
  if (sit->second.indexed) m_by_deadline.erase(sit->second.it);
  m_by_id.erase(sit);
  arm_next();
  return true;
}

std::size_t IcTimers::size() const { return m_by_id.size(); }

void IcTimers::clear() {
  m_by_deadline.clear();
  m_by_id.clear();
  m_waiting.clear();
  m_armed_deadline = 0;
  // Unconditionally disarm — do NOT defer to arm_next()'s cache-equality
  // skip here. After raw / custom interactions or dispatch edges the cache
  // may not reflect IC state; correctness beats saving one syscall.
  ic0_global_timer_set(0);
}

void IcTimers::arm_next() {
  uint64_t target = m_by_deadline.empty() ? 0 : m_by_deadline.begin()->first;
  if (target != m_armed_deadline) {
    ic0_global_timer_set(target);
    m_armed_deadline = target;
  }
}

void IcTimers::index_at(Stored &stored, uint64_t at_ns) {
  if (stored.indexed) m_by_deadline.erase(stored.it);
  stored.it = m_by_deadline.insert({at_ns, stored.entry.id});
  stored.indexed = true;
}

// Calls __icpp_timer. False when the IC did not take the call. The call waits
// for its response without a timeout: the canister itself always responds, and
// a one-shot must neither get lost nor run twice.
bool IcTimers::call_timer(uint64_t id) {
  static constexpr char method[] = "__icpp_timer";
  std::vector<uint8_t> self = canister_self();
  uint64_t *p_id = new uint64_t(id);
  uintptr_t fun = reinterpret_cast<uintptr_t>(&icpp_timer_callback);
  uintptr_t env = reinterpret_cast<uintptr_t>(p_id);
  ic0_call_new(reinterpret_cast<uintptr_t>(self.data()), (uint32_t)self.size(),
               reinterpret_cast<uintptr_t>(method), sizeof(method) - 1, fun,
               env, fun, env);
  ic0_call_data_append(reinterpret_cast<uintptr_t>(&id), sizeof(id));
  if (ic0_call_perform() != 0) {
    delete p_id;
    return false;
  }
  add_calls_in_flight(1);
  return true;
}

void IcTimers::run_called(uint64_t id) {
  auto sit = m_by_id.find(id);
  // Not called for: a call from before a reinstall, whose ids start again
  if (sit == m_by_id.end() || !sit->second.call_open) return;
  run(id);
}

void IcTimers::run(uint64_t id) {
  auto sit = m_by_id.find(id);
  if (sit == m_by_id.end()) return;
  auto cb = sit->second.entry.cb; // copy, in case cb mutates m_by_id
  // A one-shot is erased BEFORE its cb runs, so a cb that calls
  // cancel(its-own-id) or set_timer() observes a consistent registry state
  // ("I'm no longer registered, anything I add now is fresh").
  if (sit->second.entry.period_ns == 0) m_by_id.erase(sit);
  cb();
}

void IcTimers::call_done(uint64_t id, bool never_ran) {
  auto sit = m_by_id.find(id);
  if (sit != m_by_id.end()) {
    sit->second.call_open = false;
    if (sit->second.entry.period_ns == 0) {
      if (never_ran) {
        index_at(sit->second, sit->second.entry.deadline_ns);
      } else {
        m_by_id.erase(sit); // it trapped, which rolled back its removal
      }
    }
  }

  // There is room for another call now
  for (uint64_t waiting : std::exchange(m_waiting, {})) {
    auto wit = m_by_id.find(waiting);
    if (wit == m_by_id.end() || !wit->second.waiting) continue;
    wit->second.waiting = false;
    index_at(wit->second, wit->second.entry.deadline_ns);
  }
  arm_next();
}

void IcTimers::dispatch_due(uint64_t now_ns) {
  // The IC fired our one-shot global timer to invoke this entry, so whatever
  // we had armed is consumed at the IC level. Invalidate the cache so
  // arm_next() will re-arm unconditionally — otherwise, when the remaining
  // earliest deadline equals the previously-armed value (e.g. >MAX_PER_TICK
  // timers all sharing a deadline), arm_next would skip the syscall and the
  // remaining timers would be permanently stranded.
  m_armed_deadline = 0;

  // Gather phase: collect IDs of due timers (up to MAX_PER_TICK), then
  // mutate the registry. We deliberately store *ids*, not callback copies,
  // so a callback that calls cancel(other_id) or cancel_all_timers() during
  // the execute phase below actually prevents the targeted timer from
  // firing — the lookup in execute consults the live m_by_id and skips
  // entries that have been removed mid-batch. The earlier copy-cb-and-run
  // design fired cancelled timers anyway because the cb had already been
  // copied; that was observably wrong cancel semantics.
  struct Due {
    uint64_t id;
    uint64_t deadline_ns; // a recurring timer already has its next one
  };
  std::vector<Due> to_run;
  to_run.reserve(MAX_PER_TICK);

  while (to_run.size() < MAX_PER_TICK) {
    auto it = m_by_deadline.begin();
    if (it == m_by_deadline.end() || it->first > now_ns) break;

    uint64_t id = it->second;
    auto sit = m_by_id.find(id);
    if (sit == m_by_id.end()) {
      // Defensive: deadline index out of sync — drop the orphan and continue.
      m_by_deadline.erase(it);
      continue;
    }

    // A recurring timer whose previous call is still open skips this period
    if (!sit->second.call_open) {
      to_run.push_back({id, sit->second.entry.deadline_ns});
    }
    sit->second.waiting = false;

    if (sit->second.entry.period_ns > 0) {
      uint64_t pivot = sit->second.entry.deadline_ns;
      uint64_t period = sit->second.entry.period_ns;
      // Motoko catch-up: skip missed periods so we don't fire-storm after
      // a slow tick. Always lands strictly past now_ns. Saturating add
      // because the user's chosen period plus pivot can overflow on
      // adversarial inputs; we'd rather "never fires again" than wrap to
      // the past and fire immediately in a tight loop.
      uint64_t skipped = (now_ns >= pivot) ? (now_ns - pivot) / period : 0;
      uint64_t advance = saturating_add_u64(skipped, 1);
      // next = pivot + period * advance, computed carefully:
      uint64_t increment =
          (period > std::numeric_limits<uint64_t>::max() / advance)
              ? std::numeric_limits<uint64_t>::max()
              : period * advance;
      uint64_t next = saturating_add_u64(pivot, increment);
      m_by_deadline.erase(it);
      sit->second.entry.deadline_ns = next;
      sit->second.it = m_by_deadline.insert({next, id});
    } else {
      // One-shot: remove from the deadline index now (so the next gather
      // iteration sees the next entry), but keep it in m_by_id so that
      //   (a) the execute phase can still find the cb at run time, and
      //   (b) cancel(id) called from another callback in this batch can
      //       remove it and prevent it from firing.
      m_by_deadline.erase(it);
      sit->second.indexed = false;
    }
  }

  // Execute phase: look up each id at run time. If a previous callback
  // cancelled this id (or cleared the whole registry via cancel_all_timers),
  // m_by_id.find(id) returns end and we skip — that's the cancel-mid-batch
  // semantics the gather phase preserves above. __icpp_timer does the same
  // lookup when it runs, after the callbacks of the calls before it: calls of
  // a canister to itself arrive in the order in which they were made.
  //
  // Note: WASM is built with -fno-exceptions; if an inline callback traps, the
  // entire message rolls back, including the registry mutations above and the
  // calls made here, while the IC's global timer stays off.
  bool can_call = true;
  for (const Due &due : to_run) {
    auto sit = m_by_id.find(due.id);
    if (sit == m_by_id.end()) continue;
    if (sit->second.entry.run_inline) {
      run(due.id);
      continue;
    }
    can_call = can_call && call_timer(due.id);
    if (can_call) {
      sit->second.call_open = true;
      continue;
    }
    // Due again later, with the deadline it had
    sit->second.entry.deadline_ns = due.deadline_ns;
    sit->second.waiting = true;
    index_at(sit->second, saturating_add_u64(now_ns, RETRY_DELAY_NS));
    m_waiting.push_back(due.id);
  }

  arm_next();
}
