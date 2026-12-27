//===- MipsVFPUFloats.cpp - Numbers that are better in the VFPU -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A float is in the FPU, and the way from there to the VFPU goes through a
// general register. A phi or a select between numbers that the VFPU has made,
// and that it will read again, costs then two trips for nothing. This pass gives
// the type <1 x float>, the one of a number in the VFPU, to the phis, the
// selects and the changes of sign that have more to do with the VFPU than with
// the FPU. None of these computes anything: the bits are the same in both.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsSubtarget.h"
#include "MipsTargetMachine.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/PatternMatch.h"
#include "llvm/InitializePasses.h"

using namespace llvm;
using namespace llvm::PatternMatch;

#define DEBUG_TYPE "mips-vfpu-floats"

namespace {

class MipsVFPUFloats : public FunctionPass {
public:
  static char ID;
  MipsVFPUFloats() : FunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips VFPU Floats"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<TargetPassConfig>();
    AU.addRequired<LoopInfoWrapperPass>();
    AU.setPreservesCFG();
  }

  bool runOnFunction(Function &F) override;

private:
  using Web = SetVector<Instruction *>;

  const LoopInfo *LI;

  int weightOf(const BasicBlock *BB) const {
    return 1 << 3 * std::min(LI->getLoopDepth(BB), 4u);
  }
  int getGain(const Web &W) const;
  void convert(const Web &W);
  bool sinkExtracts(Function &F);
};

} // namespace

char MipsVFPUFloats::ID = 0;

INITIALIZE_PASS_BEGIN(MipsVFPUFloats, DEBUG_TYPE, "Mips VFPU Floats", false,
                      false)
INITIALIZE_PASS_DEPENDENCY(LoopInfoWrapperPass)
INITIALIZE_PASS_DEPENDENCY(TargetPassConfig)
INITIALIZE_PASS_END(MipsVFPUFloats, DEBUG_TYPE, "Mips VFPU Floats", false,
                    false)

FunctionPass *llvm::createMipsVFPUFloatsPass() { return new MipsVFPUFloats(); }

/// What can have either type
static bool isMember(const Value *V) {
  if (!isa<Instruction>(V) || !V->getType()->isFloatTy())
    return false;
  return isa<PHINode, SelectInst>(V) || match(V, m_FNeg(m_Value())) ||
         match(V, m_FAbs(m_Value()));
}

/// The members have their numbers in these operands.
static bool isNumber(const Instruction *Member, unsigned Operand) {
  return Member->getOperand(Operand)->getType()->isFloatTy();
}

static bool isVector(Type *T) {
  auto *VT = dyn_cast<FixedVectorType>(T);
  if (!VT || !VT->getElementType()->isFloatTy())
    return false;
  unsigned N = VT->getNumElements();
  return N <= 4 || N == 9 || N == 16;
}

/// A number that is in the VFPU
static bool comesFromVFPU(const Value *V) {
  if (auto *Extract = dyn_cast<ExtractElementInst>(V))
    return isVector(Extract->getVectorOperandType()) &&
           isa<ConstantInt>(Extract->getIndexOperand());
  if (auto *Cast = dyn_cast<BitCastInst>(V))
    return isVector(Cast->getSrcTy());
  return false;
}

/// Whether this use of a number takes it to the VFPU
static bool goesToVFPU(const Use &U) {
  if (auto *Insert = dyn_cast<InsertElementInst>(U.getUser()))
    return U.getOperandNo() == 1 && isVector(Insert->getType()) &&
           isa<ConstantInt>(Insert->getOperand(2));
  if (auto *Cast = dyn_cast<BitCastInst>(U.getUser()))
    return isVector(Cast->getDestTy());
  return false;
}

/// What the instruction selection moves to the VFPU when its result goes there
/// and one of its operands is there
static bool isArithmetic(const Value *V) {
  auto *I = dyn_cast<Instruction>(V);
  if (!I || !I->getType()->isFloatTy() || !I->hasOneUse())
    return false;
  if (auto *Call = dyn_cast<IntrinsicInst>(I))
    return Call->getIntrinsicID() == Intrinsic::fmuladd;
  return I->getOpcode() == Instruction::FAdd ||
         I->getOpcode() == Instruction::FSub ||
         I->getOpcode() == Instruction::FMul;
}

