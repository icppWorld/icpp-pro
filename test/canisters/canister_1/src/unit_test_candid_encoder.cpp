// Unit tests for icpp-candid's CandidEncoder.
//
// The expected bytes are those of didc 0.6.2, `didc encode -t '<types>'`, or
// with `-d <file>` for named types, and of candid's Rust tests (serde.rs).

#include "unit_test_candid_encoder.h"

#include <algorithm>
#include <string>
#include <vector>

#include "candid_bigint.h"
#include "candid_decoder.h"
#include "candid_encoder.h"
#include "candid_deserialize.h"
#include "candid_serialize.h"
#include "candid_text_value.h"
#include "candid_type.h"
#include "candid_type_all_includes.h"
#include "ic_api.h"

namespace {

void check(bool ok, const std::string &what) {
  if (!ok) IC_API::trap("unit_test_candid_encoder: " + what);
}

std::string hex(const std::vector<uint8_t> &b) {
  static const char *digits = "0123456789abcdef";
  std::string s;
  for (uint8_t c : b) {
    s.push_back(digits[c >> 4]);
    s.push_back(digits[c & 15]);
  }
  return s;
}

std::vector<uint8_t> unhex(const std::string &s) {
  std::vector<uint8_t> b;
  for (size_t i = 0; i + 1 < s.size(); i += 2)
    b.push_back(uint8_t(std::stoi(s.substr(i, 2), nullptr, 16)));
  return b;
}

// Encodes the text value at the argument types, compares with the expected
// bytes, and decodes them back to the same values
void check_encode(const std::string &what, const CandidTypeGraph &g,
                  const std::vector<int> &args, const std::string &text,
                  const std::string &expected) {
  std::vector<CandidValue> values, back;
  std::string err;
  check(CandidTextValue::parse(text, g, args, values, err),
        what + ": the value parses: " + err);
  std::vector<uint8_t> out;
  check(CandidEncoder::encode(g, args, values, out, err),
        what + ": encodes: " + err);
  check(hex(out) == expected, what + ": " + hex(out) + " != " + expected);
  check(CandidDecoder::decode(out.data(), out.size(), g, args, back, err),
        what + ": decodes: " + err);
  check(back == values, what + ": round trip");
}

// The value does not fit the type: the encoder says why, and writes nothing
void check_refused(const std::string &what, const CandidTypeGraph &g, int t,
                   const CandidValue &v) {
  std::vector<uint8_t> out{0xaa};
  std::string err;
  check(!CandidEncoder::encode_value(g, t, v, out, err) && !err.empty(),
        what + ": refused");
  check(out.size() == 1, what + ": nothing written");
}

int prim(CandidKind k) { return CandidTypeGraph::prim(k); }

uint32_t h(const char *name) { return CandidTypeGraph::idl_hash(name); }

__attribute__((noinline)) void test_leb128() {
  auto leb = [](const char *dec) {
    CandidBigInt n;
    CandidBigInt::parse(dec, n);
    std::vector<uint8_t> out;
    n.to_leb128(out);
    return hex(out);
  };
  auto sleb = [](const char *dec) {
    CandidBigInt n;
    CandidBigInt::parse(dec, n);
    std::vector<uint8_t> out;
    n.to_sleb128(out);
    return hex(out);
  };
  check(leb("0") == "00", "leb 0");
  check(leb("127") == "7f", "leb 127");
  check(leb("128") == "8001", "leb 128");
  check(leb("624485") == "e58e26", "leb 624485");
  check(leb("4294967296") == "8080808010", "leb 2^32");
  check(sleb("0") == "00", "sleb 0");
  check(sleb("-1") == "7f", "sleb -1");
  check(sleb("63") == "3f", "sleb 63");
  check(sleb("64") == "c000", "sleb 64");
  check(sleb("-64") == "40", "sleb -64");
  check(sleb("-65") == "bf7f", "sleb -65");
  check(sleb("-123456") == "c0bb78", "sleb -123456");
  check(sleb("-4294967296") == "8080808070", "sleb -2^32");
  {
    CandidBigInt n;
    CandidBigInt::parse("-1", n);
    std::vector<uint8_t> out;
    check(!n.to_leb128(out) && out.empty(), "leb of a negative is refused");
  }

  // Large values: the groups read back to the same number
  for (const char *dec : {"340282366920938463463374607431768211456",
                          "-340282366920938463463374607431768211457",
                          "123456789012345678901234567890123456789012345",
                          "-9223372036854775808", "18446744073709551615"}) {
    CandidBigInt n;
    CandidBigInt::parse(dec, n);
    std::vector<uint8_t> out;
    n.to_sleb128(out);
    std::vector<uint8_t> groups;
    for (uint8_t b : out)
      groups.push_back(b & 0x7f);
    check(CandidBigInt::from_sleb_groups(groups) == n,
          std::string("sleb round trip ") + dec);
    if (!n.is_negative()) {
      out.clear();
      n.to_leb128(out);
      groups.clear();
      for (uint8_t b : out)
        groups.push_back(b & 0x7f);
      check(CandidBigInt::from_leb_groups(groups) == n,
            std::string("leb round trip ") + dec);
    }
  }
}

// type List = record { head : int; tail : opt List }
int make_list(CandidTypeGraph &g) {
  int list = g.reserve();
  int tail = g.opt(list);
  CandidGraphNode n;
  n.kind = CandidKind::Record;
  n.fields = {{h("head"), prim(CandidKind::Int)}, {h("tail"), tail}};
  if (n.fields[0].id > n.fields[1].id) std::swap(n.fields[0], n.fields[1]);
  g.define(list, n);
  return list;
}

// A recursive record with a field in its rest, at every level:
// type L = record { head : nat8; tail : opt L; z : null }
// Each level is decoded before the one around it, so the outer levels start
// before any rest of their type is stored, and make their own: every level
// must still get its rest.
__attribute__((noinline)) void test_recursive_rest() {
  CandidTypeGraph g;
  int l = g.reserve();
  CandidGraphNode n;
  n.kind = CandidKind::Record;
  n.fields = {{h("head"), prim(CandidKind::Nat8)},
              {h("tail"), g.opt(l)},
              {h("z"), prim(CandidKind::Null)}};
  std::sort(n.fields.begin(), n.fields.end(),
            [](const CandidGraphField &a, const CandidGraphField &b) {
              return a.id < b.id;
            });
  g.define(l, n);
  std::vector<CandidValue> values, back;
  std::string err;
  check(CandidTextValue::parse(
            "(record {head=1; z=null; tail=opt record {head=2; z=null; "
            "tail=opt record {head=3; z=null; tail=null}}})",
            g, {l}, values, err),
        "recursive rest: the value parses: " + err);
  std::vector<uint8_t> out;
  check(CandidEncoder::encode(g, {l}, values, out, err),
        "recursive rest: encodes: " + err);
  check(CandidDecoder::decode(out.data(), out.size(), g, {l}, back, err),
        "recursive rest: decodes: " + err);
  check(back == values, "recursive rest: round trip");
  const CandidValue *level = back.empty() ? nullptr : &back[0];
  for (uint64_t head = 1; head <= 3; ++head) {
    check(level && level->rest && level->field(h("z")) &&
              level->field(h("head")) && level->field(h("head"))->u == head,
          "recursive rest: level " + std::to_string(head));
    if (!level) break;
    const CandidValue *tail = level->field(h("tail"));
    level = tail && !tail->items.empty() ? &tail->items[0] : nullptr;
  }
  check(!level, "recursive rest: three levels");
}

__attribute__((noinline)) void test_recursive() {
  test_recursive_rest();
  {
    CandidTypeGraph g;
    int list = make_list(g);
    check_encode("List", g, {list},
                 "(record {head=42; tail=opt record{head=43; tail=null}})",
                 "4449444c026c02a0d2aca8047c90eddae704016e0001002a012b00");
    // An inline opt List is the same type as the field's opt List
    check_encode("(List, opt List)", g, {list, g.opt(list)},
                 "(record {head=42; tail=null}, null)",
                 "4449444c026c02a0d2aca8047c90eddae704016e000200012a0000");
  }
  {
    // type List = opt record { head : int; tail : List }
    CandidTypeGraph g;
    int list = g.reserve();
    int rec = g.record({{h("head"), prim(CandidKind::Int)}, {h("tail"), list}});
    CandidGraphNode n;
    n.kind = CandidKind::Opt;
    n.inner = rec;
    g.define(list, n);
    check_encode("opt List", g, {list},
                 "(opt record{head=1; tail=opt record{head=2; tail=null}})",
                 "4449444c026e016c02a0d2aca8047c90eddae7040001000101010200");

    // Nesting is limited as in the decoder: 2 levels per element
    auto list_of = [](int n) {
      std::string s = "null";
      for (int i = n; i > 0; --i)
        s = "opt record{head=" + std::to_string(i) + "; tail=" + s + "}";
      return "(" + s + ")";
    };
    std::vector<CandidValue> values;
    std::vector<uint8_t> out;
    std::string err;
    check(CandidTextValue::parse(list_of(63), g, {list}, values, err) &&
              CandidEncoder::encode(g, {list}, values, out, err),
          "a List of 63 elements encodes: " + err);
    std::vector<CandidValue> back;
    check(CandidDecoder::decode(out.data(), out.size(), g, {list}, back, err) &&
              back == values,
          "a List of 63 elements decodes: " + err);
    // One more element, in front: opt record {head=0; tail=<the 63>}
    // (head hashes below tail, so it is the first field)
    CandidValue head, elem, opt;
    head.kind = CandidKind::Int;
    elem.kind = CandidKind::Record;
    elem.ids = {h("head"), h("tail")};
    elem.items = {head, values[0]};
    opt.kind = CandidKind::Opt;
    opt.items = {elem};
    out.clear();
    err.clear();
    check(!CandidEncoder::encode(g, {list}, {opt}, out, err) &&
              err.find("nest") != std::string::npos,
          "a List of 64 elements nests too deep: " + err);
  }
  {
    // Rust's test_equivalent_types: each struct is a named type
    //   type A = record { typeb: opt B };
    //   type B = record { typea: opt A };
    //   RootType = record { typeas: vec A }
    CandidTypeGraph g;
    int root = g.reserve(), a = g.reserve(), b = g.reserve();
    int vec_a = g.vec(a), opt_b = g.opt(b), opt_a = g.opt(a);
    CandidGraphNode n;
    n.kind = CandidKind::Record;
    n.fields = {{h("typeas"), vec_a}};
    g.define(root, n);
    n.fields = {{h("typeb"), opt_b}};
    g.define(a, n);
    n.fields = {{h("typea"), opt_a}};
    g.define(b, n);
    check_encode("RootType", g, {root}, "(record {typeas = vec {}})",
                 "4449444c066c01acd4dbb905016d026c01e8e0add601036e046c01e7e0add"
                 "601056e02010000");
    check_encode("TypeB", g, {b}, "(record {typea = null})",
                 "4449444c046c01e7e0add601016e026c01e8e0add601036e00010000");
  }
  {
    // A recursive type read from the wire has no named nodes: the cycle is
    // broken where it returns, and the table comes out as it went in
    const std::string m =
        "4449444c026c02a0d2aca8047c90eddae704016e0001002a012b00";
    std::vector<uint8_t> bytes = unhex(m);
    CandidTypeGraph w;
    std::vector<int> args;
    std::string err;
    check(CandidDecoder::read_types(bytes.data(), bytes.size(), w, args, err),
          "read the List header: " + err);
    std::vector<uint8_t> out;
    check(CandidEncoder::encode_header(w, args, out, err), "re-encode: " + err);
    check(hex(out) == m.substr(0, 2 * out.size()),
          "a wire List header re-encodes as it was: " + hex(out));
  }
  {
    // func () -> (R), R = record { 0 : R }: a record that can only contain
    // itself is read as empty, and written as empty, with no entry of its own
    // (test/fuzz/regressions/decoder-func-returns-empty-record)
    std::vector<uint8_t> bytes =
        unhex("4449444c026a000101006c0100010100010100016d");
    CandidTypeGraph w;
    std::vector<int> args;
    std::vector<CandidValue> vs;
    std::string err;
    check(
        CandidDecoder::read_types(bytes.data(), bytes.size(), w, args, err) &&
            CandidDecoder::decode(bytes.data(), bytes.size(), w, args, vs, err),
        "decode a func that returns an empty record: " + err);
    std::vector<uint8_t> out;
    check(CandidEncoder::encode(w, args, vs, out, err) &&
              hex(out) == "4449444c016a00016f000100010100016d",
          "and encode it, with empty for the record: " + hex(out) + " " + err);
  }
}

__attribute__((noinline)) void test_tables() {
  {
    CandidTypeGraph g;
    auto rec_a = [&] { return g.record({{h("a"), prim(CandidKind::Int)}}); };
    check_encode("equal inline types share an entry", g,
                 {rec_a(), rec_a(), g.opt(rec_a())},
                 "(record{a=1}, record{a=2}, null)",
                 "4449444c026c01617c6e0003000001010200");
  }
  {
    CandidTypeGraph g;
    int inner = g.record({{h("a"), prim(CandidKind::Int)}});
    int rec =
        g.record({{h("a"), prim(CandidKind::Int)}, {h("b"), g.vec(inner)}});
    check_encode("an entry is numbered before its children", g, {g.vec(rec)},
                 "(vec {record{a=1; b=vec{record{a=2}}}})",
                 "4449444c046d016c02617c62026d036c01617c010001010102");
  }
  {
    CandidTypeGraph g;
    int r = g.record({{h("a"), prim(CandidKind::Nat)}});
    int f = g.func({r}, {g.record({{h("a"), prim(CandidKind::Nat)}})}, {1});
    check_encode("func", g, {f}, "(func \"aaaaa-aa\".\"m\")",
                 "4449444c026a0101010101016c01617d0100010100016d");
  }
  {
    CandidTypeGraph g;
    int fa = g.func({prim(CandidKind::Text)}, {prim(CandidKind::Nat)}, {1});
    int fb = g.func({prim(CandidKind::Nat)}, {}, {});
    int s = g.service({{"b", fb}, {"a", fa}});
    int v = g.variant(
        {{h("x"), prim(CandidKind::Null)}, {h("y"), prim(CandidKind::Text)}});
    check_encode(
        "service, vec int8, variant, int, nat", g,
        {s, g.vec(prim(CandidKind::Int8)), v, prim(CandidKind::Int),
         prim(CandidKind::Nat)},
        "(service \"aaaaa-aa\", vec {1;-2}, variant {y=\"h\xc3\xa9\"}, "
        "-123456, 624485)",
        "4449444c0569020161010162026a0171017d01016a017d00006d776b0278"
        "7f7971050003047c7d01000201fe010368c3a9c0bb78e58e26");
  }
  {
    CandidTypeGraph g;
    int rec = g.record(
        {{0, g.opt(prim(CandidKind::Int))}, {1, prim(CandidKind::Text)}});
    check_encode("vec null, reserved, floats, principal, tuple", g,
                 {g.vec(prim(CandidKind::Null)), prim(CandidKind::Reserved),
                  prim(CandidKind::Float32), prim(CandidKind::Float64),
                  prim(CandidKind::Principal), rec},
                 "(vec {null;null}, null, 1.5, -2.25, principal \"2vxsx-fae\", "
                 "record {opt 7; \"x\"})",
                 "4449444c036d7f6c02000201716e7c06007073726801020000c03f000000"
                 "00000002c001010401070178");
  }
  {
    // Two recursive types, linked by cycles through unnamed nodes only (built
    // with add): each cycle gets a name, and the table is didc's, of
    // type A = record {0 : V; 1 : W}; V = variant {0 : V; 1 : O};
    // O = opt A; W = vec O; and B the same, with a case 2 : nat in V
    CandidTypeGraph g;
    auto gadget = [&](bool extra) {
      int base = int(g.size());
      CandidGraphNode r, v, o, w;
      r.kind = CandidKind::Record;
      r.fields = {{0, base + 1}, {1, base + 3}};
      v.kind = CandidKind::Variant;
      v.fields = {{0, base + 1}, {1, base + 2}};
      if (extra) v.fields.push_back({2, prim(CandidKind::Nat)});
      o.kind = CandidKind::Opt;
      o.inner = base;
      w.kind = CandidKind::Vec;
      w.inner = base + 2;
      g.add(r);
      g.add(v);
      g.add(o);
      g.add(w);
      return base;
    };
    int a = gadget(false);
    int b = gadget(true);
    check_encode("linked cycles through unnamed nodes", g, {a, b},
                 "(record {0 = variant {1 = null}; 1 = vec {}}, "
                 "record {0 = variant {2 = 7}; 1 = vec {}})",
                 "4449444c086c02000101036b02000101026e006d026c02000501076b0300"
                 "050106027d6e046d06020004010000020700");
  }
  {
    // A vec of any vec class in an opt keeps its type: opt vec blob
    std::vector<std::vector<uint8_t>> blobs{{1, 2}, {}};
    CandidArgs A;
    A.append(CandidTypeOptVec{CandidTypeVecBlob{blobs}});
    check(CandidSerialize(A).as_hex_string() ==
              "4449444c036e016d026d7b0100010202010200",
          "opt vec blob");
  }
}

__attribute__((noinline)) void test_value_checks() {
  CandidTypeGraph g;
  auto value = [](CandidKind k) {
    CandidValue v;
    v.kind = k;
    return v;
  };

  CandidValue v = value(CandidKind::Nat);
  CandidBigInt::parse("-1", v.n);
  check_refused("a negative nat", g, prim(CandidKind::Nat), v);

  v = value(CandidKind::Nat8);
  v.u = 256;
  check_refused("nat8 256", g, prim(CandidKind::Nat8), v);
  v = value(CandidKind::Int16);
  v.i = -32769;
  check_refused("int16 -32769", g, prim(CandidKind::Int16), v);

  v = value(CandidKind::Text);
  v.text = "\xff";
  check_refused("text that is not UTF-8", g, prim(CandidKind::Text), v);

  v = value(CandidKind::Principal);
  v.bytes.assign(30, 1);
  check_refused("a principal of 30 bytes", g, prim(CandidKind::Principal), v);

  check_refused("a value of type empty", g, prim(CandidKind::Empty),
                value(CandidKind::Empty));
  check_refused("a bool at nat", g, prim(CandidKind::Nat),
                value(CandidKind::Bool));

  int opt_nat = g.opt(prim(CandidKind::Nat));
  v = value(CandidKind::Opt);
  v.items.assign(2, value(CandidKind::Nat));
  check_refused("an opt of two values", g, opt_nat, v);

  int vec_nat16 = g.vec(prim(CandidKind::Nat16));
  v = value(CandidKind::Vec);
  v.packed = true;
  v.elem_kind = CandidKind::Nat8;
  v.bytes = {1, 2};
  check_refused("packed nat8 at vec nat16", g, vec_nat16, v);
  v.elem_kind = CandidKind::Nat16;
  v.bytes = {1, 2, 3};
  check_refused("packed nat16 of 3 bytes", g, vec_nat16, v);
  int vec_bool = g.vec(prim(CandidKind::Bool));
  v.elem_kind = CandidKind::Bool;
  v.bytes = {2};
  check_refused("packed bool 2", g, vec_bool, v);

  v = value(CandidKind::Vec);
  v.repeat = 3;
  v.items = {};
  check_refused("a repeat without its element", g, g.vec(prim(CandidKind::Nat)),
                v);

  int rec = g.record({{1, prim(CandidKind::Nat)}, {2, prim(CandidKind::Nat)}});
  v = value(CandidKind::Record);
  v.ids = {1};
  v.items = {value(CandidKind::Nat)};
  check_refused("a record without a field", g, rec, v);
  v.ids = {1, 3};
  v.items = {value(CandidKind::Nat), value(CandidKind::Nat)};
  check_refused("a record with another field", g, rec, v);
  v.ids = {1, 2};
  v.items[1].absent = true;
  check_refused("an absent field of type nat", g, rec, v);

  int var = g.variant({{1, prim(CandidKind::Null)}});
  v = value(CandidKind::Variant);
  v.ids = {2};
  v.items = {value(CandidKind::Null)};
  check_refused("a variant case the type lacks", g, var, v);

  // An absent field at an opt is written as null; reserved takes any value
  int rec2 = g.record({{1, opt_nat}, {2, prim(CandidKind::Reserved)}});
  v = value(CandidKind::Record);
  v.ids = {1, 2};
  v.items = {value(CandidKind::Opt), value(CandidKind::Text)};
  v.items[0].absent = true;
  std::vector<uint8_t> out;
  std::string err;
  check(CandidEncoder::encode_value(g, rec2, v, out, err) && hex(out) == "00",
        "an absent opt field is null, reserved takes any value: " + err);

  // A repeat of a zero-width element: the length, no bytes
  int vec_null = g.vec(prim(CandidKind::Null));
  v = value(CandidKind::Vec);
  v.repeat = 1000000;
  v.items = {value(CandidKind::Null)};
  out.clear();
  check(CandidEncoder::encode_value(g, vec_null, v, out, err) &&
            hex(out) == "c0843d",
        "vec null of 1e6, repeated: " + err);
  v.repeat = 1000001;
  check_refused("vec null of 1e6 + 1, over the decoder's budget", g, vec_null,
                v);

  // A repeat of an element that takes bytes: the decoder makes one for
  // `vec null` read at `vec opt nat`. Each element is written; each counts
  // against the budget, as the decoder counts it
  int vec_opt_nat = g.vec(opt_nat);
  v.repeat = 3;
  v.items = {value(CandidKind::Opt)};
  out.clear();
  check(CandidEncoder::encode_value(g, vec_opt_nat, v, out, err) &&
            hex(out) == "03000000",
        "vec opt nat of 3 nulls, repeated: " + err);
  {
    const std::string wire =
        "4449444c016d7f010003"; // (vec { null; null; null })
    std::vector<uint8_t> msg;
    for (size_t k = 0; k < wire.size(); k += 2)
      msg.push_back(uint8_t(std::stoul(wire.substr(k, 2), nullptr, 16)));
    std::vector<CandidValue> vs;
    check(CandidDecoder::decode(msg.data(), msg.size(), g, {vec_opt_nat}, vs,
                                err) &&
              vs[0].repeat == 3,
          "vec null read at vec opt nat is a repeat: " + err);
    out.clear();
    check(CandidEncoder::encode(g, {vec_opt_nat}, vs, out, err) &&
              hex(out) == "4449444c026d016e7d010003000000",
          "and encodes again: " + err);
  }
  v.repeat = 1000001;
  check_refused("vec opt nat of 1e6 + 1 repeated, over the budget", g,
                vec_opt_nat, v);

  // Nested repeats count their product, as the decoder does
  int vec_vec_null = g.vec(vec_null);
  CandidValue inner = value(CandidKind::Vec);
  inner.repeat = 1000;
  inner.items = {value(CandidKind::Null)};
  v = value(CandidKind::Vec);
  v.repeat = 1000;
  v.items = {inner};
  out.clear();
  check(CandidEncoder::encode_value(g, vec_vec_null, v, out, err),
        "1000 x 1000 nulls, repeated: " + err);
  v.repeat = 1001;
  check_refused("1001 x 1000 nulls, repeated, over the budget", g, vec_vec_null,
                v);

  // 14 bytes on the wire: a vec of 1e6 empty records. Read at a record of
  // 2 opt nat fields, each element takes 2 bytes to send: refused, so what
  // icpp decodes cannot make it send more than the budget. Only 2 fields,
  // because the decoder visits every field of every element, and 100 fields
  // use up the 5B instructions of this query
  {
    std::vector<uint8_t> wire = {'D',  'I', 'D', 'L', 2,    0x6c, 0,
                                 0x6d, 0,   1,   1,   0xc0, 0x84, 0x3d};
    int opt_nat = g.opt(prim(CandidKind::Nat));
    std::vector<CandidGraphField> fields;
    for (uint32_t i = 0; i < 2; ++i)
      fields.push_back({i, opt_nat});
    int vec_rec = g.vec(g.record(fields));
    std::vector<CandidValue> vs;
    check(
        CandidDecoder::decode(wire.data(), wire.size(), g, {vec_rec}, vs, err),
        "1e6 empty records decode: " + err);
    check_refused("1e6 records of 2 nulls, repeated, over the budget", g,
                  vec_rec, vs[0]);
  }

  // The argument count must match the values
  std::vector<CandidValue> none;
  out.clear();
  check(!CandidEncoder::encode(g, {prim(CandidKind::Nat)}, none, out, err),
        "one type and no values is refused");
}

// type List = opt record { head : int; tail : List }
int make_opt_list(CandidTypeGraph &g) {
  int list = g.reserve();
  int rec = g.record({{h("head"), prim(CandidKind::Int)}, {h("tail"), list}});
  CandidGraphNode n;
  n.kind = CandidKind::Opt;
  n.inner = rec;
  g.define(list, n);
  return list;
}

CandidValue value_of(const CandidTypeGraph &g, int t, const std::string &text) {
  std::vector<CandidValue> v;
  std::string err;
  check(CandidTextValue::parse("(" + text + ")", g, {t}, v, err),
        "parse " + text + ": " + err);
  return v[0];
}

// The typed API with a recursive type: CandidTypeValue. Bytes of didc 0.6.2,
// `didc encode -d list.did`, with list.did the type List above
__attribute__((noinline)) void test_candid_type_value() {
  CandidTypeGraph g;
  int list = make_opt_list(g);
  const std::string one = "opt record {head = 1; tail = null}";
  auto hex_of = [](const CandidArgs &A) {
    return CandidSerialize(A).as_hex_string();
  };
  {
    CandidArgs A;
    A.append(CandidTypeValue{g, list,
                             value_of(g, list,
                                      "opt record {head = 1; tail = opt record "
                                      "{head = 2; tail = null}}")});
    check(hex_of(A) ==
              "4449444c026e016c02a0d2aca8047c90eddae7040001000101010200",
          "CandidTypeValue: an argument");
  }
  {
    // Two values of one type: one type table entry
    CandidArgs A;
    A.append(CandidTypeValue{g, list, value_of(g, list, "null")});
    A.append(CandidTypeValue{g, list,
                             value_of(g, list,
                                      "opt record {head = 2; tail = "
                                      "null}")});
    check(hex_of(A) ==
              "4449444c026e016c02a0d2aca8047c90eddae7040002000000010200",
          "CandidTypeValue: two arguments of one type");
  }
  {
    CandidTypeRecord r;
    r.append("l", CandidTypeValue{g, list, value_of(g, list, one)});
    r.append("n", CandidTypeNat{__uint128_t(7)});
    CandidArgs A;
    A.append(r);
    check(hex_of(A) ==
              "4449444c036c026c016e7d6e026c02a0d2aca8047c90eddae7040101000101"
              "0007",
          "CandidTypeValue: a record field");
  }
  {
    CandidArgs A;
    A.append(
        CandidTypeVecOf{CandidTypeValue{g, list},
                        {CandidTypeValue{g, list, value_of(g, list, one)},
                         CandidTypeValue{g, list, value_of(g, list, "null")}}});
    check(hex_of(A) ==
              "4449444c036d016e026c02a0d2aca8047c90eddae7040101000201010000",
          "CandidTypeValue: the elements of a vec");
  }
  {
    CandidArgs A;
    A.append(CandidTypeOptOf{CandidTypeValue{g, list},
                             CandidTypeValue{g, list, value_of(g, list, one)}});
    check(hex_of(A) ==
              "4449444c036e016e026c02a0d2aca8047c90eddae70401010001010100",
          "CandidTypeValue: in an opt");
  }
  {
    // Decoding: the value goes where the pointer points
    CandidValue v;
    CandidArgs A;
    A.append(CandidTypeValue{g, list, &v});
    CandidDeserialize(
        std::string("4449444c026e016c02a0d2aca8047c90eddae7040001000101010200"),
        A);
    check(v == value_of(g, list,
                        "opt record {head = 1; tail = opt record {head = 2; "
                        "tail = null}}"),
          "CandidTypeValue: decoded");
  }
  {
    // Only a type: no value to send
    CandidTypeValue t{g, list};
    check(!t.has_M(), "CandidTypeValue: a type only has no value");
    CandidTypeRecord r;
    r.append("l", t);
    check(!r.has_M(), "CandidTypeValue: nor has a record that holds it");
  }
}

// A record's decoded value has room only for the fields that take bytes: the
// fields that are null on the wire go in the shared rest, not in each value
void test_record_room() {
  // On the wire: vec record {0, 1, 2: nat8; 3: null; ...; 20: null}
  CandidTypeGraph wire;
  std::vector<CandidGraphField> wire_fields, expected_fields;
  CandidTypeGraph g;
  std::string element = "record { 0 = 7";
  for (uint32_t id = 0; id <= 20; ++id) {
    wire_fields.push_back(
        {id, prim(id < 3 ? CandidKind::Nat8 : CandidKind::Null)});
    if (id > 0)
      element += "; " + std::to_string(id) + (id < 3 ? " = 8" : " = null");
  }
  element += " }";
  int wire_t = wire.vec(wire.record(wire_fields));
  // Expected: vec record {0, 1, 2: nat8; 3: opt nat8; ...; 20: opt nat8}
  for (uint32_t id = 0; id <= 20; ++id)
    expected_fields.push_back(
        {id, id < 3 ? prim(CandidKind::Nat8) : g.opt(prim(CandidKind::Nat8))});
  int expected_t = g.vec(g.record(expected_fields));

  std::vector<CandidValue> values, back;
  std::string err;
  check(CandidTextValue::parse("(vec { " + element + "; " + element + " })",
                               wire, {wire_t}, values, err),
        "record room: the value parses: " + err);
  std::vector<uint8_t> out;
  check(CandidEncoder::encode(wire, {wire_t}, values, out, err),
        "record room: encodes: " + err);
  check(
      CandidDecoder::decode(out.data(), out.size(), g, {expected_t}, back, err),
      "record room: decodes: " + err);
  check(back.size() == 1 && back[0].vec_size() == 2,
        "record room: two elements");
  for (size_t i = 0; i < 2; ++i) {
    const CandidValue &r = back[0].at(i);
    // Room for the 3 nat8, not for the 18 null fields
    check(r.items.capacity() == 3 && r.ids.capacity() == 3 &&
              r.field_count() == 21 && r.field(0) && r.field(0)->u == 7 &&
              r.field(2) && r.field(2)->u == 8 && r.field(20),
          "record room: element " + std::to_string(i));
  }

  // A record wider than the room reserved up front decodes all its fields
  CandidTypeGraph wide;
  std::vector<CandidGraphField> wide_fields;
  std::string wide_text = "(record {";
  for (uint32_t id = 0; id < 100; ++id) {
    wide_fields.push_back({id, prim(CandidKind::Nat8)});
    wide_text +=
        (id ? "; " : " ") + std::to_string(id) + " = " + std::to_string(id);
  }
  wide_text += " })";
  int wide_t = wide.record(wide_fields);
  std::vector<CandidValue> wide_values, wide_back;
  check(CandidTextValue::parse(wide_text, wide, {wide_t}, wide_values, err),
        "wide record: the value parses: " + err);
  out.clear();
  check(CandidEncoder::encode(wide, {wide_t}, wide_values, out, err),
        "wide record: encodes: " + err);
  check(CandidDecoder::decode(out.data(), out.size(), wide, {wide_t}, wide_back,
                              err),
        "wide record: decodes: " + err);
  check(wide_back == wide_values && wide_back[0].field_count() == 100 &&
            wide_back[0].field(99) && wide_back[0].field(99)->u == 99,
        "wide record: all 100 fields");
}

// CandidSerialize writes each value's encoding straight into the message
// (append_M_to), where the value has not built it yet. The message must be what
// the independent CandidEncoder writes, and get_M() must still give each value
// afterwards, also of a value an opt vec holds by a copy of its base
void test_encode_in_place() {
  CandidTypeGraph g;
  int t_text = prim(CandidKind::Text);
  int t_bytes = g.vec(prim(CandidKind::Nat8));
  int t_blobs = g.vec(t_bytes);
  int t_record = g.record({{h("a"), t_text}, {h("b"), t_bytes}});
  int t_variant = g.variant({{h("ok"), t_record}});
  int t_rows = g.vec(g.record({{h("a"), t_text}}));
  int t_opt_blobs = g.opt(t_blobs);
  std::vector<int> types{t_text,    t_bytes, t_blobs,    t_record,
                         t_variant, t_rows,  t_opt_blobs};

  auto record = [](std::string a, std::vector<uint8_t> b) {
    CandidTypeRecord r;
    r.append("a", CandidTypeText{std::move(a)});
    r.append("b", CandidTypeVecNat8{std::move(b)});
    return r;
  };
  auto row = [](std::string a) {
    CandidTypeRecord r;
    r.append("a", CandidTypeText{std::move(a)});
    return r;
  };
  std::vector<CandidType> args{
      CandidTypeText{std::string("h\xc3\xa9llo")},
      CandidTypeVecNat8{std::vector<uint8_t>{1, 2}},
      CandidTypeVecBlob{std::vector<std::vector<uint8_t>>{{3}, {}}},
      record("a", {4}),
      CandidTypeVariant{"ok", record("b", {})},
      CandidTypeVecOf{row(""), {row("x"), row("y")}},
      CandidTypeOptVec{
          CandidTypeVecBlob{std::vector<std::vector<uint8_t>>{{5}}}}};
  CandidArgs A;
  for (const CandidType &arg : args)
    A.append(arg);

  std::vector<CandidValue> values;
  std::string err;
  check(CandidTextValue::parse(
            "(\"h\xc3\xa9llo\", vec {1; 2}, vec {vec {3}; vec {}}, "
            "record {a = \"a\"; b = vec {4}}, "
            "variant {ok = record {a = \"b\"; b = vec {}}}, "
            "vec {record {a = \"x\"}; record {a = \"y\"}}, "
            "opt vec {vec {5}})",
            g, types, values, err),
        "encode in place: the value parses: " + err);
  std::vector<uint8_t> expected, header;
  check(CandidEncoder::encode(g, types, values, expected, err),
        "encode in place: CandidEncoder encodes: " + err);
  check(CandidEncoder::encode_header(g, types, header, err),
        "encode in place: the header encodes: " + err);

  CandidSerialize S(A);
  check(S.get_B().vec_uint8_t() == expected,
        "encode in place: CandidSerialize writes what CandidEncoder writes");

  VecBytes values_M;
  for (const auto &p_arg : A.m_args_ptrs)
    values_M.append(p_arg->get_M());
  check(values_M.vec_uint8_t() ==
            std::vector<uint8_t>(expected.begin() + header.size(),
                                 expected.end()),
        "encode in place: get_M() gives each value after the message");

  // An opt vec made from a base reference to a value encoded lazily: its
  // copy of the base must hold the encoding, also from this constructor
  CandidTypeVecNat8 bytes{std::vector<uint8_t>{6, 7}};
  CandidTypeOptVec opt(static_cast<const CandidTypeRoot &>(bytes));
  VecBytes opt_M;
  opt_M.append_bytes(std::vector<uint8_t>{1, 2, 6, 7}.data(), 4);
  check(opt.get_M().vec_uint8_t() == opt_M.vec_uint8_t(),
        "encode in place: an opt vec from a base reference");

  // A value nested in a record that has none, written in place: append_M_to
  // says so, as has_M() does, and CandidSerialize traps on it
  CandidTypeRecord missing;
  missing.append("a", CandidTypeText{std::string("x")});
  missing.append("b", CandidTypeValue{g, t_text});
  VecBytes out;
  check(!missing.append_M_to(out) && !missing.has_M(),
        "encode in place: a missing nested value is reported");

  // A vec of records without rows: empty columns encode as an empty vec, and a
  // column without a value is reported, as before
  CandidTypeRecord empty_columns;
  empty_columns.append("a", CandidTypeVecText{std::vector<std::string>{}});
  CandidTypeVecRecord no_rows{empty_columns};
  check(no_rows.has_M() &&
            no_rows.get_M().vec_uint8_t() == std::vector<uint8_t>{0},
        "encode in place: a vec of records without rows");
  CandidTypeRecord missing_column;
  missing_column.append("a", CandidTypeValue{g, g.vec(t_text)});
  CandidTypeVecRecord no_value{missing_column};
  check(!no_value.has_M(),
        "encode in place: a vec of records with a column without a value");
  CandidTypeRecord rows_missing_column;
  rows_missing_column.append(
      "a", CandidTypeVecText{std::vector<std::string>{"x", "y"}});
  rows_missing_column.append("b", CandidTypeValue{g, g.vec(t_text)});
  CandidTypeVecRecord rows_no_value{rows_missing_column};
  check(!rows_no_value.has_M(),
        "encode in place: rows with a column without a value");
}

// The UTF-8 check as it was, a byte at a time: the reference that
// CandidDecoder::is_valid_utf8, which checks ASCII 8 bytes at a time, is
// tested against. Kept here, apart from the library, so a change there can't
// change the reference too
bool utf8_reference(const uint8_t *s, size_t n) {
  size_t i = 0;
  while (i < n) {
    uint8_t c = s[i];
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t len;
    uint32_t cp;
    if (c >= 0xc2 && c <= 0xdf) {
      len = 2;
      cp = c & 0x1f;
    } else if (c >= 0xe0 && c <= 0xef) {
      len = 3;
      cp = c & 0x0f;
    } else if (c >= 0xf0 && c <= 0xf4) {
      len = 4;
      cp = c & 0x07;
    } else {
      return false;
    }
    if (n - i < len) return false;
    for (size_t k = 1; k < len; ++k) {
      uint8_t cc = s[i + k];
      if ((cc & 0xc0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3f);
    }
    if ((len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff)
      return false;
    i += len;
  }
  return true;
}

// Each character, valid or not, is placed at every offset of an ASCII run, so
// it falls before, across and after each 8-byte word: the verdict must be the
// expected one, and the reference's
void test_utf8_words() {
  struct Case {
    std::vector<uint8_t> bytes;
    bool valid;
  };
  const std::vector<Case> cases{
      {{0xc2, 0x80}, true},               // U+0080, the first of 2 bytes
      {{0xc3, 0xa9}, true},               // U+00E9
      {{0xdf, 0xbf}, true},               // U+07FF, the last of 2 bytes
      {{0xe0, 0xa0, 0x80}, true},         // U+0800, the first of 3 bytes
      {{0xe2, 0x82, 0xac}, true},         // U+20AC
      {{0xed, 0x9f, 0xbf}, true},         // U+D7FF, just below the surrogates
      {{0xee, 0x80, 0x80}, true},         // U+E000, just above them
      {{0xf0, 0x90, 0x80, 0x80}, true},   // U+10000, the first of 4 bytes
      {{0xf0, 0x9f, 0x98, 0x80}, true},   // U+1F600
      {{0xf4, 0x8f, 0xbf, 0xbf}, true},   // U+10FFFF
      {{0x80}, false},                    // a stray continuation byte
      {{0xc0, 0x80}, false},              // overlong
      {{0xc1, 0xbf}, false},              // overlong
      {{0xe0, 0x9f, 0xbf}, false},        // overlong
      {{0xf0, 0x8f, 0xbf, 0xbf}, false},  // overlong
      {{0xed, 0xa0, 0x80}, false},        // a surrogate
      {{0xed, 0xbf, 0xbf}, false},        // a surrogate
      {{0xf4, 0x90, 0x80, 0x80}, false},  // above U+10FFFF
      {{0xf5, 0x80, 0x80, 0x80}, false},  // above U+10FFFF
      {{0xff}, false},                    // never in UTF-8
      {{0xe2, 0x82}, false},              // cut short, by ASCII or the end
      {{0xf0, 0x9f, 0x98}, false},        // cut short, by ASCII or the end
      {{0xe2, 0x82, 0xac, 0x82}, false}}; // one continuation byte too many
  // Up to 3 words in, and deep in a long run. The ASCII around the character
  // includes 0x00 and 0x7f, the edges of the high-bit test
  std::vector<size_t> befores;
  for (size_t b = 0; b <= 24; ++b)
    befores.push_back(b);
  for (size_t b = 64; b <= 72; ++b)
    befores.push_back(b);
  auto ascii = [](size_t k) {
    static const uint8_t fill[] = {'a', 0x00, 'z', 0x7f, ' ', '~', 0x01};
    return fill[k % sizeof(fill)];
  };
  for (const Case &c : cases)
    for (size_t before : befores)
      for (size_t after : {size_t(0), size_t(1), size_t(9)}) {
        std::vector<uint8_t> s;
        for (size_t k = 0; k < before; ++k)
          s.push_back(ascii(k));
        s.insert(s.end(), c.bytes.begin(), c.bytes.end());
        for (size_t k = 0; k < after; ++k)
          s.push_back(ascii(k + 3));
        const bool fast = CandidDecoder::is_valid_utf8(s.data(), s.size());
        const bool ref = utf8_reference(s.data(), s.size());
        if (fast != c.valid || ref != c.valid)
          check(false, "utf8 words: " + hex(c.bytes) + " after " +
                           std::to_string(before) + " ASCII bytes, before " +
                           std::to_string(after) + ": fast " +
                           std::to_string(fast) + ", reference " +
                           std::to_string(ref));
      }
  // After a character and one or two ASCII bytes, as a space or ", " between
  // the words of a non-Latin script: one takes a path of its own, two are the
  // shortest run that goes out of line
  for (const Case &c : cases)
    for (size_t before = 0; before <= 16; ++before)
      for (size_t spaces : {size_t(1), size_t(2)}) {
        std::vector<uint8_t> s;
        for (size_t k = 0; k < before; ++k)
          s.push_back(ascii(k));
        s.insert(s.end(), {0xd0, 0xbf}); // U+043F
        s.insert(s.end(), spaces, ' ');
        s.insert(s.end(), c.bytes.begin(), c.bytes.end());
        s.insert(s.end(), {0xd0, 0xbf, 'b'});
        const bool fast = CandidDecoder::is_valid_utf8(s.data(), s.size());
        const bool ref = utf8_reference(s.data(), s.size());
        if (fast != c.valid || ref != c.valid)
          check(false, "utf8 words: " + hex(c.bytes) + " after " +
                           std::to_string(spaces) + " spaces, " +
                           std::to_string(before) + " ASCII bytes in: fast " +
                           std::to_string(fast) + ", reference " +
                           std::to_string(ref));
      }
  check(CandidDecoder::is_valid_utf8(nullptr, 0), "utf8 words: empty text");
}

// Random byte strings, runs of ASCII of every length with other bytes in
// between: the check and the reference must agree on every one
void test_utf8_differential() {
  uint64_t x = 0x9e3779b97f4a7c15ULL; // xorshift64, a fixed seed
  auto next = [&x]() {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
  };
  static const uint8_t pieces[][4] = {
      {0xc3, 0xa9}, {0xe2, 0x82, 0xac}, {0xf0, 0x9f, 0x98, 0x80}, {0x80},
      {0xc0},       {0xed, 0xa0, 0x80}, {0xf4, 0x90, 0x80, 0x80}, {0xff}};
  static const size_t piece_sizes[] = {2, 3, 4, 1, 1, 3, 4, 1};
  size_t valid = 0;
  for (int k = 0; k < 4000; ++k) {
    std::vector<uint8_t> s;
    const size_t size = next() % 300;
    // Strings with short and with long runs of ASCII
    const uint64_t spread = 2 + next() % 30;
    while (s.size() < size) {
      const uint64_t r = next();
      if (r % spread != 0) {
        // Any ASCII byte, 0x00 and 0x7f included
        s.push_back(uint8_t(r % 128));
      } else {
        const size_t p = (r >> 8) % 8;
        // Mostly valid characters, so that many strings are valid UTF-8
        const size_t q = (r >> 16) % 16 < 15 ? p % 3 : p;
        s.insert(s.end(), pieces[q], pieces[q] + piece_sizes[q]);
      }
    }
    const bool fast = CandidDecoder::is_valid_utf8(s.data(), s.size());
    if (fast != utf8_reference(s.data(), s.size()))
      check(false,
            "utf8 differential: string " + std::to_string(k) + ": " + hex(s));
    valid += fast;
  }
  // Both verdicts must be common, or the comparison says little. This seed,
  // these pieces and lengths give 2,658 valid strings (Python's UTF-8 decoder
  // agrees): a change to any of them needs the new count
  check(valid == 2658, "utf8 differential: " + std::to_string(valid) +
                           " of 4000 strings valid");
}

} // namespace

int unit_test_candid_encoder() {
  test_leb128();
  test_recursive();
  test_tables();
  test_value_checks();
  test_candid_type_value();
  test_record_room();
  test_encode_in_place();
  test_utf8_words();
  test_utf8_differential();
  return 0;
}
