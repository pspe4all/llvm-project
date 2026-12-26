//===- MipsVFPU.h - Names of the operands of the VFPU -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TARGET_MIPS_MCTARGETDESC_MIPSVFPU_H
#define LLVM_LIB_TARGET_MIPS_MCTARGETDESC_MIPSVFPU_H

#include "llvm/ADT/StringRef.h"

namespace llvm {
namespace Mips {
/// The instruction that a pseudo of the VFPU stands for, or -1. TableGen makes it.
int32_t getVFPUInstruction(uint32_t Opcode);
} // namespace Mips

namespace MipsVFPU {
/// The encoding of the same matrix, transposed: E020 for M020. A transposed matrix
/// is made of rows, so the row and the column where it starts change places.
inline unsigned getTransposedMatrix(unsigned Encoding, unsigned Size) {
  unsigned Unit = Size == 2 ? 2 : 1;
  bool Column = Encoding & 3, Row = Encoding & 0x40;
  return ((Encoding & 0x3C) ^ 0x20) | (Row ? Unit : 0) |
         (Column ? 0x40 : 0);
}


/// The conditions of vcmp
enum Condition : unsigned {
  FL, EQ, LT, LE, TR, NE, GE, GT, EZ, EN, EI, ES, NZ, NN, NI, NS
};
inline constexpr StringLiteral ConditionNames[] = {
    "FL", "EQ", "LT", "LE", "TR", "NE", "GE", "GT",
    "EZ", "EN", "EI", "ES", "NZ", "NN", "NI", "NS"};

/// The constants of vcst
inline constexpr StringLiteral ConstantNames[] = {
    "",           "VFPU_HUGE",   "VFPU_SQRT2",     "VFPU_SQRT1_2",
    "VFPU_2_SQRTPI", "VFPU_2_PI", "VFPU_1_PI",     "VFPU_PI_4",
    "VFPU_PI_2",  "VFPU_PI",     "VFPU_E",         "VFPU_LOG2E",
    "VFPU_LOG10E", "VFPU_LN2",   "VFPU_LN10",      "VFPU_2PI",
    "VFPU_PI_6",  "VFPU_LOG10TWO", "VFPU_LOG2TEN", "VFPU_SQRT3_2"};

/// The control registers, from 128
inline constexpr StringLiteral ControlNames[] = {
    "VFPU_PFXS", "VFPU_PFXT", "VFPU_PFXD", "VFPU_CC",
    "VFPU_INF4", "VFPU_RSV5", "VFPU_RSV6", "VFPU_REV",
    "VFPU_RCX0", "VFPU_RCX1", "VFPU_RCX2", "VFPU_RCX3",
    "VFPU_RCX4", "VFPU_RCX5", "VFPU_RCX6", "VFPU_RCX7"};

/// The numbers that a source prefix can give, by bits: whether the bit of the
/// absolute value is set, then the two bits of the place
inline constexpr StringLiteral PrefixConstants[] = {"0", "1",   "2",   "1/2",
                                                    "3", "1/3", "1/4", "1/6"};
inline constexpr StringLiteral PrefixPlaces = "xyzw";

/// The prefixes that change nothing
enum : unsigned { NoSourcePrefix = 0xE4, NoTargetPrefix = 0 };

} // namespace MipsVFPU
} // namespace llvm

#endif
