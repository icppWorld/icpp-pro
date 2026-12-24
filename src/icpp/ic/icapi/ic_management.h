// Typed helpers for the management canister (aaaaa-aa), as coroutines:
//
//   IC_Async my_method_async() {
//     IC_API ic_api(CanisterUpdate{"my_method"}, false);
//     IC_CallResult<std::vector<uint8_t>> r = co_await IC_Management::raw_rand();
//     ...
//   }
//
// Each helper attaches the cycles its call costs (cost_create_canister,
// cost_sign_with_ecdsa, ...). A call that attaches cycles is a
// guaranteed-response call, like in the Rust CDK: the management canister is
// trusted, and a bounded-wait call could lose the cycles on a timeout. The
// others are bounded-wait calls, whose timeout IC_Management::with_timeout
// sets.
//
// Not available in C++17 builds, which have no coroutines.

#pragma once

#if defined(__cpp_impl_coroutine)

#include <optional>
#include <string>
#include <vector>

// docs start: ic_management
// Who may read a canister's logs, snapshots or status
struct IC_Visibility {
  enum class Kind { Controllers, Public, AllowedViewers };
  Kind kind{Kind::Controllers};
  std::vector<std::string> allowed_viewers; // principal texts, AllowedViewers
};

struct IC_EnvironmentVariable {
  std::string name;
  std::string value;
};

// The settings of a canister, for create_canister and update_settings; a
// field left empty is not changed (create_canister: gets the IC's default)
struct IC_CanisterSettings {
  std::optional<std::vector<std::string>> controllers; // principal texts
  std::optional<__uint128_t> compute_allocation;
  std::optional<__uint128_t> memory_allocation;
  std::optional<__uint128_t> freezing_threshold;
  std::optional<__uint128_t> reserved_cycles_limit;
  std::optional<__uint128_t> wasm_memory_limit;
  std::optional<__uint128_t> minimum_incoming_canister_call_cycles;
  std::optional<IC_Visibility> log_visibility;
  std::optional<__uint128_t> log_memory_limit;
  std::optional<IC_Visibility> snapshot_visibility;
  std::optional<IC_Visibility> status_visibility;
  std::optional<__uint128_t> wasm_memory_threshold;
  std::optional<std::vector<IC_EnvironmentVariable>> environment_variables;
};

// The settings of a canister, as canister_status reports them
struct IC_DefiniteCanisterSettings {
  std::vector<std::string> controllers; // principal texts
  __uint128_t compute_allocation{0};
  __uint128_t memory_allocation{0};
  __uint128_t freezing_threshold{0};
  __uint128_t reserved_cycles_limit{0};
  __uint128_t minimum_incoming_canister_call_cycles{0};
  IC_Visibility log_visibility;
  __uint128_t log_memory_limit{0};
  IC_Visibility snapshot_visibility;
  IC_Visibility status_visibility;
  __uint128_t wasm_memory_limit{0};
  __uint128_t wasm_memory_threshold{0};
  std::vector<IC_EnvironmentVariable> environment_variables;
};

// The memory of a canister, in bytes, as canister_status reports it
struct IC_MemoryMetrics {
  __uint128_t wasm_memory_size{0};
  __uint128_t stable_memory_size{0};
  __uint128_t global_memory_size{0};
  __uint128_t wasm_binary_size{0};
  __uint128_t custom_sections_size{0};
  __uint128_t canister_history_size{0};
  __uint128_t wasm_chunk_store_size{0};
  __uint128_t snapshots_size{0};
  __uint128_t log_memory_store_size{0};
};

// The query calls a canister answered, as canister_status reports them
struct IC_QueryStats {
  __uint128_t num_calls_total{0};
  __uint128_t num_instructions_total{0};
  __uint128_t request_payload_bytes_total{0};
  __uint128_t response_payload_bytes_total{0};
};

