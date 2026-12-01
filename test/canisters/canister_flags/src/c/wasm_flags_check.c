// wasm_flags in icpp.toml (-msimd128) reach the compile of a [[build-library]]
#if defined(__wasm32__) && !defined(__wasm_simd128__)
#error "wasm_flags of icpp.toml did not reach the wasm compile of a library"
#endif

int wasm_flags_check(void) { return 1; }
