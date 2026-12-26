//===-- MipsTargetTransformInfo.cpp - Mips specific TTI ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "MipsTargetTransformInfo.h"
#include "llvm/Support/CommandLine.h"

using namespace llvm;

bool MipsTTIImpl::hasDivRemOp(Type *DataType, bool IsSigned) const {
  EVT VT = TLI->getValueType(DL, DataType);
  return TLI->isOperationLegalOrCustom(IsSigned ? ISD::SDIVREM : ISD::UDIVREM,
                                       VT);
}

// A vector that the program does not ask for would have to come from the FPU, one
// number at a time through a general register. So the VFPU is only for the vectors
// of the source, unless this option is there.
static cl::opt<bool>
    VectorizeForVFPU("mips-vfpu-vectorize", cl::init(false), cl::Hidden,
                     cl::desc("Let the vectorizers use the VFPU"));

unsigned MipsTTIImpl::getNumberOfRegisters(unsigned ClassID) const {
  if (ST->hasVFPU() && ClassID == 1)
    return VectorizeForVFPU ? 32 : 0;
  return BaseT::getNumberOfRegisters(ClassID);
}

TypeSize MipsTTIImpl::getRegisterBitWidth(
    TargetTransformInfo::RegisterKind K) const {
  if (ST->hasVFPU() && VectorizeForVFPU &&
      K == TargetTransformInfo::RGK_FixedWidthVector)
    return TypeSize::getFixed(128);
  return BaseT::getRegisterBitWidth(K);
}

bool MipsTTIImpl::isLSRCostLess(const TargetTransformInfo::LSRCost &C1,
                                const TargetTransformInfo::LSRCost &C2) const {
  // MIPS specific here are "instruction number 1st priority".
  // If we need to emit adds inside the loop to add up base registers, then
  // we need at least one extra temporary register.
  unsigned C1NumRegs = C1.NumRegs + (C1.NumBaseAdds != 0);
  unsigned C2NumRegs = C2.NumRegs + (C2.NumBaseAdds != 0);
  return std::tie(C1.Insns, C1NumRegs, C1.AddRecCost, C1.NumIVMuls,
                  C1.NumBaseAdds, C1.ScaleCost, C1.ImmCost, C1.SetupCost) <
         std::tie(C2.Insns, C2NumRegs, C2.AddRecCost, C2.NumIVMuls,
                  C2.NumBaseAdds, C2.ScaleCost, C2.ImmCost, C2.SetupCost);
}

bool MipsTTIImpl::supportsTailCalls() const {
  // MIPS16 code has no tail calls, so a call marked musttail would be a fatal
  // error there.
  return !ST->inMips16Mode();
}