// The threshold keys, e.g. "key_1" on mainnet, "test_key_1" (mainnet and a
// local network) and "dfx_test_key" (a local network)
struct IC_EcdsaKeyId {
  IC_API::EcdsaCurve curve{IC_API::EcdsaCurve::Secp256k1};
  std::string name;
};
struct IC_SchnorrKeyId {
  IC_API::SchnorrAlgorithm algorithm{IC_API::SchnorrAlgorithm::Ed25519};
  std::string name;
};
struct IC_VetKdKeyId {
  IC_API::VetKdCurve curve{IC_API::VetKdCurve::Bls12_381_G2};
  std::string name;
};

struct IC_PublicKey {
  std::vector<uint8_t> public_key;
  std::vector<uint8_t> chain_code;
};

using IC_Blob = std::vector<uint8_t>;

// The status of a canister, from IC_Management::canister_status. A field the
// IC added recently stays at its default when an older replica leaves it out.
struct IC_CanisterStatus {
  IC_API::CanisterStatus status{IC_API::CanisterStatus::Running};
  __uint128_t cycles{0};
  __uint128_t idle_cycles_burned_per_day{0};
  __uint128_t memory_size{0};
  std::optional<IC_Blob> module_hash; // empty: no code installed
  std::vector<std::string>
      controllers;                   // principal texts, = settings.controllers
  __uint128_t freezing_threshold{0}; // = settings.freezing_threshold
  bool ready_for_migration{false};
  uint64_t version{0}; // the canister version
  IC_DefiniteCanisterSettings settings;
  IC_MemoryMetrics memory_metrics;
  __uint128_t reserved_cycles{0};
  IC_QueryStats query_stats;
};

// How install_code and install_chunked_code install a module: Install into an
// empty canister, Reinstall (the state is cleared), or Upgrade (the state is
// kept), with the upgrade's options
enum class IC_WasmMemoryPersistence { Keep, Replace };
struct IC_InstallMode {
  enum class Kind { Install, Reinstall, Upgrade };
  Kind kind{Kind::Install};
  std::optional<bool> skip_pre_upgrade;                            // Upgrade
  std::optional<IC_WasmMemoryPersistence> wasm_memory_persistence; // Upgrade
};

// Where a change of a canister came from, in its history (canister_info)
struct IC_ChangeOrigin {
  enum class Kind { FromUser, FromCanister };
  Kind kind{Kind::FromUser};
  std::string user_id;                      // FromUser
  std::string canister_id;                  // FromCanister
  std::optional<uint64_t> canister_version; // FromCanister
};

// What a change of a canister was, in its history (canister_info). A new kind
// that the IC adds traps until icpp-pro knows it.
struct IC_ChangeDetails {
  enum class Kind {
    Creation,
    CodeUninstall,
    CodeDeployment,
    LoadSnapshot,
    ControllersChange,
    SettingsChange,
    RenameCanister
  };
  Kind kind{Kind::Creation};
  // Creation, ControllersChange
  std::vector<std::string> controllers;
  // SettingsChange: the controllers, when they changed
  std::optional<std::vector<std::string>> settings_controllers;
  // Creation, SettingsChange
  std::optional<IC_Blob> environment_variables_hash;
  // CodeDeployment
  IC_InstallMode::Kind mode{IC_InstallMode::Kind::Install};
  IC_Blob module_hash;
  // LoadSnapshot
  enum class SnapshotSource { TakenFromCanister, MetadataUpload };
  std::optional<std::string> from_canister_id;
  IC_Blob snapshot_id;
  uint64_t snapshot_canister_version{0};
  uint64_t taken_at_timestamp{0};
  SnapshotSource snapshot_source{SnapshotSource::TakenFromCanister};
  // RenameCanister
  std::string renamed_canister_id;
  uint64_t renamed_total_num_changes{0};
  std::string rename_to_canister_id;
  uint64_t rename_to_version{0};
  uint64_t rename_to_total_num_changes{0};
  std::string requested_by;
};

