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
// The opposite too: a matrix that is only read or changed by its columns is four
// vectors. To put another column in a matrix whose old column is still of use,
// all of it would be copied first.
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
  bool splitVector(ShuffleVectorInst *Shuffle);
  bool splitLoad(LoadInst *Load);
  bool splitStore(StoreInst *Store);
  bool splitShuffle(ShuffleVectorInst *Shuffle);
  bool splitTransposed(IntrinsicInst *Call);
  bool foldTransposed(IntrinsicInst *Product);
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

static bool isMatrix(const Type *T) {
  auto *VT = dyn_cast<FixedVectorType>(T);
  return VT && VT->getNumElements() == 16 && VT->getElementType()->isFloatTy();
}
static bool isColumn(const Type *T) {
  auto *VT = dyn_cast<FixedVectorType>(T);
  return VT && VT->getNumElements() == 4 && VT->getElementType()->isFloatTy();
}

namespace {
/// A column of a matrix, or a vector of 4 with the index 0
struct ColumnOf {
  Value *V;
  unsigned Index;
  bool operator==(const ColumnOf &C) const {
    return V == C.V && Index == C.Index;
  }
};
} // namespace

/// The columns, one or two, that these numbers of a shuffle come from. Mask is
/// then for a shuffle of these. False if there are more.
static bool findColumns(const ShuffleVectorInst *Shuffle, ArrayRef<int> Lanes,
                        SmallVectorImpl<ColumnOf> &From,
                        SmallVectorImpl<int> &Mask) {
  Type *T = Shuffle->getOperand(0)->getType();
  if (!isMatrix(T) && !isColumn(T))
    return false;
  int N = cast<FixedVectorType>(T)->getNumElements();
  for (int M : Lanes) {
    if (M < 0) {
      Mask.push_back(-1);
      continue;
    }
    Value *V = Shuffle->getOperand(M / N);
    if (isa<UndefValue>(V)) {
      Mask.push_back(-1);
      continue;
    }
    ColumnOf C = {V, unsigned(M % N / 4)};
    unsigned Which = find(From, C) - From.begin();
    if (Which == 2)
      return false;
    if (Which == From.size())
      From.push_back(C);
    Mask.push_back(Which * 4 + M % 4);
  }
  return true;
}

/// Whether the numbers are one column, unchanged
static bool isWhole(ArrayRef<ColumnOf> From, ArrayRef<int> Mask) {
  return From.size() == 1 && all_of(enumerate(Mask), [](auto P) {
           return P.value() < 0 || P.value() == int(P.index());
         });
}

/// Go through the shuffles and the matrices made of columns, as long as they
/// have this column whole.
static ColumnOf findColumn(ColumnOf C) {
  for (unsigned Depth = 0; Depth != 16 && isMatrix(C.V->getType()); ++Depth) {
    if (auto *Call = dyn_cast<IntrinsicInst>(C.V)) {
      if (Call->getIntrinsicID() == Intrinsic::mips_vfpu_columns)
        return {Call->getArgOperand(C.Index), 0};
      break;
    }
    auto *Shuffle = dyn_cast<ShuffleVectorInst>(C.V);
    if (!Shuffle)
      break;
    SmallVector<ColumnOf, 2> From;
    SmallVector<int, 4> Mask;
    if (!findColumns(Shuffle, Shuffle->getShuffleMask().slice(C.Index * 4, 4),
                     From, Mask) ||
        !isWhole(From, Mask))
      break;
    C = From[0];
  }
  return C;
}

static Value *getColumn(ColumnOf C, IRBuilder<> &Builder) {
  C = findColumn(C);
  if (!isMatrix(C.V->getType()))
    return C.V;
  if (auto *K = dyn_cast<Constant>(C.V)) {
    SmallVector<Constant *, 4> Elements;
    for (unsigned I = 0; I != 4; ++I)
      Elements.push_back(K->getAggregateElement(C.Index * 4 + I));
    return ConstantVector::get(Elements);
  }
  int First = C.Index * 4;
  return Builder.CreateShuffleVector(C.V,
                                     {First, First + 1, First + 2, First + 3});
}

