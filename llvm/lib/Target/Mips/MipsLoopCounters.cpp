//===- MipsLoopCounters.cpp - Loops that end on a pointer -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// After the loop strength reduction, a loop often moves a pointer, and keeps a
// counter that only says when to stop. As beq and bne compare two registers,
// the pointer and its last value may say it, and the counter goes away.
//
// LoopTermFold does it for the loops that only stop at their end. This pass
// does it for the others, as the search of a place in a sorted array, where the
// counter also is the index of an element after the loop: it is the pointer
// too.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsSubtarget.h"
#include "MipsTargetMachine.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScalarEvolutionExpressions.h"
#include "llvm/Analysis/TargetTransformInfo.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/InitializePasses.h"
#include "llvm/Transforms/Utils/Local.h"
#include "llvm/Transforms/Utils/ScalarEvolutionExpander.h"

using namespace llvm;

#define DEBUG_TYPE "mips-loop-counters"

STATISTIC(NumCounters, "Number of loop counters replaced by a pointer");

static cl::opt<bool> DisableLoopCounters(
    "disable-mips-loop-counters", cl::init(false), cl::Hidden,
    cl::desc("Keep the counters of the loops that also have a pointer"));

namespace {

class MipsLoopCounters : public FunctionPass {
public:
  static char ID;
  MipsLoopCounters() : FunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips Loop Counters"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<TargetPassConfig>();
    AU.addRequired<DominatorTreeWrapperPass>();
    AU.addRequired<LoopInfoWrapperPass>();
    AU.addRequired<ScalarEvolutionWrapperPass>();
    AU.addRequired<TargetTransformInfoWrapperPass>();
    AU.setPreservesCFG();
  }

  bool runOnFunction(Function &F) override;

private:
  /// The uses of a counter after the loop: the counter plus a constant (Steps,
  /// with the counter itself), what goes from block to block, and the addresses
  /// made of them.
  struct Uses {
    SmallVector<Instruction *, 4> Steps;
    SmallVector<PHINode *, 4> Phis;
    SmallVector<GetElementPtrInst *, 4> Addresses;
    Value *Base = nullptr;
    uint64_t Size = 0;
  };

  DominatorTree *DT;
  ScalarEvolution *SE;
  const TargetTransformInfo *TTI;

  bool findUses(Loop *L, ArrayRef<Instruction *> Counter, const Value *Cond,
                Uses &After) const;
  bool neverRepeats(Loop *L, const SCEVAddRecExpr *AddRec) const;
  bool runOnLoop(Loop *L);
};

} // namespace

char MipsLoopCounters::ID = 0;

INITIALIZE_PASS_BEGIN(MipsLoopCounters, DEBUG_TYPE, "Mips Loop Counters", false,
                      false)
INITIALIZE_PASS_DEPENDENCY(DominatorTreeWrapperPass)
INITIALIZE_PASS_DEPENDENCY(LoopInfoWrapperPass)
INITIALIZE_PASS_DEPENDENCY(ScalarEvolutionWrapperPass)
INITIALIZE_PASS_DEPENDENCY(TargetPassConfig)
INITIALIZE_PASS_DEPENDENCY(TargetTransformInfoWrapperPass)
INITIALIZE_PASS_END(MipsLoopCounters, DEBUG_TYPE, "Mips Loop Counters", false,
                    false)

FunctionPass *llvm::createMipsLoopCountersPass() {
  return new MipsLoopCounters();
}