struct IC_Change {
  uint64_t timestamp_nanos{0};
  uint64_t canister_version{0};
  IC_ChangeOrigin origin;
  IC_ChangeDetails details;
};

// The public information of any canister, from canister_info
struct IC_CanisterInfo {
  uint64_t total_num_changes{0};
  std::vector<IC_Change> recent_changes; // oldest first
  std::optional<IC_Blob> module_hash;    // empty: no code installed
  std::vector<std::string> controllers;  // principal texts
};

// A snapshot of a canister: its wasm module, memories, chunk store and some
// of its state, taken with take_canister_snapshot
struct IC_Snapshot {
  IC_Blob id;
  uint64_t taken_at_timestamp{0}; // nanoseconds since 1970
  uint64_t total_size{0};         // bytes
};

// A wasm global of a snapshot
struct IC_SnapshotGlobal {
  enum class Kind { I32, I64, F32, F64, V128 };
  Kind kind{Kind::I32};
  int32_t i32{0};
  int64_t i64{0};
  float f32{0};
  double f64{0};
  __uint128_t v128{0};
};

struct IC_GlobalTimer {
  bool active{false};
  uint64_t timestamp{0}; // nanoseconds since 1970, when active
};

enum class IC_LowWasmMemoryHookStatus {
  ConditionNotSatisfied,
  Ready,
  Executed
};

// The metadata of a snapshot, from read_canister_snapshot_metadata; also the
// argument of upload_canister_snapshot_metadata, which uses its sizes,
// globals, certified data, global timer and hook status
struct IC_SnapshotMetadata {
  IC_ChangeDetails::SnapshotSource source{
      IC_ChangeDetails::SnapshotSource::TakenFromCanister};
  uint64_t taken_at_timestamp{0};
  uint64_t wasm_module_size{0};
  std::vector<IC_SnapshotGlobal> globals;
  uint64_t wasm_memory_size{0};
  uint64_t stable_memory_size{0};
  std::vector<IC_Blob> wasm_chunk_store; // the hashes of its chunks
  uint64_t canister_version{0};
  IC_Blob certified_data;
  std::optional<IC_GlobalTimer> global_timer;
  std::optional<IC_LowWasmMemoryHookStatus> on_low_wasm_memory_hook_status;
};

// Which part of a snapshot to read or upload: a range of the wasm module, the
// wasm memory or the stable memory (read: offset and size; upload: offset),
// or a chunk of the chunk store (read: hash)
struct IC_SnapshotData {
  enum class Kind { WasmModule, WasmMemory, StableMemory, WasmChunk };
  Kind kind{Kind::WasmModule};
  uint64_t offset{0};
  uint64_t size{0};
  IC_Blob hash;
};

// Which log records fetch_canister_logs returns: those with an index, or a
// timestamp in nanoseconds, from start (inclusive) to end (exclusive)
struct IC_LogFilter {
  enum class Kind { ByIdx, ByTimestampNanos };
  Kind kind{Kind::ByIdx};
  uint64_t start{0};
  uint64_t end{0};
};

// A line in the log of a canister, e.g. from ic0.debug_print or a trap
struct IC_CanisterLogRecord {
  uint64_t idx{0};
  uint64_t timestamp_nanos{0};
  IC_Blob content;
};

// The cycles a canister consumed, by kind, from canister_metrics
struct IC_CyclesConsumed {
  __uint128_t memory{0};
  __uint128_t compute_allocation{0};
  __uint128_t ingress_induction{0};
  __uint128_t instructions{0};
  __uint128_t request_and_response_transmission{0};
  __uint128_t uninstall{0};
  __uint128_t canister_creation{0};
  __uint128_t http_outcalls{0};
  __uint128_t burned_cycles{0};
};
struct IC_CanisterMetrics {
  IC_CyclesConsumed cycles_consumed;
};