/// A part of a shuffle, from the columns that it needs
static Value *getPart(const ShuffleVectorInst *Shuffle, ArrayRef<int> Lanes,
                      IRBuilder<> &Builder) {
  SmallVector<ColumnOf, 2> From;
  SmallVector<int, 4> Mask;
  if (!findColumns(Shuffle, Lanes, From, Mask))
    llvm_unreachable("more than two columns");
  if (From.empty())
    return PoisonValue::get(
        FixedVectorType::get(Builder.getFloatTy(), Lanes.size()));
  Value *A = getColumn(From[0], Builder);
  if (Lanes.size() == 4 && isWhole(From, Mask))
    return A;
  Value *B = From.size() == 2 ? getColumn(From[1], Builder)
                              : PoisonValue::get(A->getType());
  return Builder.CreateShuffleVector(A, B, Mask);
}

static Value *fromColumns(const ShuffleVectorInst *Shuffle,
                          IRBuilder<> &Builder) {
  SmallVector<Value *, 4> Args;
  for (unsigned C = 0; C != 4; ++C)
    Args.push_back(
        getPart(Shuffle, Shuffle->getShuffleMask().slice(C * 4, 4), Builder));
  return Builder.CreateIntrinsic(Intrinsic::mips_vfpu_columns, {}, Args);
}

namespace {
/// Where the four numbers of a column come from: a null value for a number that
/// does not matter
struct Sources {
  Value *V[4];
  int Lane[4];
  SmallVector<Value *, 4> getValues() const {
    SmallVector<Value *, 4> Values;
    for (Value *Of : V)
      if (Of && !is_contained(Values, Of))
        Values.push_back(Of);
    return Values;
  }
};
} // namespace

/// Go through what makes this value, for the numbers that come from it.
static bool goThrough(Value *V, Sources &S) {
  Sources New = S;
  for (unsigned I = 0; I != 4; ++I) {
    if (S.V[I] != V)
      continue;
    if (auto *Shuffle = dyn_cast<ShuffleVectorInst>(V)) {
      int N = cast<FixedVectorType>(Shuffle->getOperand(0)->getType())
                  ->getNumElements();
      int M = Shuffle->getMaskValue(S.Lane[I]);
      New.V[I] = M < 0 ? nullptr : Shuffle->getOperand(M / N);
      New.Lane[I] = M < 0 ? 0 : M % N;
      if (New.V[I] && isa<UndefValue>(New.V[I]))
        New.V[I] = nullptr;
    } else if (auto *Insert = dyn_cast<InsertElementInst>(V)) {
      auto *Index = dyn_cast<ConstantInt>(Insert->getOperand(2));
      if (!Index || Index->getZExtValue() == uint64_t(S.Lane[I]))
        return false;
      New.V[I] = Insert->getOperand(0);
    } else if (auto *Call = dyn_cast<IntrinsicInst>(V);
               Call && Call->getIntrinsicID() == Intrinsic::mips_vfpu_columns) {
      New.V[I] = Call->getArgOperand(S.Lane[I] / 4);
      New.Lane[I] = S.Lane[I] % 4;
    } else {
      return false;
    }
  }
  S = New;
  return true;
}

/// Whether one move, or one with a few numbers, makes the column: from one
/// value, or from a column of each of two
static bool isSimple(const Sources &S) {
  SmallVector<Value *, 4> Values = S.getValues();
  if (Values.size() > 2)
    return false;
  for (Value *V : Values) {
    if (!isMatrix(V->getType()) && !isColumn(V->getType()))
      return false;
    int Column = -1;
    for (unsigned I = 0; I != 4 && Values.size() == 2; ++I) {
      if (S.V[I] != V)
        continue;
      if (Column >= 0 && Column != S.Lane[I] / 4)
        return false;
      Column = S.Lane[I] / 4;
    }
  }
  return true;
}

/// Whether the numbers are a row of a matrix
static bool isRow(const Sources &S) {
  SmallVector<Value *, 4> Values = S.getValues();
  if (Values.size() != 1 || !isMatrix(Values[0]->getType()))
    return false;
  int Row = -1;
  for (int I = 0; I != 4; ++I) {
    if (!S.V[I])
      continue;
    if (S.Lane[I] / 4 != I || (Row >= 0 && Row != S.Lane[I] % 4))
      return false;
    Row = S.Lane[I] % 4;
  }
  return true;
}