/// How many trips between the FPU and the VFPU the change would save
int MipsVFPUFloats::getGain(const Web &W) const {
  auto In = [&](const Value *V) {
    auto *I = dyn_cast<Instruction>(V);
    return I && W.contains(const_cast<Instruction *>(I));
  };
  // A constant and a number in memory go to one as well as to the other.
  auto Source = [&](const Value *V) {
    if (In(V) || isa<Constant, LoadInst>(V))
      return 0;
    return comesFromVFPU(V) ? 1 : -1;
  };
  SmallPtrSet<const Instruction *, 8> Seen;
  // Arithmetic that would move with the web
  auto Arithmetic = [&](const Instruction *I) {
    if (!Seen.insert(I).second)
      return 0;
    int Gain = 0;
    unsigned Count = isa<CallInst>(I) ? 3 : 2;
    for (unsigned N = 0; N != Count; ++N)
      Gain += Source(I->getOperand(N));
    if (goesToVFPU(*I->use_begin()))
      ++Gain;
    return Gain * weightOf(I->getParent());
  };

  int Gain = 0;
  for (Instruction *I : W) {
    for (unsigned N = 0, E = I->getNumOperands(); N != E; ++N) {
      Value *V = I->getOperand(N);
      if (!isNumber(I, N) || In(V))
        continue;
      auto *PN = dyn_cast<PHINode>(I);
      const BasicBlock *BB = PN ? PN->getIncomingBlock(N) : I->getParent();
      if (isArithmetic(V) &&
          any_of(cast<Instruction>(V)->operands(),
                 [&](Value *Op) { return In(Op) || comesFromVFPU(Op); }))
        Gain += Arithmetic(cast<Instruction>(V));
      else
        Gain += Source(V) * weightOf(BB);
    }
    for (const Use &U : I->uses()) {
      auto *User = cast<Instruction>(U.getUser());
      if (W.contains(User))
        continue;
      int Weight = weightOf(User->getParent());
      if (goesToVFPU(U))
        Gain += Weight;
      else if (isArithmetic(User) && (goesToVFPU(*User->use_begin()) ||
                                      In(User->use_begin()->getUser())))
        Gain += Arithmetic(User);
      else if (auto *Compare = dyn_cast<FCmpInst>(User))
        Gain += std::min(Source(Compare->getOperand(1 - U.getOperandNo())), 0) *
                Weight;
      else if (!isa<StoreInst>(User))
        Gain -= Weight;
    }
  }
  return Gain;
}

void MipsVFPUFloats::convert(const Web &W) {
  LLVMContext &C = W[0]->getContext();
  Type *Single = FixedVectorType::get(Type::getFloatTy(C), 1);
  DenseMap<Value *, Value *> New;

  // The phis first: they may be in a cycle.
  for (Instruction *I : W)
    if (auto *PN = dyn_cast<PHINode>(I)) {
      IRBuilder<> Builder(PN);
      New[PN] = Builder.CreatePHI(Single, PN->getNumIncomingValues());
    }

  auto ToVector = [&](Value *V, Instruction *Before) -> Value * {
    if (Value *Known = New.lookup(V))
      return Known;
    if (auto *K = dyn_cast<Constant>(V))
      return isa<PoisonValue>(K) ? PoisonValue::get(Single)
             : isa<UndefValue>(K)
                 ? UndefValue::get(Single)
                 : ConstantVector::get(ArrayRef<Constant *>(K));
    IRBuilder<> Builder(Before);
    if (auto *Extract = dyn_cast<ExtractElementInst>(V))
      if (Extract->getVectorOperandType() == Single)
        return Extract->getVectorOperand();
    if (auto *Cast = dyn_cast<BitCastInst>(V))
      if (Cast->getSrcTy() == Single)
        return Cast->getOperand(0);
    // The vector may come from another block, and the float then would too.
    if (comesFromVFPU(V) && isa<ExtractElementInst>(V)) {
      auto *Extract = cast<ExtractElementInst>(V);
      int Lane = cast<ConstantInt>(Extract->getIndexOperand())->getZExtValue();
      return Builder.CreateShuffleVector(Extract->getVectorOperand(), Lane);
    }
    return Builder.CreateBitCast(V, Single);
  };

  // The others after those that they use. Without a phi there is no cycle.
  SmallVector<Instruction *, 8> Work(W.begin(), W.end());
  while (!Work.empty()) {
    size_t Before = Work.size();
    erase_if(Work, [&](Instruction *I) {
      if (isa<PHINode>(I))
        return true;
      for (Value *Op : I->operands())
        if (auto *Def = dyn_cast<Instruction>(Op))
          if (W.contains(Def) && !New.count(Def))
            return false;
      IRBuilder<> Builder(I);
      Value *V;
      if (auto *Select = dyn_cast<SelectInst>(I)) {
        V = Builder.CreateSelect(Select->getCondition(),
                                 ToVector(Select->getTrueValue(), I),
                                 ToVector(Select->getFalseValue(), I));
      } else {
        Value *Op = ToVector(I->getOperand(0), I);
        V = isa<CallInst>(I) ? Builder.CreateUnaryIntrinsic(Intrinsic::fabs, Op)
                             : Builder.CreateFNeg(Op);
      }
      if (auto *Result = dyn_cast<Instruction>(V))
        Result->copyFastMathFlags(I);
      New[I] = V;
      return true;
    });
    // Only code that is never reached has such a cycle.
    if (Work.size() == Before) {
      for (Instruction *I : Work)
        New[I] = PoisonValue::get(Single);
      break;
    }
  }
  for (Instruction *I : W)
    if (auto *PN = dyn_cast<PHINode>(I)) {
      auto *To = cast<PHINode>(New[PN]);
      // A block that comes twice must bring the same value.
      SmallDenseMap<BasicBlock *, Value *, 4> Known;
      for (unsigned N = 0, E = PN->getNumIncomingValues(); N != E; ++N) {
        BasicBlock *BB = PN->getIncomingBlock(N);
        Value *&V = Known[BB];
        if (!V)
          V = ToVector(PN->getIncomingValue(N), BB->getTerminator());
        To->addIncoming(V, BB);
      }
    }

  // Each use takes the number out by itself, in its own block: from one block to
  // another, it stays in the VFPU.
  for (Instruction *I : W) {
    Value *V = New[I];
    for (Use &U : make_early_inc_range(I->uses())) {
      auto *User = cast<Instruction>(U.getUser());
      if (W.contains(User))
        continue;
      if (isa<BitCastInst>(User) && User->getType() == Single) {
        User->replaceAllUsesWith(V);
        continue;
      }
      assert(!isa<PHINode>(User) && "a phi that is not in the web");
      IRBuilder<> Builder(User);
      U.set(Builder.CreateExtractElement(V, uint64_t(0)));
    }
  }
  for (Instruction *I : W)
    I->replaceAllUsesWith(PoisonValue::get(I->getType()));
  for (Instruction *I : W)
    I->eraseFromParent();
}