/// Find the uses of the counter. False if one needs the number itself.
bool MipsLoopCounters::findUses(Loop *L, ArrayRef<Instruction *> Counter,
                                const Value *Cond, Uses &After) const {
  const DataLayout &DL = L->getHeader()->getDataLayout();
  SmallVector<Instruction *, 8> Work(Counter);
  SmallPtrSet<Instruction *, 8> Seen(Counter.begin(), Counter.end());
  append_range(After.Steps, Counter);
  while (!Work.empty()) {
    Instruction *I = Work.pop_back_val();
    for (User *U : I->users()) {
      auto *UI = cast<Instruction>(U);
      if (U == Cond || Seen.contains(UI))
        continue;
      if (L->contains(UI))
        return false;
      if (auto *Phi = dyn_cast<PHINode>(UI)) {
        Seen.insert(Phi);
        Work.push_back(Phi);
        After.Phis.push_back(Phi);
        continue;
      }
      if (UI->getOpcode() == Instruction::Add &&
          isa<ConstantInt>(UI->getOperand(1)) && is_contained(After.Steps, I)) {
        Seen.insert(UI);
        Work.push_back(UI);
        After.Steps.push_back(UI);
        continue;
      }
      auto *GEP = dyn_cast<GetElementPtrInst>(UI);
      if (!GEP || !GEP->getType()->isPointerTy() || GEP->getNumIndices() != 1 ||
          GEP->getPointerOperand() == I)
        return false;
      TypeSize Size = DL.getTypeAllocSize(GEP->getSourceElementType());
      if (Size.isScalable())
        return false;
      if (!After.Base) {
        After.Base = GEP->getPointerOperand();
        After.Size = Size;
      }
      if (After.Base != GEP->getPointerOperand() || After.Size != Size)
        return false;
      After.Addresses.push_back(GEP);
    }
  }
  return true;
}

/// Whether the pointer never has the same value twice in the loop.
bool MipsLoopCounters::neverRepeats(Loop *L,
                                    const SCEVAddRecExpr *AddRec) const {
  auto *Step = dyn_cast<SCEVConstant>(AddRec->getStepRecurrence(*SE));
  if (!Step || Step->isZero())
    return false;
  if (AddRec->hasNoSelfWrap())
    return true;
  // Otherwise it would go through all the memory before, and something would be
  // read or written at the address zero.
  const Function *F = L->getHeader()->getParent();
  if (NullPointerIsDefined(F))
    return false;
  const DataLayout &DL = F->getDataLayout();
  for (BasicBlock *BB : L->blocks()) {
    if (!DT->dominates(BB, L->getLoopLatch()))
      continue;
    for (Instruction &I : *BB) {
      Value *Ptr = getLoadStorePointerOperand(&I);
      if (!Ptr || I.isVolatile() || getLoadStoreAddressSpace(&I) != 0)
        continue;
      auto *Address = dyn_cast<SCEVAddRecExpr>(SE->getSCEV(Ptr));
      if (!Address || Address->getLoop() != L || !Address->isAffine() ||
          Address->getStepRecurrence(*SE) != Step)
        continue;
      TypeSize Size = DL.getTypeStoreSize(getLoadStoreType(&I));
      if (!Size.isScalable() &&
          APInt::getOneBitSet(64, Step->getAPInt().countr_zero())
              .ule(Size.getFixedValue()))
        return true;
    }
  }
  return false;
}

