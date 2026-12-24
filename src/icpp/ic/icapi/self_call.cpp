#include "self_call.h"

#include <string>

#include "ic0.h"

std::vector<uint8_t> icpp_canister_self_bytes() {
  std::vector<uint8_t> bytes(ic0_canister_self_size());
  ic0_canister_self_copy(reinterpret_cast<uintptr_t>(bytes.data()), 0,
                         (uint32_t)bytes.size());
  return bytes;
}

bool icpp_reject_unless_self(const char *method) {
  std::vector<uint8_t> caller(ic0_msg_caller_size());
  ic0_msg_caller_copy(reinterpret_cast<uintptr_t>(caller.data()), 0,
                      (uint32_t)caller.size());
  if (caller == icpp_canister_self_bytes()) return false;
  std::string message =
      std::string(method) + ": only the canister itself may call it";
  ic0_msg_reject(reinterpret_cast<uintptr_t>(message.data()),
                 (uint32_t)message.size());
  return true;
}

void icpp_reply_empty() {
  const uint8_t reply[] = {'D', 'I', 'D', 'L', 0, 0};
  ic0_msg_reply_data_append(reinterpret_cast<uintptr_t>(reply), sizeof(reply));
  ic0_msg_reply();
}