/// A number taken out of a vector is a float, which would go to another block
/// through the FPU: take it out where it is used, if this is for the VFPU.
bool MipsVFPUFloats::sinkExtracts(Function &F) {
  SmallVector<Instruction *, 8> Extracts;
  for (Instruction &I : instructions(F))
    if (I.getType()->isFloatTy() && comesFromVFPU(&I) && !isa<PHINode>(I))
      Extracts.push_back(&I);

  auto StaysThere = [](const Use &U) {
    if (goesToVFPU(U) || isa<StoreInst>(U.getUser()))
      return true;
    if (isArithmetic(U.getUser()))
      return goesToVFPU(*U.getUser()->use_begin());
    auto *Compare = dyn_cast<FCmpInst>(U.getUser());
    if (!Compare)
      return false;
    Value *Other = Compare->getOperand(1 - U.getOperandNo());
    return isa<Constant>(Other) || comesFromVFPU(Other);
  };
  bool Changed = false;
  for (Instruction *I : Extracts) {
    Value *Number = nullptr;
    for (Use &U : make_early_inc_range(I->uses())) {
      auto *User = cast<Instruction>(U.getUser());
      if (User->getParent() == I->getParent() || isa<PHINode>(User) ||
          !StaysThere(U))
        continue;
      if (!Number) {
        // The number alone, not all of its vector
        IRBuilder<> Builder(I);
        Type *Single = FixedVectorType::get(Builder.getFloatTy(), 1);
        Value *From = I->getOperand(0);
        if (From->getType() == Single)
          Number = From;
        else
          Number = Builder.CreateShuffleVector(
              From, int(cast<ConstantInt>(I->getOperand(1))->getZExtValue()));
      }
      IRBuilder<> Builder(User);
      U.set(Builder.CreateExtractElement(Number, uint64_t(0)));
      Changed = true;
    }
    if (I->use_empty())
      I->eraseFromParent();
  }
  return Changed;
}

bool MipsVFPUFloats::runOnFunction(Function &F) {
  const auto &TM = getAnalysis<TargetPassConfig>().getTM<MipsTargetMachine>();
  const auto &STI = TM.getSubtarget<MipsSubtarget>(F);
  // With -mvfpu-float they are all there.
  if (!STI.hasVFPU() || STI.useVFPUFloat() || skipFunction(F))
    return false;
  LI = &getAnalysis<LoopInfoWrapperPass>().getLoopInfo();

  SmallVector<Web, 4> Webs;
  SmallPtrSet<Instruction *, 16> Seen;
  for (Instruction &First : instructions(F)) {
    if (!isa<PHINode, SelectInst>(First) || !isMember(&First) ||
        Seen.count(&First))
      continue;
    Web W;
    W.insert(&First);
    for (unsigned N = 0; N != W.size(); ++N) {
      Instruction *I = W[N];
      for (unsigned Op = 0, E = I->getNumOperands(); Op != E; ++Op)
        if (isNumber(I, Op) && isMember(I->getOperand(Op)))
          W.insert(cast<Instruction>(I->getOperand(Op)));
      for (User *U : I->users())
        if (isMember(U))
          W.insert(cast<Instruction>(U));
    }
    Seen.insert(W.begin(), W.end());
    if (getGain(W) > 0)
      Webs.push_back(std::move(W));
  }
  for (const Web &W : Webs)
    convert(W);
  return sinkExtracts(F) || !Webs.empty();
}
