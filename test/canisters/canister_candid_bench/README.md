# canister_candid_bench

Measures how many instructions icpp-candid takes to decode and to encode
Candid, and a whole reply, on wasm, and guards against slowdowns in CI.

Each method replies with a `Result`:

| Field          | Decode methods                                                      | Encode methods                                 |
|----------------|---------------------------------------------------------------------|------------------------------------------------|
| `instructions` | the whole message up to the end of decoding, argument copy included | building the Candid types and serializing them |
| `size`         | the number of payload bytes decoded                                 | the number of bytes of the encoded message     |
| `fnv1a`        | the 64-bit FNV-1a hash of those payload bytes                       | the 64-bit FNV-1a hash of the encoded message  |

The cases follow the email-canister's most common calls, with its own code:

| Case                | What is measured                                          | Sizes                                       |
|---------------------|-----------------------------------------------------------|---------------------------------------------|
| `smtp_request`      | decoding a `SmtpRequest` with `CandidDecoder`             | 20 headers, a body of 1 KB, 100 KB, 1.9 MB  |
| `mail_send`         | decoding a `SendRequest` with the typed API               | no attachments, 1 x 1 MB, 3 x 600 KB        |
| `mail_list`         | encoding a `Page` of 14-field `Summary` records           | 50 and 500 summaries                        |
| `mail_get`          | encoding a `FullMessage`                                  | a raw message of 100 KB and 1.9 MB          |
| `mail_export_chunk` | encoding a chunk, moved into `CandidTypeVecNat8`          | 1.9 MB                                      |

And general ones: `blob`, `text` and `vec nat64` of 1 KB, 100 KB and 1.9 MB
each way, a `vec` of 10-field records with 10, 1,000 and 10,000 elements each
way, records of 10 and 50 fields, and a small `variant` reply.

## Reply cases

A `reply_*` method builds the same value as its `encode_*` twin, and replies
with it through `IC_API::to_wire`, as a canister does. It counts the building,
the serializing and the reply itself. That includes the IC's fee for taking a
reply in: 500 instructions per `ic0.msg_reply_data_append`, plus 50 per byte
(`BYTE_TRANSMISSION_COST_FACTOR` in the IC's
`rs/embedders/src/wasmtime_embedder/linker.rs`, as of 2026-11; the IC may
change it, and the baselines with it).

| Case (1.9 MB)  | encode | reply  |
|----------------|-------:|-------:|
| `blob`, `text` |   8.4M | 108.1M |
| `mail_get`     |  13.0M | 115.1M |

So for a large reply the fee is most of the cost, about 95M of 108M, and the
bytes on the wire matter more than how they are encoded.

A reply cannot carry its own count. The `reply_*` methods are updates, which
keep it, and the test reads it next with the query `last_reply_instructions`.
That returns the method and `n` of the call that made the count, and the test
checks them.

The cases: `blob` and `text` of 1 KB, 100 KB and 1.9 MB, `vec nat64`,
`mail_get` and `mail_export_chunk` of 1.9 MB.

## How the tests check

`test/test_apis.py`, against the deployed canister:

- A decode case sends the bytes of `didc encode`, and checks the hash of what
  the canister decoded.
- An encode case has `didc encode` the same value, and checks that the
  canister's bytes are the same, byte for byte. A reply case checks the
  reply's bytes the same way.
- Every case compares its instructions with `test/baseline.json`, within
  `TOLERANCE` (10%):
  - more than 10% above its baseline fails;
  - more than 10% below it passes, with a warning to update the baseline.

The results of the last run are in `build/bench-results.json`.

After a change that makes a case faster, record the new baseline, as the test
identity the canister was deployed with, and commit it with the change:

Record it on a freshly installed canister, as CI runs it: on a new network, or
after `icp deploy --mode reinstall`. After an upgrade the small cases count
about 80,000 instructions less, and the cases of 100 KB about as many more.

```bash
icp deploy --environment local --yes --identity icpp-pro-testing --mode reinstall
ICPP_CANDID_BENCH_UPDATE=1 pytest --network=local --identity icpp-pro-testing
```

An update still fails, and does not record, a case that got more than 10%
slower. To record a slowdown on purpose, use `ICPP_CANDID_BENCH_UPDATE=force`.

The replica decides what a system call costs, so `icp.yaml` pins the network
launcher. Bump its `version` on purpose, and record the baseline again in the
same change.

The launcher for macOS on ARM charges less for some system calls than the ones
for Linux and Intel macOS, which give the same counts. On macOS ARM the cases
check only what they decode and encode, and the baseline is not recorded there.

Natively, `ic0.performance_counter` counts nanoseconds, so `native/main.cpp`
checks only that each method replies the right size.

The baseline was recorded with icpp-pro 7.2.0 in development (wasi-sdk 25), on
icp-cli-network-launcher v16.1.0-2026-11-20-03-19.
