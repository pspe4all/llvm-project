//===- MipsVFPUMatrices.cpp - Vectors read across the others --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A vector made of the number i of four others is a row of the matrix that has
// them as columns, and the VFPU reads a row as easily as a column. This pass
// makes this matrix, so that the instruction selection takes the row in it
// instead of moving the numbers one by one. A transposition then costs nothing.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsSubtarget.h"
#include "MipsTargetMachine.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/IntrinsicsMips.h"
#include "llvm/InitializePasses.h"
#include "llvm/Transforms/Utils/Local.h"

using namespace llvm;

#define DEBUG_TYPE "mips-vfpu-matrices"

namespace {

class MipsVFPUMatrices : public FunctionPass {
public:
  static char ID;
  MipsVFPUMatrices() : FunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips VFPU Matrices"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<TargetPassConfig>();
    AU.addRequired<DominatorTreeWrapperPass>();
    AU.setPreservesCFG();
  }

  bool runOnFunction(Function &F) override;

private:
  using Columns = std::array<Value *, 4>;

  const DominatorTree *DT;
  SmallVector<std::pair<Columns, Value *>, 4> Matrices;

  Value *getMatrix(const Columns &C, Function &F);
};

} // namespace

char MipsVFPUMatrices::ID = 0;

INITIALIZE_PASS_BEGIN(MipsVFPUMatrices, DEBUG_TYPE, "Mips VFPU Matrices", false,
                      false)
INITIALIZE_PASS_DEPENDENCY(DominatorTreeWrapperPass)
INITIALIZE_PASS_DEPENDENCY(TargetPassConfig)
INITIALIZE_PASS_END(MipsVFPUMatrices, DEBUG_TYPE, "Mips VFPU Matrices", false,
                    false)

FunctionPass *llvm::createMipsVFPUMatricesPass() {
  return new MipsVFPUMatrices();
}

/// Go back to the vector that a number comes from. False if it is not known;
/// V is null if the number does not matter.
static bool findSource(Value *&V, unsigned &Lane) {
  for (unsigned Depth = 0; Depth != 32; ++Depth) {
    if (auto *C = dyn_cast<Constant>(V)) {
      Constant *Element = C->getAggregateElement(Lane);
      if (!Element || !isa<UndefValue>(Element))
        return false;
      V = nullptr;
      return true;
    }
    if (auto *Shuffle = dyn_cast<ShuffleVectorInst>(V)) {
      int M = Shuffle->getMaskValue(Lane);
      if (M < 0) {
        V = nullptr;
        return true;
      }
      auto *From = dyn_cast<FixedVectorType>(Shuffle->getOperand(0)->getType());
      if (!From)
        return false;
      unsigned N = From->getNumElements();
      V = Shuffle->getOperand(unsigned(M) / N);
      Lane = unsigned(M) % N;
      continue;
    }
    if (auto *Insert = dyn_cast<InsertElementInst>(V)) {
      auto *Index = dyn_cast<ConstantInt>(Insert->getOperand(2));
      if (!Index)
        return false;
      if (Index->getZExtValue() != Lane) {
        V = Insert->getOperand(0);
        continue;
      }
      if (isa<UndefValue>(Insert->getOperand(1))) {
        V = nullptr;
        return true;
      }
      auto *Extract = dyn_cast<ExtractElementInst>(Insert->getOperand(1));
      auto *From = Extract ? dyn_cast<ConstantInt>(Extract->getIndexOperand())
                           : nullptr;
      if (!From || !isa<FixedVectorType>(Extract->getVectorOperandType()))
        return false;
      V = Extract->getVectorOperand();
      Lane = From->getZExtValue();
      continue;
    }
    return true;
  }
  return false;
}

/// The matrix is made as soon as its last column is known, for all its rows.
Value *MipsVFPUMatrices::getMatrix(const Columns &C, Function &F) {
  for (auto &[Known, Matrix] : Matrices)
    if (Known == C)
      return Matrix;

  Instruction *Last = nullptr;
  for (Value *V : C)
    if (auto *I = dyn_cast_or_null<Instruction>(V))
      if (!Last || DT->dominates(Last, I))
        Last = I;
  BasicBlock::iterator Place = F.getEntryBlock().getFirstInsertionPt();
  if (Last) {
    std::optional<BasicBlock::iterator> After = Last->getInsertionPointAfterDef();
    if (!After)
      return nullptr;
    Place = *After;
  }
  IRBuilder<> Builder(Place->getParent(), Place);
  SmallVector<Value *, 4> Args;
  for (Value *V : C)
    Args.push_back(
        V ? V
          : PoisonValue::get(FixedVectorType::get(Builder.getFloatTy(), 4)));
  Value *Matrix =
      Builder.CreateIntrinsic(Intrinsic::mips_vfpu_columns, {}, Args);
  Matrices.push_back({C, Matrix});
  return Matrix;
}

bool MipsVFPUMatrices::runOnFunction(Function &F) {
  const auto &TM = getAnalysis<TargetPassConfig>().getTM<MipsTargetMachine>();
  if (!TM.getSubtarget<MipsSubtarget>(F).hasVFPU() || skipFunction(F))
    return false;
  DT = &getAnalysis<DominatorTreeWrapperPass>().getDomTree();
  Matrices.clear();

  SmallVector<WeakTrackingVH, 16> Work;
  for (Instruction &I : instructions(F)) {
    auto *VT = dyn_cast<FixedVectorType>(I.getType());
    if ((isa<ShuffleVectorInst>(I) || isa<InsertElementInst>(I)) && VT &&
        VT->getElementType()->isFloatTy() &&
        (VT->getNumElements() == 3 || VT->getNumElements() == 4) &&
        DT->isReachableFromEntry(I.getParent()))
      Work.push_back(&I);
  }

  // The last ones first: those that they were made of are often of no use then.
  bool Changed = false;
  for (WeakTrackingVH &Handle : reverse(Work)) {
    auto *I = dyn_cast_or_null<Instruction>(Handle);
    if (!I || I->use_empty())
      continue;
    unsigned N = cast<FixedVectorType>(I->getType())->getNumElements();
    Columns C = {nullptr, nullptr, nullptr, nullptr};
    int Row = -1;
    unsigned Known = 0;
    bool Match = true;
    for (unsigned L = 0; L != N && Match; ++L) {
      Value *V = I;
      unsigned Lane = L;
      Match = findSource(V, Lane);
      if (!Match || !V)
        continue;
      auto *VT = cast<FixedVectorType>(V->getType());
      Match = VT->getNumElements() == 4 && VT->getElementType()->isFloatTy() &&
              (Row < 0 || Row == int(Lane)) && !is_contained(C, V);
      Row = Lane;
      C[L] = V;
      ++Known;
    }
    if (!Match || Known < 3)
      continue;
    Value *Matrix = getMatrix(C, F);
    if (!Matrix)
      continue;
    SmallVector<int, 4> Mask;
    for (unsigned L = 0; L != N; ++L)
      Mask.push_back(C[L] ? int(L * 4) + Row : -1);
    IRBuilder<> Builder(I);
    Value *New = Builder.CreateShuffleVector(Matrix, Mask);
    New->takeName(I);
    I->replaceAllUsesWith(New);
    RecursivelyDeleteTriviallyDeadInstructions(I);
    Changed = true;
  }
  return Changed;
}