/// Matrices are often made through vectors of 8 numbers, which are no register:
/// all of their numbers would be moved one by one. Find the columns that they
/// come from. A row that becomes a column is the same.
bool MipsVFPUMatrices::splitVector(ShuffleVectorInst *Shuffle) {
  unsigned Count = isMatrix(Shuffle->getType()) ? 4 : 1;
  Type *From = Shuffle->getOperand(0)->getType();
  bool Needed = !isMatrix(From) && !isColumn(From);
  if (Count == 1 && !Needed)
    return false;
  // Vectors of 3 numbers, and what makes a matrix of 3x3 ones, are not here.
  SmallVector<Sources, 4> Best;
  bool Rows = false, Columns = false;
  for (unsigned C = 0; C != Count; ++C) {
    Sources S;
    for (unsigned I = 0; I != 4; ++I) {
      S.V[I] = Shuffle;
      S.Lane[I] = C * 4 + I;
    }
    Sources Found;
    unsigned FoundValues = ~0u;
    for (unsigned Depth = 0; Depth != 16; ++Depth) {
      bool Changed = false;
      for (Value *V : S.getValues()) {
        bool Through = goThrough(V, S);
        Changed |= Through;
        if (Through)
          Needed |= !isMatrix(V->getType()) && !isColumn(V->getType());
      }
      if (!Changed)
        break;
      unsigned Values = S.getValues().size();
      if (isSimple(S) && Values <= FoundValues) {
        Found = S;
        FoundValues = Values;
      }
    }
    if (FoundValues == ~0u)
      return false;
    if (FoundValues && isRow(Found))
      Rows = true;
    else if (FoundValues)
      Columns = true;
    Best.push_back(Found);
  }
  if (!Needed && !(Rows && Columns))
    return false;

  IRBuilder<> Builder(Shuffle);
  SmallVector<Value *, 4> Args;
  for (const Sources &S : Best) {
    SmallVector<Value *, 4> Values = S.getValues();
    int Mask[4];
    if (Values.empty()) {
      Args.push_back(
          PoisonValue::get(FixedVectorType::get(Builder.getFloatTy(), 4)));
      continue;
    }
    Value *Parts[2] = {Values[0], nullptr};
    if (Values.size() == 2) {
      for (unsigned K = 0; K != 2; ++K) {
        unsigned I = find(S.V, Values[K]) - std::begin(S.V);
        Parts[K] = getColumn({Values[K], unsigned(S.Lane[I] / 4)}, Builder);
      }
    }
    bool Whole = Values.size() == 1 && isColumn(Values[0]->getType());
    for (int I = 0; I != 4; ++I) {
      if (!S.V[I])
        Mask[I] = -1;
      else if (Values.size() == 1)
        Mask[I] = S.Lane[I];
      else
        Mask[I] = S.Lane[I] % 4 + (S.V[I] == Values[1] ? 4 : 0);
      Whole &= Mask[I] < 0 || Mask[I] == I;
    }
    if (Whole)
      Args.push_back(Values[0]);
    else
      Args.push_back(Builder.CreateShuffleVector(
          Parts[0], Parts[1] ? Parts[1] : PoisonValue::get(Parts[0]->getType()),
          Mask));
  }
  Value *New =
      Count == 1
          ? Args[0]
          : Builder.CreateIntrinsic(Intrinsic::mips_vfpu_columns, {}, Args);
  Shuffle->replaceAllUsesWith(New);
  RecursivelyDeleteTriviallyDeadInstructions(Shuffle);
  return true;
}