// A subnet, from subnet_info
struct IC_SubnetInfo {
  std::string replica_version;
  uint64_t registry_version{0};
};

// The metrics of a subnet, from subnet_metrics (experimental in the IC)
struct IC_SubnetMetrics {
  __uint128_t block_height{0};
  __uint128_t num_canisters{0};
  __uint128_t canister_state_bytes{0};
  __uint128_t consumed_cycles_total{0};
  __uint128_t update_transactions_total{0};
  __uint128_t million_round_instructions_total{0};
};

// The block metrics of the nodes of a subnet, one entry per day, from
// node_metrics_history (experimental in the IC)
struct IC_NodeMetrics {
  std::string node_id;
  uint64_t num_blocks_proposed_total{0};
  uint64_t num_block_failures_total{0};
};
struct IC_NodeMetricsHistoryEntry {
  uint64_t timestamp_nanos{0};
  std::vector<IC_NodeMetrics> node_metrics;
};

// A flexible HTTPS outcall (IC_Management::flexible_http_request): the
// request is sent by total_requests nodes, and the reply is the responses of
// between min_responses and max_responses of them, each passed through the
// transform. is_replicated and pricing_version of request are not used.
struct IC_FlexibleHttpRequest {
  IC_HttpOutcallRequest request;
  std::optional<IC_API::HttpOutcallReplicationCounts> replication;
};

// How much of a resource a node used for a flexible outcall, or whether it
// went over its limit
struct IC_HttpUsage {
  bool reported{false};
  bool exceeded{false};
  __uint128_t used{0};
};

struct IC_HttpNodeDetail {
  std::string node_id;
  IC_HttpUsage raw_response_bytes;
  IC_HttpUsage http_roundtrip_time_ms;
  IC_HttpUsage transform_instructions;
  IC_HttpUsage transformed_response_bytes;
  IC_HttpUsage cycles;
  std::optional<std::string> error_code;
  std::optional<std::string> error_message;
};

// The result of a flexible HTTPS outcall: the responses, or why there are not
// enough of them. An error is a reply, not a reject.
struct IC_FlexibleHttpResult {
  bool ok{false};
  std::vector<IC_HttpOutcallResponse> responses; // ok
  enum class GlobalError {
    None,
    Timeout,
    OutOfCycles,
    ResponsesTooLarge,
    TooManyRejects
  };
  GlobalError global_error{GlobalError::None}; // not ok
  std::vector<IC_HttpNodeDetail> node_details; // not ok
  std::string message;                         // not ok
};

// Calls to the management canister (aaaaa-aa), the IC's system API. Each
// helper encodes the Candid argument, attaches the cycles the call costs, and
// decodes the reply.
class IC_Management {
public:
  // Sets the timeout, in seconds, of the call that a helper below makes:
  //   co_await IC_Management::with_timeout(
  //       10, IC_Management::canister_status(canister_id));
  // Without it, the timeout is 300 s, which is also the IC's maximum. When it
  // expires, the call ends in a SysUnknown reject: its answer is lost, and it
  // may or may not have been carried out. A timeout of 0 is valid and almost
  // always ends that way, which lets you test how your code handles a lost
  // answer. Traps for a helper that attaches cycles: its call has no timeout,
  // so that the cycles can't be lost. For the helpers of IC_Management only.
  template <typename T>
  static IC_Task<IC_CallResult<T>>
  with_timeout(uint32_t seconds, IC_Task<IC_CallResult<T>> call) {
    if (!call.m_h || call.m_h.promise().continuation) {
      IC_API::trap("IC_Management::with_timeout: the call was already awaited");
    }
    call.m_h.promise().call_timeout = seconds;
    return call;
  }

  // 32 random bytes from the IC's random beacon, which no node can predict.
  // Execution is deterministic, so this is a canister's only source of secure
  // randomness.
  static IC_Task<IC_CallResult<IC_Blob>> raw_rand();

