// RUN: %clang_cc1 -triple mipsallegrexel-sony-psp -target-feature +vfpu -O1 -emit-llvm -o - %s | FileCheck %s
// RUN: not %clang_cc1 -triple mipsallegrexel-sony-psp -fsyntax-only %s 2>&1 | FileCheck %s --check-prefix=OFF
// RUN: %clang -target mipsallegrexel-sony-psp -mvfpu -mvfpu-scalar -### -c %s 2>&1 | FileCheck %s --check-prefix=SCALAR
// RUN: %clang -target mipsallegrexel-sony-psp -mvfpu-float -mno-vfpu-scalar -### -c %s 2>&1 | FileCheck %s --check-prefix=NOSCALAR

// SCALAR: "-target-feature" "+vfpu"{{.*}} "-target-feature" "+vfpu-float"
// NOSCALAR: "-target-feature" "-vfpu-float"

typedef float v2 __attribute__((vector_size(8)));
typedef float v4 __attribute__((vector_size(16)));
typedef float m4 __attribute__((vector_size(64)));

// CHECK-LABEL: define{{.*}} <4 x float> @arguments(<2 x float> noundef %a, <16 x float> noundef %m, <4 x float> noundef %b, float noundef %f)
v4 arguments(v2 a, m4 m, v4 b, float f) { return b * f; }

// After "...", by the address of a copy
// CHECK-LABEL: @unnamed(
// CHECK: call void (i32, ...) @variable(i32 noundef 1, ptr
void variable(int n, ...);
void unnamed(v4 a) { variable(1, a); }

// CHECK-LABEL: @dot3(
// CHECK: call <1 x float> @llvm.mips.vfpu.vdot.t(<3 x float> %{{.*}}, <3 x float> %{{.*}})
// OFF: error: this builtin requires 'vfpu' ASE, please use -mvfpu
float dot3(v4 a, v4 b) { return __builtin_vfpu_vdot_t(a, b); }

// CHECK-LABEL: @product3(
// CHECK: call <9 x float> @llvm.mips.vfpu.vmmul.t.v9f32(<9 x float> %{{.*}}, <9 x float> %{{.*}}, i32 0)
m4 product3(m4 a, m4 b) { return __builtin_vfpu_vmmul_t(a, b, 0); }

// CHECK-LABEL: @assembly(
// CHECK: asm "vadd.q $0, $1, $1", "=C,C,~{C100}
v4 assembly(v4 a) {
  v4 r;
  __asm__("vadd.q %0, %1, %1" : "=C"(r) : "C"(a) : "C100");
  return r;
}

// CHECK-LABEL: @lines(
// CHECK: asm "vadd.q $0, $1, $2", "=^Yr,^Yr,^Yc,
v4 lines(v4 a, v4 b) {
  v4 r;
  __asm__("vadd.q %0, %1, %2" : "=Yr"(r) : "Yr"(a), "Yc"(b));
  return r;
}

#ifdef __vfpu_enabled__
// CHECK-LABEL: @enabled(
void enabled(void) {}
#endif