/// Read each column by itself, when nothing needs all the matrix.
bool MipsVFPUMatrices::splitLoad(LoadInst *Load) {
  if (!Load->isSimple() || Load->use_empty())
    return false;
  bool Changes = false;
  for (User *U : Load->users()) {
    if (auto *Extract = dyn_cast<ExtractElementInst>(U)) {
      auto *Index = dyn_cast<ConstantInt>(Extract->getIndexOperand());
      if (!Index || Index->getZExtValue() >= 16)
        return false;
      continue;
    }
    auto *Shuffle = dyn_cast<ShuffleVectorInst>(U);
    if (!Shuffle)
      return false;
    ArrayRef<int> Mask = Shuffle->getShuffleMask();
    if (Mask.size() > 4 && !isMatrix(Shuffle->getType()))
      return false;
    Changes |= Mask.size() == 16 || any_of(Shuffle->users(), [](User *Of) {
                 auto *Call = dyn_cast<IntrinsicInst>(Of);
                 return Call &&
                        Call->getIntrinsicID() == Intrinsic::mips_vfpu_columns;
               });
    for (unsigned C = 0; C < Mask.size(); C += 4) {
      SmallVector<ColumnOf, 2> From;
      SmallVector<int, 4> Part;
      if (!findColumns(Shuffle, Mask.slice(C, std::min<size_t>(4, Mask.size())),
                       From, Part))
        return false;
    }
  }
  if (!Changes)
    return false;

  IRBuilder<> Builder(Load);
  Type *Column = FixedVectorType::get(Builder.getFloatTy(), 4);
  SmallVector<Value *, 4> Args;
  for (unsigned C = 0; C != 4; ++C) {
    LoadInst *Part = Builder.CreateAlignedLoad(
        Column, Builder.CreateConstInBoundsGEP1_32(
                    Builder.getInt8Ty(), Load->getPointerOperand(), C * 16),
        commonAlignment(Load->getAlign(), C * 16));
    Part->setMetadata(LLVMContext::MD_tbaa,
                      Load->getMetadata(LLVMContext::MD_tbaa));
    Args.push_back(Part);
  }
  // For findColumn; it goes away with its last use.
  Value *All = Builder.CreateIntrinsic(Intrinsic::mips_vfpu_columns, {}, Args);
  Load->replaceAllUsesWith(All);
  Load->eraseFromParent();
  for (User *U : make_early_inc_range(All->users())) {
    auto *I = cast<Instruction>(U);
    Builder.SetInsertPoint(I);
    Value *New;
    if (auto *Extract = dyn_cast<ExtractElementInst>(I)) {
      unsigned Index =
          cast<ConstantInt>(Extract->getIndexOperand())->getZExtValue();
      New = Builder.CreateExtractElement(Args[Index / 4], uint64_t(Index % 4));
    } else {
      auto *Shuffle = cast<ShuffleVectorInst>(I);
      New = isMatrix(I->getType())
                ? fromColumns(Shuffle, Builder)
                : getPart(Shuffle, Shuffle->getShuffleMask(), Builder);
    }
    I->replaceAllUsesWith(New);
    // It may have the matrix twice.
    I->dropAllReferences();
    I->eraseFromParent();
  }
  RecursivelyDeleteTriviallyDeadInstructions(All);
  return true;
}

/// Write each column by itself, when some come from elsewhere: they need not go
/// in the same matrix.
bool MipsVFPUMatrices::splitStore(StoreInst *Store) {
  Value *V = Store->getValueOperand();
  if (!Store->isSimple() || !isMatrix(V->getType()) || !V->hasOneUse())
    return false;
  bool Kept = false;
  for (unsigned C = 0; C != 4; ++C) {
    ColumnOf From = findColumn({V, C});
    if (From.V == V || isa<UndefValue>(From.V))
      return false;
    // A constant with a few other numbers is made in the matrix.
    Kept |= isMatrix(From.V->getType())
                ? !isa<Constant, InsertElementInst>(From.V)
                : isa<LoadInst>(From.V) ||
                      (isa<ShuffleVectorInst>(From.V) &&
                       isMatrix(cast<ShuffleVectorInst>(From.V)
                                    ->getOperand(0)
                                    ->getType()));
  }
  if (!Kept)
    return false;
  IRBuilder<> Builder(Store);
  for (unsigned C = 0; C != 4; ++C) {
    StoreInst *Part = Builder.CreateAlignedStore(
        getColumn({V, C}, Builder),
        Builder.CreateConstInBoundsGEP1_32(Builder.getInt8Ty(),
                                           Store->getPointerOperand(), C * 16),
        commonAlignment(Store->getAlign(), C * 16));
    Part->setMetadata(LLVMContext::MD_tbaa,
                      Store->getMetadata(LLVMContext::MD_tbaa));
  }
  Store->eraseFromParent();
  RecursivelyDeleteTriviallyDeadInstructions(V);
  return true;
}