  // Seeds the random number generator behind WASI random_get - getentropy,
  // std::random_device, arc4random, and crypto libraries seeded from them -
  // with raw_rand. Until then it starts from a constant seed at every install
  // and upgrade, so its output is predictable: call this before using those
  // for anything secret, e.g. from a zero-delay timer set in canister_init and
  // canister_post_upgrade. Make no secret until it succeeded - keep that flag
  // in the heap, not stable memory, so an upgrade clears it - and make them in
  // update calls. Let nothing made with it leave a query, e.g. a signature
  // with a random nonce: a query discards its changes, so it draws the same
  // bytes as the next update. A loaded canister snapshot restores the heap,
  // generators included: load it while stopped, and upgrade before starting.
  // Seed before anything draws from them: a generator that already drew, such
  // as arc4random's or a crypto library's, may keep the state it derived from
  // the constant seed.
  static IC_Task<IC_CallResult<void>> seed_wasi_random();

  // Creates an empty canister, e.g. one per user, controlled by this
  // canister unless settings say otherwise. It starts with extra_cycles, attached on top of the cost of
  // the creation: a canister needs cycles to allocate memory, so give it some
  // (the IC rejects the creation with an "insufficient cycles" error
  // otherwise).
  static IC_Task<IC_CallResult<CandidTypePrincipal>>
  create_canister(IC_CanisterSettings settings = {},
                  __uint128_t extra_cycles = 0);

  // The status of a canister: running or stopped, its cycles balance and
  // burn rate, its memory, its module hash and its controllers. A canister
  // may read its own status and that of a canister it controls; other
  // canisters only when the target's status_visibility allows it. The IC
  // rejects the call otherwise.
  static IC_Task<IC_CallResult<IC_CanisterStatus>>
  canister_status(CandidTypePrincipal canister_id);

  // Changes the settings of a canister this canister controls. Only the
  // fields that are set change.
  static IC_Task<IC_CallResult<void>>
  update_settings(CandidTypePrincipal canister_id,
                  IC_CanisterSettings settings);

  // Starts, stops and deletes a canister this canister controls. A stop waits
  // for the canister's calls in flight; a canister must be stopped before it
  // is deleted, and its remaining cycles are then lost.
  static IC_Task<IC_CallResult<void>>
  start_canister(CandidTypePrincipal canister_id);
  static IC_Task<IC_CallResult<void>>
  stop_canister(CandidTypePrincipal canister_id);
  static IC_Task<IC_CallResult<void>>
  delete_canister(CandidTypePrincipal canister_id);

  // Moves cycles from this canister to any canister, e.g. a top-up
  static IC_Task<IC_CallResult<void>>
  deposit_cycles(CandidTypePrincipal canister_id, __uint128_t cycles);

  // Installs a wasm module (raw, or gzip-compressed) into a canister this
  // canister controls, with arg as the init or post_upgrade argument (Candid
  // bytes). A module larger than about 2 MiB goes through the chunk store:
  // upload_chunk, then install_chunked_code.
  static IC_Task<IC_CallResult<void>>
  install_code(CandidTypePrincipal canister_id, IC_InstallMode mode,
               IC_Blob wasm_module, IC_Blob arg = {});

  // The chunk store of a canister (at most 1 MiB per chunk): upload_chunk
  // returns the chunk's sha256 hash, stored_chunks lists the hashes.
  static IC_Task<IC_CallResult<IC_Blob>>
  upload_chunk(CandidTypePrincipal canister_id, IC_Blob chunk);
  static IC_Task<IC_CallResult<void>>
  clear_chunk_store(CandidTypePrincipal canister_id);
  static IC_Task<IC_CallResult<std::vector<IC_Blob>>>
  stored_chunks(CandidTypePrincipal canister_id);

