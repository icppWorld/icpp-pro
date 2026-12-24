// What the methods that a canister calls on itself share: __icpp_timer
// (ic_timers.cpp) and __icpp_yield (ic_async.cpp). Internal to icpp, and
// without coroutines, so also in C++17 builds.

#pragma once

#include <cstdint>
#include <vector>

std::vector<uint8_t> canister_self_bytes();

// Rejects the call unless the canister itself made it. True when it rejected:
// the method then returns at once.
bool reject_unless_self(const char *method);

// Replies with an empty Candid argument list: ().
void reply_empty();