bool MipsLoopCounters::runOnLoop(Loop *L) {
  BasicBlock *Latch = L->getLoopLatch(), *Preheader = L->getLoopPreheader();
  if (!L->isInnermost() || !Latch || !Preheader || !L->isLoopExiting(Latch))
    return false;
  auto *Branch = dyn_cast<CondBrInst>(Latch->getTerminator());
  if (!Branch)
    return false;
  auto *Cond = dyn_cast<ICmpInst>(Branch->getCondition());
  if (!Cond || !Cond->hasOneUse())
    return false;

  // The counter, before and after its step.
  Value *Tested = Cond->getOperand(0), *Limit = Cond->getOperand(1);
  if (L->isLoopInvariant(Tested))
    std::swap(Tested, Limit);
  if (!L->isLoopInvariant(Limit))
    return false;
  PHINode *Counter = nullptr;
  for (PHINode &Phi : L->getHeader()->phis())
    if (&Phi == Tested || Phi.getIncomingValueForBlock(Latch) == Tested)
      Counter = &Phi;
  if (!Counter || !Counter->getType()->isIntegerTy(32))
    return false;
  auto *Next =
      dyn_cast<BinaryOperator>(Counter->getIncomingValueForBlock(Latch));
  if (!Next || Next->getOpcode() != Instruction::Add ||
      Next->getOperand(0) != Counter || !isa<ConstantInt>(Next->getOperand(1)))
    return false;
  Uses After;
  if (!findUses(L, {Counter, Next}, Cond, After))
    return false;
  if (After.Base && (!L->isLoopInvariant(After.Base) ||
                     (isa<Instruction>(After.Base) &&
                      !DT->dominates(cast<Instruction>(After.Base),
                                     Preheader->getTerminator()))))
    return false;

  const SCEV *Count = SE->getExitCount(L, Latch);
  if (isa<SCEVCouldNotCompute>(Count) || !Count->getType()->isIntegerTy(32))
    return false;

  for (PHINode &Phi : L->getHeader()->phis()) {
    if (!Phi.getType()->isPointerTy())
      continue;
    auto *AddRec = dyn_cast<SCEVAddRecExpr>(SE->getSCEV(&Phi));
    auto *PhiNext =
        dyn_cast<GetElementPtrInst>(Phi.getIncomingValueForBlock(Latch));
    if (!AddRec || AddRec->getLoop() != L || !AddRec->isAffine() || !PhiNext ||
        PhiNext->getPointerOperand() != &Phi || !neverRepeats(L, AddRec) ||
        !mustExecuteUBIfPoisonOnPathTo(&Phi, Latch->getTerminator(), DT))
      continue;

    const SCEV *End = cast<SCEVAddRecExpr>(AddRec->getPostIncExpr(*SE))
                          ->evaluateAtIteration(Count, *SE);

    // After the loop, an address made of the counter must be this pointer, and
    // the pointer must be a good one where the loop was left.
    DenseMap<Value *, Value *> Pointers;
    auto AddressOf = [&](Value *V) {
      return SE->getAddExpr(
          SE->getSCEV(After.Base),
          SE->getMulExpr(SE->getConstant(V->getType(), After.Size),
                         SE->getSCEV(V)));
    };
    auto SameAddress = [&](Instruction *I, Instruction *Where) {
      if (!mustExecuteUBIfPoisonOnPathTo(&Phi, Where, DT))
        return false;
      const SCEV *Address = AddressOf(I);
      for (Value *V : {cast<Value>(&Phi), cast<Value>(PhiNext)})
        if (SE->getMinusSCEV(Address, SE->getSCEV(V))->isZero()) {
          Pointers[I] = V;
          return true;
        }
      return false;
    };
    DenseMap<std::pair<Instruction *, Value *>, Value *> Others;
    bool Possible = true;
    for (PHINode *P : After.Phis)
      for (unsigned I = 0, E = P->getNumIncomingValues(); I != E; ++I) {
        Value *V = P->getIncomingValue(I);
        Instruction *From = P->getIncomingBlock(I)->getTerminator();
        if (auto *Base = dyn_cast_or_null<Instruction>(After.Base))
          Possible &= DT->dominates(Base, From);
        if (is_contained(After.Phis, V))
          continue;
        if (is_contained(After.Steps, V)) {
          if (After.Base)
            Possible &= SameAddress(cast<Instruction>(V), From);
          continue;
        }
        if (!After.Base || Others.count({From, V}))
          continue;
        // Another number: the base itself, the last value of the pointer, or
        // an address to compute where the number comes from, not in the loop.
        Value *&Other = Others[{From, V}];
        auto *C = dyn_cast<Constant>(V);
        if (C && C->isNullValue())
          Other = After.Base;
        else if ((From->getParent() == Latch ||
                  From->getParent()->getSinglePredecessor() == Latch) &&
                 SE->getMinusSCEV(AddressOf(V), End)->isZero())
          Other = PhiNext;
        else
          Possible &= !L->contains(From);
      }
    for (GetElementPtrInst *GEP : After.Addresses) {
      Value *V = GEP->getOperand(1);
      if (!is_contained(After.Steps, V))
        continue;
      Possible &= SameAddress(cast<Instruction>(V), GEP);
    }
    if (!Possible)
      continue;

    SCEVExpander Expander(*SE, "counter");
    if (!Expander.isSafeToExpand(End) ||
        Expander.isHighCostExpansion(End, L, SCEVCheapExpansionBudget, TTI,
                                     Preheader->getTerminator()))
      continue;

    LLVM_DEBUG(dbgs() << "Counter " << *Counter << "\n  is " << Phi
                      << "\n  until " << *End << "\n");
    Value *Last =
        Expander.expandCodeFor(End, Phi.getType(), Preheader->getTerminator());
    // The pointer may go out of its object at the end, where nothing used it.
    PhiNext->dropPoisonGeneratingFlags();
    IRBuilder<> Builder(Latch->getTerminator());
    bool Stays = L->contains(Branch->getSuccessor(0));
    Value *NewCond = Builder.CreateICmp(
        Stays ? ICmpInst::ICMP_NE : ICmpInst::ICMP_EQ, PhiNext, Last);
    Branch->setCondition(NewCond);

    if (After.Base) {
      for (PHINode *P : After.Phis) {
        Builder.SetInsertPoint(P);
        Pointers[P] =
            Builder.CreatePHI(Phi.getType(), P->getNumIncomingValues());
      }
      for (PHINode *P : After.Phis)
        for (unsigned I = 0, E = P->getNumIncomingValues(); I != E; ++I) {
          Value *V = P->getIncomingValue(I);
          Instruction *From = P->getIncomingBlock(I)->getTerminator();
          Value *New = Pointers.lookup(V);
          if (!New) {
            Value *&Other = Others[{From, V}];
            if (!Other) {
              Builder.SetInsertPoint(From);
              Other = Builder.CreateGEP(
                  ArrayType::get(Builder.getInt8Ty(), After.Size), After.Base,
                  V);
            }
            New = Other;
          }
          cast<PHINode>(Pointers[P])->addIncoming(New, P->getIncomingBlock(I));
        }
      for (GetElementPtrInst *GEP : After.Addresses)
        GEP->replaceAllUsesWith(Pointers.lookup(GEP->getOperand(1)));
    }

    // Nothing else reads the counter and what came from it.
    SE->forgetLoop(L);
    SmallVector<Instruction *, 8> Dead{Cond};
    append_range(Dead, After.Steps);
    append_range(Dead, After.Addresses);
    append_range(Dead, After.Phis);
    for (Instruction *I : Dead) {
      SE->forgetValue(I);
      salvageDebugInfo(*I);
      I->replaceAllUsesWith(PoisonValue::get(I->getType()));
    }
    for (Instruction *I : Dead)
      I->eraseFromParent();
    ++NumCounters;
    return true;
  }
  return false;
}

bool MipsLoopCounters::runOnFunction(Function &F) {
  const auto &TM = getAnalysis<TargetPassConfig>().getTM<MipsTargetMachine>();
  if (DisableLoopCounters || skipFunction(F) ||
      !TM.getSubtargetImpl(F)->isAllegrex())
    return false;
  DT = &getAnalysis<DominatorTreeWrapperPass>().getDomTree();
  SE = &getAnalysis<ScalarEvolutionWrapperPass>().getSE();
  TTI = &getAnalysis<TargetTransformInfoWrapperPass>().getTTI(F);
  bool Changed = false;
  for (Loop *L :
       getAnalysis<LoopInfoWrapperPass>().getLoopInfo().getLoopsInPreorder())
    Changed |= runOnLoop(L);
  return Changed;
}
