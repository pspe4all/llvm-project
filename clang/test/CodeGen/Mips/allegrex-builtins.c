// REQUIRES: mips-registered-target
// RUN: %clang_cc1 -triple mipsallegrexel-sony-psp -target-cpu allegrex -target-feature +single-float -target-abi eabi -O2 -S -o - %s | FileCheck %s

#define F(NAME, R, A) R test_##NAME(A a) { return __builtin_allegrex_##NAME(a); }
#define G(NAME) int test_##NAME(int a, int b) { return __builtin_allegrex_##NAME(a, b); }
// CHECK-LABEL: test_bitrev:
// CHECK: bitrev $2, $4
F(bitrev, int, int)
// CHECK-LABEL: test_wsbh:
// CHECK: wsbh $2, $4
F(wsbh, int, int)
// CHECK-LABEL: test_wsbw:
// CHECK: wsbw $2, $4
F(wsbw, int, int)
// CHECK-LABEL: test_seb:
// CHECK: seb $2, $4
F(seb, int, int)
// CHECK-LABEL: test_seh:
// CHECK: seh $2, $4
F(seh, int, int)
// CHECK-LABEL: test_clz:
// CHECK: clz $2, $4
F(clz, int, int)
// CHECK-LABEL: test_clo:
// CHECK: clo $2, $4
F(clo, int, int)
// CHECK-LABEL: test_ctz:
// CHECK: clz
F(ctz, int, int)
// CHECK-LABEL: test_max:
// CHECK: max $2, $4, $5
G(max)
// CHECK-LABEL: test_min:
// CHECK: min $2, $4, $5
G(min)
// CHECK-LABEL: test_rotl:
// CHECK: rotrv $2, $4,
G(rotl)
// CHECK-LABEL: test_rotr:
// CHECK: rotrv $2, $4, $5
G(rotr)
// CHECK-LABEL: test_ceil_w_s:
// CHECK: ceil.w.s $f0, $f12
// CHECK: mfc1 $2, $f0
F(ceil_w_s, int, float)
// CHECK-LABEL: test_floor_w_s:
// CHECK: floor.w.s $f0, $f12
F(floor_w_s, int, float)
// CHECK-LABEL: test_round_w_s:
// CHECK: round.w.s $f0, $f12
F(round_w_s, int, float)
// CHECK-LABEL: test_trunc_w_s:
// CHECK: trunc.w.s $f0, $f12
F(trunc_w_s, int, float)
// CHECK-LABEL: test_sqrt_s:
// CHECK: sqrt.s $f0, $f12
F(sqrt_s, float, float)
