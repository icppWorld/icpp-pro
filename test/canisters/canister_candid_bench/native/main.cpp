// Runs every benchmark method once through the Mock IC, with small values.
// Build it with `icpp build-native`, run it with `icpp run-native`.
//
// Natively, ic0.performance_counter counts nanoseconds, so this checks only
// that each method decodes or encodes and replies the right size. The
// instruction counts come from the deployed canister (test/test_apis.py).

#include "main.h"

#include <cstdint>
#include <string>

#include "../src/my_canister.h"

#include "mock_ic.h"

int main() {
  MockIC mockIC(true);
  // A counter that stays at 0 keeps the replies the same on every run
  mockIC.set_performance_counter([](uint32_t) -> uint64_t { return 0; });
  const std::string did = "src/my_canister.did";

  // Decoding: the size is the number of payload bytes hashed
  mockIC.run_test_text(
      "decode_smtp_request", decode_smtp_request, did, "decode_smtp_request",
      "(record { message = opt record { headers = vec { record { name = "
      "\"From\"; value = \"a@b.c\" } }; body = blob \"\\01\\02\\03\" }; "
      "envelope = null; gateway_flags = null; message_id = null })",
      "size = 12 : nat64");
  mockIC.run_test_text(
      "decode_mail_send", decode_mail_send, did, "decode_mail_send",
      "(record { client_id = \"c1\"; to = vec { \"x@y.z\" }; cc = vec {}; bcc "
      "= vec {}; subject = \"Hi\"; html_body = \"<p>\"; attachments = vec { "
      "record { filename = \"a.txt\"; content = blob \"abcd\" } } })",
      "size = 21 : nat64");
  mockIC.run_test_text("decode_blob", decode_blob, did, "decode_blob",
                       "(blob \"abcdef\")", "size = 6 : nat64");
  mockIC.run_test_text("decode_text", decode_text, did, "decode_text",
                       "(\"hello\")", "size = 5 : nat64");
  mockIC.run_test_text("decode_vec_nat64", decode_vec_nat64, did,
                       "decode_vec_nat64", "(vec { 1; 2; 3 })",
                       "size = 24 : nat64");
  mockIC.run_test_text(
      "decode_vec_record10", decode_vec_record10, did, "decode_vec_record10",
      "(vec { record { f0 = 1; f1 = 2; f2 = 3; f3 = 4; f4 = 5; f5 = \"a\"; f6 "
      "= \"bb\"; f7 = \"\"; f8 = \"c\"; f9 = \"d\" } })",
      "size = 45 : nat64");

  // Encoding: the size is the number of bytes of the encoded message, the
  // same as didc's encoding of the value (test/test_apis.py)
  mockIC.run_test_text("encode_mail_list", encode_mail_list, did,
                       "encode_mail_list", "(2 : nat64)", "size = 632 : nat64");
  mockIC.run_test_text("encode_mail_get", encode_mail_get, did,
                       "encode_mail_get", "(100 : nat64)",
                       "size = 533 : nat64");
  mockIC.run_test_text("encode_mail_export_chunk", encode_mail_export_chunk,
                       did, "encode_mail_export_chunk", "(100 : nat64)",
                       "size = 146 : nat64");
  mockIC.run_test_text("encode_blob", encode_blob, did, "encode_blob",
                       "(100 : nat64)", "size = 110 : nat64");
  mockIC.run_test_text("encode_text", encode_text, did, "encode_text",
                       "(100 : nat64)", "size = 108 : nat64");
  mockIC.run_test_text("encode_vec_nat64", encode_vec_nat64, did,
                       "encode_vec_nat64", "(10 : nat64)", "size = 90 : nat64");
  mockIC.run_test_text("encode_vec_record10", encode_vec_record10, did,
                       "encode_vec_record10", "(3 : nat64)",
                       "size = 283 : nat64");
  mockIC.run_test_text("encode_record", encode_record, did, "encode_record",
                       "(10 : nat64)", "size = 129 : nat64");
  mockIC.run_test_text("encode_small", encode_small, did, "encode_small",
                       "(7 : nat64)", "size = 55 : nat64");

  // Replying: the value itself is the reply, and last_reply_instructions
  // gives the method and n of the case that made the count. The method shows
  // a count left from another case; the n, a case that records a wrong one
  const auto check_last_reply = [&](const std::string &method,
                                    const std::string &n) {
    mockIC.run_test_text("last_reply_instructions: the method of " + method,
                         last_reply_instructions, did,
                         "last_reply_instructions", "()",
                         "method = \"" + method + "\"");
    mockIC.run_test_text(
        "last_reply_instructions: the n of " + method, last_reply_instructions,
        did, "last_reply_instructions", "()", "n = " + n + " : nat64");
  };
  mockIC.run_test_text("reply_blob", reply_blob, did, "reply_blob",
                       "(100 : nat64)", "blob \"\\07\\26\\45");
  check_last_reply("reply_blob", "100");
  mockIC.run_test_text("reply_text", reply_text, did, "reply_text",
                       "(30 : nat64)", "\"abcdefghijklmnopqrstuvwxyzabcd\"");
  check_last_reply("reply_text", "30");
  mockIC.run_test_text("reply_vec_nat64", reply_vec_nat64, did,
                       "reply_vec_nat64", "(10 : nat64)",
                       "11_400_714_819_323_198_485 : nat64");
  check_last_reply("reply_vec_nat64", "10");
  mockIC.run_test_text("reply_mail_get", reply_mail_get, did, "reply_mail_get",
                       "(70 : nat64)", "raw = blob \"\\07\\26\\45");
  check_last_reply("reply_mail_get", "70");
  mockIC.run_test_text("reply_mail_export_chunk", reply_mail_export_chunk, did,
                       "reply_mail_export_chunk", "(50 : nat64)",
                       "size = 50 : nat64");
  check_last_reply("reply_mail_export_chunk", "50");

  return mockIC.test_summary();
}