  // Installs a module from chunks in the chunk store of store_canister (by
  // default the target itself), in the order of chunk_hashes;
  // wasm_module_hash is the sha256 of the whole module.
  static IC_Task<IC_CallResult<void>>
  install_chunked_code(CandidTypePrincipal target_canister, IC_InstallMode mode,
                       std::vector<IC_Blob> chunk_hashes,
                       IC_Blob wasm_module_hash, IC_Blob arg = {},
                       std::optional<CandidTypePrincipal> store_canister = {});

  // Removes the code and the state of a canister this canister controls.
  static IC_Task<IC_CallResult<void>>
  uninstall_code(CandidTypePrincipal canister_id);

  // The custom section "icp:public <name>" of any canister's module, or
  // "icp:private <name>" of a canister this canister controls.
  static IC_Task<IC_CallResult<IC_Blob>>
  canister_metadata(CandidTypePrincipal canister_id, std::string name);

  // The public information of any canister: its controllers, its module hash
  // and its most recent changes: num_requested_changes of them (at most 20),
  // none when it is not set.
  static IC_Task<IC_CallResult<IC_CanisterInfo>>
  canister_info(CandidTypePrincipal canister_id,
                std::optional<uint64_t> num_requested_changes = {});

  // Snapshots of a canister this canister controls. A snapshot is taken of,
  // and loaded into, a stopped canister. take_canister_snapshot can replace
  // an earlier one, and uninstall the code once the snapshot is taken.
  static IC_Task<IC_CallResult<IC_Snapshot>>
  take_canister_snapshot(CandidTypePrincipal canister_id,
                         std::optional<IC_Blob> replace_snapshot = {},
                         std::optional<bool> uninstall_code = {});
  static IC_Task<IC_CallResult<void>>
  load_canister_snapshot(CandidTypePrincipal canister_id, IC_Blob snapshot_id);
  static IC_Task<IC_CallResult<std::vector<IC_Snapshot>>>
  list_canister_snapshots(CandidTypePrincipal canister_id);
  static IC_Task<IC_CallResult<void>>
  delete_canister_snapshot(CandidTypePrincipal canister_id,
                           IC_Blob snapshot_id);

  // Reading a snapshot, e.g. to download it (with snapshot_visibility, also
  // a snapshot of a canister this canister does not control), and uploading
  // one, e.g. to restore it elsewhere: first the metadata, which gives the
  // new snapshot's id, then the data in chunks.
  static IC_Task<IC_CallResult<IC_SnapshotMetadata>>
  read_canister_snapshot_metadata(CandidTypePrincipal canister_id,
                                  IC_Blob snapshot_id);
  static IC_Task<IC_CallResult<IC_Blob>>
  read_canister_snapshot_data(CandidTypePrincipal canister_id,
                              IC_Blob snapshot_id, IC_SnapshotData kind);
  static IC_Task<IC_CallResult<IC_Blob>> upload_canister_snapshot_metadata(
      CandidTypePrincipal canister_id, IC_SnapshotMetadata metadata,
      std::optional<IC_Blob> replace_snapshot = {});
  static IC_Task<IC_CallResult<void>>
  upload_canister_snapshot_data(CandidTypePrincipal canister_id,
                                IC_Blob snapshot_id, IC_SnapshotData kind,
                                IC_Blob chunk);

  // The log of a canister, oldest first: of a canister this canister
  // controls, or one whose log_visibility allows it. Without a filter, the
  // most recent records that fit in one reply.
  static IC_Task<IC_CallResult<std::vector<IC_CanisterLogRecord>>>
  fetch_canister_logs(CandidTypePrincipal canister_id,
                      std::optional<IC_LogFilter> filter = {});

  // The cycles a canister this canister controls has consumed, by kind
  static IC_Task<IC_CallResult<IC_CanisterMetrics>>
  canister_metrics(CandidTypePrincipal canister_id);