/// The columns of a matrix that are kept, without the others: when these are of
/// no use elsewhere, the new matrix can then be in the same registers.
bool MipsVFPUMatrices::splitShuffle(ShuffleVectorInst *Shuffle) {
  Value *Base = nullptr;
  unsigned Kept = 0;
  for (unsigned C = 0; C != 4; ++C) {
    SmallVector<ColumnOf, 2> From;
    SmallVector<int, 4> Mask;
    if (!findColumns(Shuffle, Shuffle->getShuffleMask().slice(C * 4, 4), From,
                     Mask) ||
        !isWhole(From, Mask))
      return false;
    ColumnOf Of = From[0];
    if (isMatrix(Of.V->getType()) && !isa<Constant>(Of.V) && Of.Index == C &&
        (!Base || Base == Of.V)) {
      Base = Of.V;
      Kept |= 1u << C;
    }
  }
  if (!Base || Kept == 15)
    return false;
  bool Others = false;
  for (User *U : Base->users()) {
    if (U == Shuffle)
      continue;
    Others = true;
    // Submatrices of 3x3 numbers read three columns too.
    auto *Other = dyn_cast<ShuffleVectorInst>(U);
    if (!Other || Other->getOperand(0)->getType() != Base->getType())
      return false;
    for (int M : Other->getShuffleMask())
      if (M >= 0 && Other->getOperand(M / 16) == Base &&
          !(Kept >> (M % 16 / 4) & 1))
        return false;
  }
  if (!Others)
    return false;
  IRBuilder<> Builder(Shuffle);
  Value *New = fromColumns(Shuffle, Builder);
  New->takeName(Shuffle);
  Shuffle->replaceAllUsesWith(New);
  RecursivelyDeleteTriviallyDeadInstructions(Shuffle);
  return true;
}

/// The columns of a transposed matrix are the rows of the matrix, and its 3x3
/// numbers those of the matrix, transposed, which the products can read.
bool MipsVFPUMatrices::splitTransposed(IntrinsicInst *Call) {
  static const int Three[] = {0, 1, 2, 4, 5, 6, 8, 9, 10};
  if (Call->use_empty())
    return false;
  for (User *U : Call->users()) {
    auto *Shuffle = dyn_cast<ShuffleVectorInst>(U);
    if (!Shuffle || Shuffle->getOperand(0) != Call ||
        !isa<UndefValue>(Shuffle->getOperand(1)))
      return false;
    ArrayRef<int> Mask = Shuffle->getShuffleMask();
    if (Mask == ArrayRef(Three))
      continue;
    if ((Mask.size() != 3 && Mask.size() != 4) || Mask[0] < 0 || Mask[0] % 4)
      return false;
    for (unsigned I = 1; I != Mask.size(); ++I)
      if (Mask[I] != Mask[0] + int(I))
        return false;
  }
  Value *Matrix = Call->getArgOperand(0);
  IRBuilder<> Builder(Call);
  for (User *U : make_early_inc_range(Call->users())) {
    auto *Shuffle = cast<ShuffleVectorInst>(U);
    ArrayRef<int> Mask = Shuffle->getShuffleMask();
    Builder.SetInsertPoint(Shuffle);
    Value *New;
    if (Mask.size() == 9) {
      New = Builder.CreateIntrinsic(
          Intrinsic::mips_vfpu_vmtrn_t,
          {FixedVectorType::get(Builder.getFloatTy(), 9)},
          {Builder.CreateShuffleVector(Matrix, ArrayRef(Three))});
    } else {
      SmallVector<int, 4> Row;
      for (unsigned I = 0; I != Mask.size(); ++I)
        Row.push_back(Mask[0] / 4 + I * 4);
      New = Builder.CreateShuffleVector(Matrix, Row);
    }
    Shuffle->replaceAllUsesWith(New);
    Shuffle->eraseFromParent();
  }
  Call->eraseFromParent();
  return true;
}

