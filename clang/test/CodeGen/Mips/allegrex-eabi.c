// RUN: %clang_cc1 -triple mipsallegrexel-sony-psp -emit-llvm -o - %s | FileCheck %s
// RUN: %clang -target mipsallegrexel-sony-psp -dM -E -x c /dev/null | FileCheck %s --check-prefix=MACRO
// RUN: %clang -target mipsallegrexel-sony-psp -### -c %s 2>&1 | FileCheck %s --check-prefix=DRIVER

// MACRO-DAG: #define __mips_eabi 1
// MACRO-DAG: #define __psp__ 1
// MACRO-DAG: #define __INT32_TYPE__ long int
// MACRO-DAG: #define __UINT32_TYPE__ long unsigned int
// MACRO-DAG: #define __WINT_TYPE__ unsigned int
// MACRO-DAG: #define _MIPS_ARCH "allegrex"
// MACRO-DAG: #define __mips_single_float 1
// MACRO-DAG: #define __BIGGEST_ALIGNMENT__ 8

// DRIVER: "-target-cpu" "allegrex"
// DRIVER-SAME: "-target-feature" "+noabicalls"
// DRIVER-SAME: "-target-abi" "eabi"

// CHECK: target datalayout = "e-m:m-p:32:32-i8:8:32-i16:16:32-i64:64-v256:128-v512:128-v1024:128-n32-S128"

typedef struct { float x; } One;
typedef struct { One o; } Nested;
typedef struct { double d; } Double;
typedef struct { int a, b; } Pair;
typedef struct { short a; } Small;
typedef struct { int v[9]; } Large;
typedef struct { char c[8]; } __attribute__((aligned(8))) Chars;
typedef float Vector __attribute__((vector_size(16)));

// CHECK-LABEL: define{{.*}} float @one(float
One one(One a) { return a; }
// CHECK-LABEL: define{{.*}} float @nested(float
Nested nested(Nested a) { return a; }
// CHECK-LABEL: define{{.*}} i64 @doubles(i64
Double doubles(Double a) { return a; }
// The callee copies it before it writes to it.
// CHECK-LABEL: define{{.*}} i64 @pair(ptr
// CHECK: call void @llvm.memcpy
Pair pair(Pair a) { a.a = 1; return a; }
// CHECK-LABEL: define{{.*}} i32 @small(i32
Small small(Small a) { return a; }
// CHECK-LABEL: define{{.*}} void @large(ptr {{.*}}sret(%struct.Large){{.*}}, ptr
Large large(Large a) { return a; }
// CHECK-LABEL: define{{.*}} i64 @chars(i64
Chars chars(Chars a) { return a; }
// CHECK-LABEL: define{{.*}} { float, float } @complex(ptr
_Complex float complex(_Complex float a) { return a; }
// CHECK-LABEL: define{{.*}} void @vector(ptr {{.*}}sret(<4 x float>){{.*}}, ptr
Vector vector(Vector a) { return a; }

void variadic(int, ...);
// The caller copies an unnamed one.
// CHECK-LABEL: define{{.*}} void @call(
// CHECK: call void @llvm.memcpy
// CHECK: call void (i32, ...) @variadic(i32 {{.*}}1, i32 {{.*}}, ptr {{.*}})
void call(One a, Pair b) { variadic(1, a, b); }

// Like GCC, by address, but the result in two registers
typedef float Float2 __attribute__((vector_size(8)));
// CHECK-LABEL: define{{.*}} i64 @float2(ptr {{.*}}byref(<2 x float>) align 8
Float2 float2(Float2 a) { return a; }

// But integers like a long long
typedef short Short4 __attribute__((vector_size(8)));
// CHECK-LABEL: define{{.*}} i64 @short4(i64
Short4 short4(Short4 a) { return a; }

typedef struct { _Complex float c; } __attribute__((aligned(8))) Complex8;
// CHECK-LABEL: define{{.*}} { float, float } @complex8(ptr
Complex8 complex8(Complex8 a) { return a; }

// "aligned" alone means 8, whatever the options.
struct Aligned { char a __attribute__((aligned)); char b[8]; };
_Static_assert(sizeof(struct Aligned) == 16 && _Alignof(struct Aligned) == 8, "");
