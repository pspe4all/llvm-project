//===---------- Mips.cpp - Emit LLVM Code for the VFPU builtins -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The builtins of the vector unit of the Allegrex. The others for MIPS have the
// types of their intrinsics and need no code here.
//
//===----------------------------------------------------------------------===//

#include "CodeGenFunction.h"
#include "clang/Basic/TargetBuiltins.h"
#include "llvm/IR/IntrinsicsMips.h"

using namespace clang;
using namespace CodeGen;
using namespace llvm;

namespace {
struct VFPUBuiltin {
  unsigned BuiltinID;
  Intrinsic::ID IntrinsicID;
};
} // namespace

static constexpr VFPUBuiltin VFPUBuiltins[] = {
#define VFPU_BUILTIN(NAME, TYPE, ATTRS)                                        \
  {Mips::BI__builtin_vfpu_##NAME, Intrinsic::mips_vfpu_##NAME},
#include "clang/Basic/BuiltinsMipsVFPU.def"
};

/// Between the types of C and those of the intrinsics: a float or an int is a
/// vector of one number, a vector of 3 is in one of 4, and a matrix of 3x3 is in
/// one of 4x4.
static Value *convertVFPUValue(CodeGenFunction &CGF, Value *V,
                               llvm::Type *Type) {
  llvm::Type *From = V->getType();
  if (From == Type)
    return V;
  if (!From->isVectorTy() || !Type->isVectorTy())
    return CGF.Builder.CreateBitCast(V, Type);
  unsigned FromSize = cast<FixedVectorType>(From)->getNumElements();
  unsigned Size = cast<FixedVectorType>(Type)->getNumElements();
  SmallVector<int, 16> Mask;
  for (int I = 0, E = Size; I != E; ++I) {
    if (FromSize == 16 && Size == 9)
      Mask.push_back(I / 3 * 4 + I % 3);
    else if (FromSize == 9 && Size == 16)
      Mask.push_back(I / 4 < 3 && I % 4 < 3 ? I / 4 * 3 + I % 4 : -1);
    else
      Mask.push_back(I < int(FromSize) ? I : -1);
  }
  return CGF.Builder.CreateShuffleVector(V, Mask);
}

Value *CodeGenFunction::EmitMipsBuiltinExpr(unsigned BuiltinID,
                                            const CallExpr *E) {
  const auto *Found = llvm::find_if(
      VFPUBuiltins, [&](auto &B) { return B.BuiltinID == BuiltinID; });
  if (Found == std::end(VFPUBuiltins))
    return nullptr;

  // Those on matrices of 3x3 numbers have the type of the matrix in their name.
  SmallVector<llvm::Type *, 1> Types;
  switch (Found->IntrinsicID) {
  default:
    break;
  case Intrinsic::mips_vfpu_vmmul_t:
  case Intrinsic::mips_vfpu_vmscl_t:
  case Intrinsic::mips_vfpu_vmtrn_t:
  case Intrinsic::mips_vfpu_vtfm3_t:
  case Intrinsic::mips_vfpu_vhtfm3_t:
    Types.push_back(FixedVectorType::get(FloatTy, 9));
    break;
  }
  Function *F = CGM.getIntrinsic(Found->IntrinsicID, Types);
  SmallVector<Value *, 4> Args;
  for (auto [I, Arg] : llvm::enumerate(E->arguments()))
    Args.push_back(convertVFPUValue(*this, EmitScalarExpr(Arg),
                                    F->getFunctionType()->getParamType(I)));
  Value *Result = Builder.CreateCall(F, Args);
  if (Result->getType()->isVoidTy())
    return Result;
  return convertVFPUValue(*this, Result, ConvertType(E->getType()));
}