static bool isProduct(const Instruction &I) {
  auto *Call = dyn_cast<IntrinsicInst>(&I);
  if (!Call)
    return false;
  switch (Call->getIntrinsicID()) {
  case Intrinsic::mips_vfpu_vmmul_p:
  case Intrinsic::mips_vfpu_vmmul_t:
  case Intrinsic::mips_vfpu_vmmul_q:
  case Intrinsic::mips_vfpu_vtfm2_p:
  case Intrinsic::mips_vfpu_vtfm3_t:
  case Intrinsic::mips_vfpu_vtfm4_q:
  case Intrinsic::mips_vfpu_vhtfm2_p:
  case Intrinsic::mips_vfpu_vhtfm3_t:
  case Intrinsic::mips_vfpu_vhtfm4_q:
    return true;
  default:
    return false;
  }
}

/// The products read a transposed matrix as well as another.
bool MipsVFPUMatrices::foldTransposed(IntrinsicInst *Product) {
  bool Changed = false;
  for (unsigned I = 0; I != 2; ++I) {
    auto *Call = dyn_cast<IntrinsicInst>(Product->getArgOperand(I));
    if (!Call)
      continue;
    Intrinsic::ID ID = Call->getIntrinsicID();
    if (ID != Intrinsic::mips_vfpu_vmtrn_p &&
        ID != Intrinsic::mips_vfpu_vmtrn_t &&
        ID != Intrinsic::mips_vfpu_vmtrn_q)
      continue;
    // The vector of vtfm4 can have the size of a matrix of 2x2, not that of its
    // own.
    if (I == 1 && Product->getType() != Product->getArgOperand(0)->getType())
      continue;
    auto *Flags = cast<ConstantInt>(Product->getArgOperand(2));
    Product->setArgOperand(I, Call->getArgOperand(0));
    Product->setArgOperand(
        2, ConstantInt::get(Flags->getType(), Flags->getZExtValue() ^ (1 << I)));
    if (Call->use_empty())
      Call->eraseFromParent();
    Changed = true;
  }
  return Changed;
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

  // Then the matrices that are columns
  auto Split = [&](auto Find, auto Do) {
    Work.clear();
    for (Instruction &I : instructions(F))
      if (Find(I) && DT->isReachableFromEntry(I.getParent()))
        Work.push_back(&I);
    for (WeakTrackingVH &Handle : Work)
      if (auto *I = dyn_cast_or_null<Instruction>(Handle))
        Changed |= Do(I);
  };
  Split(
      [](Instruction &I) {
        return isa<ShuffleVectorInst>(I) &&
               (isMatrix(I.getType()) || isColumn(I.getType()));
      },
      [&](Instruction *I) { return splitVector(cast<ShuffleVectorInst>(I)); });
  Split([](Instruction &I) { return isa<LoadInst>(I) && isMatrix(I.getType()); },
        [&](Instruction *I) { return splitLoad(cast<LoadInst>(I)); });
  // A store can keep a transposed matrix whole, and the other way round.
  for (unsigned Turn = 0; Turn != 2; ++Turn) {
    Split(
        [](Instruction &I) {
          auto *Call = dyn_cast<IntrinsicInst>(&I);
          return Call && Call->getIntrinsicID() == Intrinsic::mips_vfpu_vmtrn_q;
        },
        [&](Instruction *I) {
          return splitTransposed(cast<IntrinsicInst>(I));
        });
    if (Turn == 0)
      Split([](Instruction &I) { return isa<StoreInst>(I); },
            [&](Instruction *I) { return splitStore(cast<StoreInst>(I)); });
  }
  Split([](Instruction &I) { return isProduct(I); },
        [&](Instruction *I) { return foldTransposed(cast<IntrinsicInst>(I)); });
  Split(
      [](Instruction &I) {
        return isa<ShuffleVectorInst>(I) && isMatrix(I.getType());
      },
      [&](Instruction *I) {
        return splitShuffle(cast<ShuffleVectorInst>(I));
      });
  return Changed;
}
