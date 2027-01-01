// RUN: %clang_cc1 -triple mipsallegrexel-sony-psp -ffreestanding -emit-llvm -o - %s | FileCheck %s
// RUN: %clang_cc1 -triple mipsallegrexel-sony-psp -ffreestanding -E -dM %s | FileCheck %s --check-prefix=MACRO

// The types of stdint.h are those of GCC for the PSP: they are in the names.

#include <stdint.h>

// CHECK: @_Z5exact
// CHECK-SAME: astijxy
void exact(int8_t, int16_t, uint16_t, int32_t, uint32_t, int64_t, uint64_t);
void call() { exact(0, 0, 0, 0, 0, 0, 0); }

// CHECK: define{{.*}} @_Z5leastasij
void least(int_least8_t, int_least16_t, int_least32_t, uint_least32_t) {}

// CHECK: define{{.*}} @_Z4fastiijjijij
void fast(int_fast8_t, int_fast16_t, uint_fast8_t, uint_fast16_t, int_fast32_t,
          uint_fast32_t, intptr_t, uintptr_t) {}

// MACRO-DAG: #define __INT_FAST8_TYPE__ int
// MACRO-DAG: #define __INT_FAST16_TYPE__ int
// MACRO-DAG: #define __UINT_FAST8_TYPE__ unsigned int
// MACRO-DAG: #define __UINT_FAST16_TYPE__ unsigned int
// MACRO-DAG: #define __INT_FAST8_MAX__ 2147483647
// MACRO-DAG: #define __UINT_FAST16_MAX__ 4294967295U
// MACRO-DAG: #define __INT_FAST8_WIDTH__ 32
// MACRO-DAG: #define __INT_FAST16_FMTd__ "d"

static_assert(INT_FAST8_MAX == INT32_MAX && INT_FAST16_MIN == INT32_MIN, "");
static_assert(UINT_FAST8_MAX == UINT32_MAX && UINT_FAST16_MAX == UINT32_MAX, "");