  // A subnet: its replica version and registry version (subnet_info), its
  // metrics (subnet_metrics), and the block metrics of its nodes since a time
  // (node_metrics_history, at most 60 entries). The subnet of this canister
  // is IC_API::get_subnet_self().
  static IC_Task<IC_CallResult<IC_SubnetInfo>>
  subnet_info(CandidTypePrincipal subnet_id);
  static IC_Task<IC_CallResult<IC_SubnetMetrics>>
  subnet_metrics(CandidTypePrincipal subnet_id);
  static IC_Task<IC_CallResult<std::vector<IC_NodeMetricsHistoryEntry>>>
  node_metrics_history(CandidTypePrincipal subnet_id,
                       uint64_t start_at_timestamp_nanos);

  // Threshold ECDSA (secp256k1 or secp256r1): the private key is spread over the nodes of
  // a signing subnet and never exists in one place. The public key gives a
  // Bitcoin or Ethereum address that this canister controls; sign_with_ecdsa
  // signs a 32-byte hash, e.g. of a transaction.
  static IC_Task<IC_CallResult<IC_PublicKey>>
  ecdsa_public_key(IC_EcdsaKeyId key, std::vector<IC_Blob> derivation_path,
                   std::optional<CandidTypePrincipal> canister_id = {});
  static IC_Task<IC_CallResult<IC_Blob>>
  sign_with_ecdsa(IC_Blob message_hash, std::vector<IC_Blob> derivation_path,
                  IC_EcdsaKeyId key);

  // Threshold Schnorr: bip340secp256k1 for Bitcoin Taproot (with an optional
  // bip341_merkle_root_hash), ed25519 for e.g. Solana. Like ECDSA, no private
  // key exists in one place.
  static IC_Task<IC_CallResult<IC_PublicKey>>
  schnorr_public_key(IC_SchnorrKeyId key, std::vector<IC_Blob> derivation_path,
                     std::optional<CandidTypePrincipal> canister_id = {});
  static IC_Task<IC_CallResult<IC_Blob>>
  sign_with_schnorr(IC_Blob message, std::vector<IC_Blob> derivation_path,
                    IC_SchnorrKeyId key,
                    std::optional<IC_Blob> bip341_merkle_root_hash = {});

  // vetKD (vetKeys): derives a secret key for an input, encrypted to the
  // client's transport public key, so no node sees it. For end-to-end
  // encryption, with this canister deciding who gets which key.
  static IC_Task<IC_CallResult<IC_Blob>>
  vetkd_public_key(IC_VetKdKeyId key, IC_Blob context,
                   std::optional<CandidTypePrincipal> canister_id = {});
  static IC_Task<IC_CallResult<IC_Blob>>
  vetkd_derive_key(IC_Blob input, IC_Blob context, IC_Blob transport_public_key,
                   IC_VetKdKeyId key);

  // An HTTPS request to a server on the internet, e.g. a price feed
  static IC_Task<IC_CallResult<IC_HttpOutcallResponse>>
  http_request(IC_HttpOutcallRequest request);

  // An HTTPS request sent by several nodes, whose responses are all
  // returned, e.g. to compare them in the canister. It pays as it goes: the
  // cycles attached are the most it can cost (by default), and what it does
  // not use is refunded.
  static IC_Task<IC_CallResult<IC_FlexibleHttpResult>>
  flexible_http_request(IC_FlexibleHttpRequest request,
                        std::optional<__uint128_t> cycles = {});

  // Only on a local network: creates a canister with amount cycles (by
  // default the network's default), and tops up any canister. The cycles are
  // created, not paid for.
  static IC_Task<IC_CallResult<CandidTypePrincipal>>
  provisional_create_canister_with_cycles(
      std::optional<__uint128_t> amount = {}, IC_CanisterSettings settings = {},
      std::optional<CandidTypePrincipal> specified_id = {});
  static IC_Task<IC_CallResult<void>>
  provisional_top_up_canister(CandidTypePrincipal canister_id,
                              __uint128_t amount);
}; // docs end: ic_management

#endif // __cpp_impl_coroutine
