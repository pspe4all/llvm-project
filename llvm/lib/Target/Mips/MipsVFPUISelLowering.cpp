//===- MipsVFPUISelLowering.cpp - DAG lowering for the VFPU ---------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The vectors of 2, 3 and 4 numbers and the matrices of 3x3 and 4x4 numbers of
// the VFPU. A single number in the VFPU is a v1f32.
//
//===----------------------------------------------------------------------===//

#include "MCTargetDesc/MipsVFPU.h"
#include "MipsSEISelLowering.h"
#include "MipsSelectionDAGInfo.h"
#include "MipsSubtarget.h"
#include "llvm/CodeGen/SelectionDAG.h"
#include "llvm/IR/IntrinsicsMips.h"

using namespace llvm;

static const MVT VFPUVectors[] = {MVT::v2f32, MVT::v3f32, MVT::v4f32};
static const MVT VFPUIntVectors[] = {MVT::v2i32, MVT::v3i32, MVT::v4i32};

/// A vector of 2, 3 or 4 floats
static bool isFloatVector(EVT VT) {
  return VT == MVT::v2f32 || VT == MVT::v3f32 || VT == MVT::v4f32;
}

static bool isVFPUType(EVT VT) {
  if (!VT.isSimple())
    return false;
  switch (VT.getSimpleVT().SimpleTy) {
  case MVT::v1f32:
  case MVT::v2f32:
  case MVT::v3f32:
  case MVT::v4f32:
  case MVT::v2i32:
  case MVT::v3i32:
  case MVT::v4i32:
  case MVT::v9f32:
  case MVT::v16f32:
  case MVT::v16i32:
    return true;
  default:
    return false;
  }
}

static bool isMatrix(EVT VT) {
  return VT == MVT::v9f32 || VT == MVT::v16f32 || VT == MVT::v16i32;
}

/// The column of a matrix
static MVT getColumnType(MVT VT) {
  return VT == MVT::v9f32    ? MVT::v3f32
         : VT == MVT::v16f32 ? MVT::v4f32
                             : MVT::v4i32;
}

/// Where a number of a vector or of a matrix is in its register
static unsigned getLane(EVT VT, unsigned Index) {
  static const unsigned Lanes[4][4] = {
      {Mips::vs00, Mips::vs01, Mips::vs02, Mips::vs03},
      {Mips::vs10, Mips::vs11, Mips::vs12, Mips::vs13},
      {Mips::vs20, Mips::vs21, Mips::vs22, Mips::vs23},
      {Mips::vs30, Mips::vs31, Mips::vs32, Mips::vs33}};
  unsigned Rows = VT == MVT::v9f32 ? 3 : 4;
  return Lanes[Index / Rows][Index % Rows];
}

/// One of four opcodes, for a vector
static unsigned bySize(EVT VT, unsigned S, unsigned P, unsigned T, unsigned Q) {
  switch (VT.getVectorNumElements()) {
  case 1:
    return S;
  case 2:
    return P;
  case 3:
    return T;
  default:
    assert(VT.getVectorNumElements() == 4 && "not a vector");
    return Q;
  }
}
#define BY_SIZE(VT, OP)                                                        \
  bySize(VT, Mips::OP##_S, Mips::OP##_P, Mips::OP##_T, Mips::OP##_Q)
#define BY_SIZE_2(VT, OP)                                                      \
  bySize(VT, 0, Mips::OP##_P, Mips::OP##_T, Mips::OP##_Q)

void MipsSETargetLowering::addVFPUTypes() {
  addRegisterClass(MVT::v1f32, &Mips::VFPR_SRegClass);
  for (MVT VT : {MVT::v2f32, MVT::v2i32})
    addRegisterClass(VT, &Mips::VFPR_PRegClass);
  for (MVT VT : {MVT::v3f32, MVT::v3i32})
    addRegisterClass(VT, &Mips::VFPR_TRegClass);
  for (MVT VT : {MVT::v4f32, MVT::v4i32})
    addRegisterClass(VT, &Mips::VFPR_QRegClass);
  addRegisterClass(MVT::v9f32, &Mips::VFPR_M3RegClass);
  for (MVT VT : {MVT::v16f32, MVT::v16i32})
    addRegisterClass(VT, &Mips::VFPR_M4RegClass);

  for (MVT VT0 : MVT::fixedlen_vector_valuetypes())
    for (MVT VT1 : MVT::fixedlen_vector_valuetypes()) {
      setTruncStoreAction(VT0, VT1, Expand);
      setLoadExtAction(ISD::SEXTLOAD, VT0, VT1, Expand);
      setLoadExtAction(ISD::ZEXTLOAD, VT0, VT1, Expand);
      setLoadExtAction(ISD::EXTLOAD, VT0, VT1, Expand);
    }

  for (MVT VT : {MVT::v1f32, MVT::v2f32, MVT::v3f32, MVT::v4f32, MVT::v2i32,
                 MVT::v3i32, MVT::v4i32, MVT::v9f32, MVT::v16f32,
                 MVT::v16i32}) {
    for (unsigned Opc = 0; Opc < ISD::BUILTIN_OP_END; ++Opc)
      setOperationAction(Opc, VT, Expand);
    setOperationAction({ISD::LOAD, ISD::STORE, ISD::BITCAST, ISD::UNDEF,
                        ISD::POISON, ISD::FREEZE, ISD::SELECT},
                       VT, Legal);
    setOperationAction({ISD::BUILD_VECTOR, ISD::EXTRACT_VECTOR_ELT,
                        ISD::INSERT_VECTOR_ELT, ISD::SCALAR_TO_VECTOR,
                        ISD::EXTRACT_SUBVECTOR, ISD::INSERT_SUBVECTOR,
                        ISD::CONCAT_VECTORS, ISD::VECTOR_SHUFFLE},
                       VT, Custom);
  }
  for (MVT VT : {MVT::v1f32, MVT::v2f32, MVT::v3f32, MVT::v4f32}) {
    setOperationAction({ISD::FADD, ISD::FSUB, ISD::FMUL, ISD::FDIV, ISD::FNEG,
                        ISD::FABS},
                       VT, Legal);
    setOperationAction({ISD::FMINNUM, ISD::FMAXNUM, ISD::FSQRT}, VT, Custom);
    if (VT != MVT::v1f32)
      setOperationAction(ISD::FDIV, VT, Custom);
  }
  for (MVT VT : VFPUVectors)
    // The type of SETCC here is the one of what is compared.
    setOperationAction({ISD::VSELECT, ISD::VECREDUCE_FADD, ISD::SETCC}, VT,
                       Custom);
  for (MVT VT : VFPUIntVectors) {
    setOperationAction(ISD::VSELECT, VT, Custom);
    setOperationAction({ISD::FP_TO_SINT, ISD::SINT_TO_FP}, VT, Legal);
  }
  // Column by column
  for (MVT VT : {MVT::v9f32, MVT::v16f32})
    setOperationAction({ISD::FADD, ISD::FSUB, ISD::FMUL, ISD::FDIV, ISD::FNEG,
                        ISD::FABS},
                       VT, Custom);

  // vcmp has all the conditions that are false for a number that is not one, and
  // the opposite of the equality. The others are the opposite of one of these.
  for (MVT VT : VFPUVectors)
    for (ISD::CondCode CC : {ISD::SETO, ISD::SETUO, ISD::SETONE, ISD::SETUEQ})
      setCondCodeAction(CC, VT, Expand);

  setTargetDAGCombine(
      {ISD::FMUL, ISD::BITCAST, ISD::BUILD_VECTOR, ISD::VSELECT, ISD::SELECT,
       ISD::VECTOR_SHUFFLE, ISD::INSERT_VECTOR_ELT});
}

//===----------------------------------------------------------------------===//
// Parts of registers
//===----------------------------------------------------------------------===//

/// The part of a register that has these numbers of it, in this order, as a
/// vector of the type VT; 0 if there is none.
static unsigned findSubRegister(const TargetRegisterInfo &TRI,
                                const TargetRegisterClass *From, EVT FromVT,
                                const TargetRegisterClass *To, EVT VT,
                                ArrayRef<int> Lanes) {
  if (Lanes.size() < 2)
    return 0;
  for (unsigned Index = 1, E = TRI.getNumSubRegIndices(); Index != E; ++Index) {
    if (!TRI.getMatchingSuperRegClass(From, To, Index))
      continue;
    bool Same = true;
    for (auto [I, Lane] : enumerate(Lanes))
      if (Lane >= 0 && TRI.composeSubRegIndices(Index, getLane(VT, I)) !=
                           getLane(FromVT, Lane)) {
        Same = false;
        break;
      }
    if (Same)
      return Index;
  }
  return 0;
}

static SDValue getUndef(SelectionDAG &DAG, const SDLoc &DL, EVT VT) {
  return SDValue(DAG.getMachineNode(TargetOpcode::IMPLICIT_DEF, DL, VT), 0);
}

static SDValue getConstant(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                           ArrayRef<SDValue> Elements);

/// An f32 or an i32 as a number in the VFPU, and the opposite
static SDValue toVFPU(SelectionDAG &DAG, const SDLoc &DL, SDValue V) {
  if (V.getValueType() == MVT::v1f32)
    return V;
  if (isa<ConstantFPSDNode>(V))
    return getConstant(DAG, DL, MVT::v1f32, V);
  return DAG.getNode(ISD::BITCAST, DL, MVT::v1f32, V);
}
static SDValue fromVFPU(SelectionDAG &DAG, const SDLoc &DL, SDValue V, EVT VT) {
  return DAG.getNode(ISD::BITCAST, DL, VT, V);
}

static SDValue extractLane(SelectionDAG &DAG, const SDLoc &DL, SDValue V,
                           unsigned Index) {
  if (V.getValueType() == MVT::v1f32)
    return V;
  return DAG.getTargetExtractSubreg(getLane(V.getValueType(), Index), DL,
                                    MVT::v1f32, V);
}

/// A register from its parts
static SDValue getSequence(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                           ArrayRef<SDValue> Parts,
                           ArrayRef<unsigned> Indices) {
  const TargetLowering &TLI = DAG.getTargetLoweringInfo();
  const TargetRegisterClass *RC = TLI.getRegClassFor(VT.getSimpleVT());
  SmallVector<SDValue, 33> Ops{
      DAG.getTargetConstant(RC->getID(), DL, MVT::i32)};
  for (auto [Part, Index] : zip_equal(Parts, Indices)) {
    if (Part.isUndef() ||
        (Part.isMachineOpcode() &&
         Part.getMachineOpcode() == TargetOpcode::IMPLICIT_DEF))
      continue;
    Ops.push_back(Part);
    Ops.push_back(DAG.getTargetConstant(Index, DL, MVT::i32));
  }
  if (Ops.size() == 1)
    return getUndef(DAG, DL, VT);
  return SDValue(
      DAG.getMachineNode(TargetOpcode::REG_SEQUENCE, DL, VT, Ops), 0);
}

static SDValue buildFromLanes(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                              ArrayRef<SDValue> Lanes) {
  SmallVector<unsigned, 16> Indices;
  for (unsigned I = 0, E = Lanes.size(); I != E; ++I)
    Indices.push_back(getLane(VT, I));
  return getSequence(DAG, DL, VT, Lanes, Indices);
}

static ArrayRef<unsigned> getColumns(MVT VT) {
  static const unsigned Quads[] = {Mips::vqc0, Mips::vqc1, Mips::vqc2,
                                   Mips::vqc3};
  static const unsigned Triples[] = {Mips::vtc00, Mips::vtc10, Mips::vtc20};
  if (VT == MVT::v9f32)
    return Triples;
  return Quads;
}

/// The columns or the rows of a matrix
static ArrayRef<unsigned> getLines(MVT VT, bool Rows) {
  static const unsigned Quads[] = {Mips::vqr0, Mips::vqr1, Mips::vqr2,
                                   Mips::vqr3};
  static const unsigned Triples[] = {Mips::vtr00, Mips::vtr01, Mips::vtr02};
  if (!Rows)
    return getColumns(VT);
  if (VT == MVT::v9f32)
    return Triples;
  return Quads;
}

/// A move with a prefix for the source
static SDValue getMove(SelectionDAG &DAG, const SDLoc &DL, SDValue V,
                       unsigned Prefix) {
  EVT VT = V.getValueType();
  return SDValue(
      DAG.getMachineNode(BY_SIZE(VT, PseudoVMOV), DL, VT, V,
                         DAG.getTargetConstant(Prefix, DL, MVT::i32),
                         DAG.getTargetConstant(MipsVFPU::NoTargetPrefix, DL,
                                               MVT::i32)),
      0);
}

//===----------------------------------------------------------------------===//
// Constants
//===----------------------------------------------------------------------===//

/// The bits of a prefix that put a constant in the first place; 0 if it has none
static unsigned getPrefixConstant(uint32_t Bits) {
  static const uint32_t Constants[] = {
      0x00000000, 0x3F800000, 0x40000000, 0x3F000000,  // 0, 1, 2, 1/2
      0x40400000, 0x3EAAAAAB, 0x3E800000, 0x3E2AAAAB}; // 3, 1/3, 1/4, 1/6
  const uint32_t *Found = find(Constants, Bits & 0x7FFFFFFF);
  if (Found == std::end(Constants))
    return 0;
  unsigned I = Found - Constants;
  return (I & 3) | I >> 2 << 8 | 1 << 12 | Bits >> 31 << 16;
}

/// Constants that have an instruction
static SDValue lowerConstant(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                             ArrayRef<std::optional<uint32_t>> Values) {
  auto All = [&](uint32_t Bits) {
    return all_of(Values, [&](auto &V) { return !V || *V == Bits; });
  };
  auto Get = [&](unsigned Opcode, EVT Type, ArrayRef<SDValue> Ops = {}) {
    return SDValue(DAG.getMachineNode(Opcode, DL, Type, Ops), 0);
  };
  if (isMatrix(VT)) {
    bool Is3 = VT == MVT::v9f32;
    if (All(0))
      return Get(Is3 ? Mips::PseudoVMZERO_T : Mips::PseudoVMZERO_Q, VT);
    if (All(0x3F800000))
      return Get(Is3 ? Mips::PseudoVMONE_T : Mips::PseudoVMONE_Q, VT);
    unsigned Next = Is3 ? 4 : 5;
    bool Identity = true;
    for (auto [I, V] : enumerate(Values))
      if (V && *V != (I % Next ? 0u : 0x3F800000u))
        Identity = false;
    if (Identity)
      return Get(Is3 ? Mips::PseudoVMIDT_T : Mips::PseudoVMIDT_Q, VT);
    return SDValue();
  }
  if (All(0))
    return Get(BY_SIZE(VT, VZERO), VT);
  if (All(0x3F800000))
    return Get(BY_SIZE(VT, VONE), VT);

  if (VT == MVT::v1f32) {
    APFloat Value(APFloat::IEEEsingle(), APInt(32, *Values[0]));
    // An integer that is a NaN must keep its bits.
    if (Value.isNaN())
      return SDValue();
    bool Lost;
    APFloat Half = Value;
    Half.convert(APFloat::IEEEhalf(), APFloat::rmNearestTiesToEven, &Lost);
    if (!Lost && !Half.isDenormal())
      return Get(Mips::VFIM_S, VT,
                 DAG.getTargetConstant(Half.bitcastToAPInt().getZExtValue(), DL,
                                       MVT::i32));
    // What vcst gives, from 1
    static const uint32_t Constants[] = {
        0x7F7FFFFF, 0x3FB504F3, 0x3F3504F3, 0x3F906EBB, 0x3F22F983,
        0x3EA2F983, 0x3F490FDB, 0x3FC90FDB, 0x40490FDB, 0x402DF854,
        0x3FB8AA3B, 0x3EDE5BD9, 0x3F317218, 0x40135D8E, 0x40C90FDB,
        0x3F060A92, 0x3E9A209B, 0x40549A78, 0x3F5DB3D7};
    const uint32_t *Found = find(Constants, *Values[0]);
    if (Found != std::end(Constants))
      return Get(Mips::VCST_S, VT,
                 DAG.getTargetConstant(Found - Constants + 1, DL, MVT::i32));
    return SDValue();
  }

  unsigned Prefix = MipsVFPU::NoSourcePrefix;
  for (auto [I, V] : enumerate(Values)) {
    if (!V)
      continue;
    unsigned C = getPrefixConstant(*V);
    if (!C)
      return SDValue();
    Prefix &= ~(3u << 2 * I);
    Prefix |= (C & 3) << 2 * I | (C & ~3u) << I;
  }
  return getMove(DAG, DL, getUndef(DAG, DL, VT), Prefix);
}

/// A constant, at once: later, its numbers may be ones that are in memory.
static SDValue getConstant(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                           ArrayRef<SDValue> Elements) {
  SmallVector<std::optional<uint32_t>, 16> Values;
  SmallVector<Constant *, 16> Numbers;
  for (SDValue Element : Elements) {
    auto *C = dyn_cast<ConstantFPSDNode>(Element);
    if (!C) {
      assert(Element.isUndef() && "not a constant");
      Values.push_back(std::nullopt);
      Numbers.push_back(PoisonValue::get(Type::getFloatTy(*DAG.getContext())));
      continue;
    }
    Values.push_back(C->getValueAPF().bitcastToAPInt().getZExtValue());
    Numbers.push_back(const_cast<ConstantFP *>(C->getConstantFPValue()));
  }
  if (all_of(Values, [](auto &V) { return !V; }))
    return getUndef(DAG, DL, VT);
  if (SDValue V = lowerConstant(DAG, DL, VT, Values))
    return V;
  const TargetLowering &TLI = DAG.getTargetLoweringInfo();
  Align Alignment(VT == MVT::v1f32 ? 4 : 16);
  SDValue Address =
      DAG.getConstantPool(ConstantVector::get(Numbers),
                          TLI.getPointerTy(DAG.getDataLayout()), Alignment);
  return DAG.getLoad(
      VT, DL, DAG.getEntryNode(), Address,
      MachinePointerInfo::getConstantPool(DAG.getMachineFunction()), Alignment);
}

//===----------------------------------------------------------------------===//
// Vectors made of other things
//===----------------------------------------------------------------------===//

SDValue MipsSETargetLowering::lowerVFPUBuildVector(SDValue Op,
                                                   SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  unsigned N = VT.getVectorNumElements();

  SmallVector<std::optional<uint32_t>, 16> Values;
  bool Constant = true, AllUndef = true;
  SDValue Splat;
  bool IsSplat = true;
  for (SDValue V : Op->op_values()) {
    if (V.isUndef()) {
      Values.push_back(std::nullopt);
      continue;
    }
    AllUndef = false;
    if (!Splat)
      Splat = V;
    IsSplat &= Splat == V;
    if (auto *C = dyn_cast<ConstantFPSDNode>(V))
      Values.push_back(C->getValueAPF().bitcastToAPInt().getZExtValue());
    else if (auto *C = dyn_cast<ConstantSDNode>(V))
      Values.push_back(C->getZExtValue());
    else
      Constant = false;
  }
  if (AllUndef)
    return getUndef(DAG, DL, VT);
  if (Constant)
    // Those that have no instruction are in memory.
    return lowerConstant(DAG, DL, VT, Values);
  if (N == 1)
    return toVFPU(DAG, DL, Op.getOperand(0));

  SDValue First;
  if (IsSplat && !isMatrix(VT)) {
    First = toVFPU(DAG, DL, Splat);
    SDValue V = getSequence(DAG, DL, VT, First, Mips::vs00);
    return getMove(DAG, DL, V, 0);
  }
  // When half of the numbers are constants, all of these at once first; or only
  // the zeros
  for (bool OnlyZeros : {false, true}) {
    SmallVector<std::optional<uint32_t>, 16> Constants(N);
    unsigned Known = 0;
    for (auto [I, V] : enumerate(Op->op_values()))
      if (auto *C = dyn_cast<ConstantFPSDNode>(V)) {
        uint32_t Bits = C->getValueAPF().bitcastToAPInt().getZExtValue();
        if (OnlyZeros && Bits)
          continue;
        Constants[I] = Bits;
        ++Known;
      }
    if (Known < 2 || Known * 2 < N)
      break;
    SDValue Result = lowerConstant(DAG, DL, VT, Constants);
    // A move with a prefix is two instructions.
    if (!Result || (Known == 2 && Result->getNumOperands()))
      continue;
    for (auto [I, V] : enumerate(Op->op_values()))
      if (!Constants[I] && !V.isUndef())
        Result = DAG.getTargetInsertSubreg(getLane(VT, I), DL, VT, Result,
                                           toVFPU(DAG, DL, V));
    return Result;
  }
  SmallVector<SDValue, 16> Lanes;
  for (SDValue V : Op->op_values()) {
    if (V.isUndef())
      Lanes.push_back(getUndef(DAG, DL, MVT::v1f32));
    else
      Lanes.push_back(toVFPU(DAG, DL, V));
  }
  return buildFromLanes(DAG, DL, VT, Lanes);
}

/// Where the numbers of a vector come from, when they all come from one other
static SDValue getOnlySource(SDNode *N, SmallVectorImpl<int> &Lanes) {
  SDValue Source;
  for (SDValue V : N->op_values()) {
    if (V.isUndef()) {
      Lanes.push_back(-1);
      continue;
    }
    if (V.getOpcode() != ISD::EXTRACT_VECTOR_ELT ||
        !isa<ConstantSDNode>(V.getOperand(1)) ||
        (Source && Source != V.getOperand(0)))
      return SDValue();
    Source = V.getOperand(0);
    Lanes.push_back(V.getConstantOperandVal(1));
  }
  return Source;
}

/// 4 vectors that are the columns or the rows of a matrix
static SDValue buildMatrixFromVectors(SDNode *N, SelectionDAG &DAG) {
  EVT VT = N->getValueType(0);
  unsigned Size = VT == MVT::v9f32 ? 3 : 4;
  MVT Column = getColumnType(VT.getSimpleVT());
  for (bool Rows : {false, true}) {
    SmallVector<SDValue, 4> Sources(Size);
    SmallVector<SmallVector<SDValue, 4>, 4> Constants(Size);
    bool Match = true;
    for (unsigned I = 0; I != Size * Size && Match; ++I) {
      SDValue V = N->getOperand(I);
      if (V.isUndef())
        continue;
      unsigned Which = Rows ? I % Size : I / Size;
      unsigned Lane = Rows ? I / Size : I % Size;
      if (isa<ConstantFPSDNode>(V)) {
        Constants[Which].resize(Size, DAG.getUNDEF(MVT::f32));
        Constants[Which][Lane] = V;
        continue;
      }
      Match = V.getOpcode() == ISD::EXTRACT_VECTOR_ELT &&
              V.getOperand(0).getValueType() == Column &&
              isa<ConstantSDNode>(V.getOperand(1)) &&
              V.getConstantOperandVal(1) == Lane &&
              (!Sources[Which] || Sources[Which] == V.getOperand(0));
      if (Match)
        Sources[Which] = V.getOperand(0);
    }
    if (!Match || none_of(Sources, [](SDValue V) { return bool(V); }))
      continue;
    for (unsigned I = 0; I != Size && Match; ++I) {
      if (Constants[I].empty())
        Match = bool(Sources[I]);
      else if (Sources[I])
        Match = false;
      else
        Sources[I] = getConstant(DAG, SDLoc(N), Column, Constants[I]);
    }
    if (!Match)
      continue;
    return getSequence(DAG, SDLoc(N), VT, Sources,
                       getLines(VT.getSimpleVT(), Rows));
  }
  return SDValue();
}

/// Whether a constant matrix has an instruction
static bool hasInstruction(SDValue V, SelectionDAG &DAG) {
  SmallVector<std::optional<uint32_t>, 16> Values;
  for (SDValue Element : V->op_values()) {
    if (auto *C = dyn_cast<ConstantFPSDNode>(Element))
      Values.push_back(C->getValueAPF().bitcastToAPInt().getZExtValue());
    else
      Values.push_back(std::nullopt);
  }
  return bool(lowerConstant(DAG, SDLoc(V), V.getValueType(), Values));
}

static bool isConstantMatrix(SDValue V) {
  return V.getOpcode() == ISD::BUILD_VECTOR &&
         V.getValueType().getVectorElementType() == MVT::f32 &&
         all_of(V->op_values(), [](SDValue Element) {
           return Element.isUndef() || isa<ConstantFPSDNode>(Element);
         });
}

/// A shuffle of two matrices whose columns, or whose rows, are each a column or
/// a row of one of them. Moved is how many of them do not stay in place.
static SDValue shuffleLines(SelectionDAG &DAG, const SDLoc &DL, EVT VT,
                            ArrayRef<SDValue> V, ArrayRef<int> Mask,
                            bool Rows, unsigned &Moved) {
  const TargetLowering &TLI = DAG.getTargetLoweringInfo();
  const TargetRegisterInfo &TRI = *DAG.getSubtarget().getRegisterInfo();
  int N = VT.getVectorNumElements(), Size = N == 9 ? 3 : 4;
  MVT Line = getColumnType(VT.getSimpleVT());
  const TargetRegisterClass *MatrixRC = TLI.getRegClassFor(VT.getSimpleVT());
  const TargetRegisterClass *LineRC = TLI.getRegClassFor(Line);
  ArrayRef<unsigned> Indices = getLines(VT.getSimpleVT(), Rows);

  // Where each line comes from; no index for one that does not matter
  int From[4] = {-1, -1, -1, -1};
  unsigned Index[4] = {0, 0, 0, 0};
  int InPlace[2] = {0, 0}, Count[2] = {0, 0};
  // The lines of a constant are made one by one: what is in memory is long to
  // read.
  bool IsConstant[2] = {isConstantMatrix(V[0]), isConstantMatrix(V[1])};
  SDValue Constants[4];
  for (int L = 0; L != Size; ++L) {
    int Lanes[4];
    for (int I = 0; I != Size; ++I) {
      int M = Mask[Rows ? I * Size + L : L * Size + I];
      Lanes[I] = M < 0 ? -1 : M % N;
      if (M < 0)
        continue;
      if (From[L] >= 0 && From[L] != M / N)
        return SDValue();
      From[L] = M / N;
    }
    if (From[L] < 0) {
      ++InPlace[0];
      ++InPlace[1];
      continue;
    }
    ++Count[From[L]];
    if (IsConstant[From[L]]) {
      SmallVector<SDValue, 4> Elements;
      for (int I = 0; I != Size; ++I)
        Elements.push_back(Lanes[I] < 0 ? DAG.getUNDEF(MVT::f32)
                                        : V[From[L]].getOperand(Lanes[I]));
      Constants[L] = getConstant(DAG, DL, Line, Elements);
      Index[L] = Indices[L];
      for (int I = 0; I != Size; ++I)
        if (Lanes[I] >= 0 && Lanes[I] != (Rows ? I * Size + L : L * Size + I))
          Index[L] = 0;
      InPlace[From[L]] += Index[L] != 0;
      continue;
    }
    Index[L] = findSubRegister(TRI, MatrixRC, VT, LineRC, Line,
                               ArrayRef<int>(Lanes, Size));
    if (!Index[L])
      return SDValue();
    // Some numbers may not matter: more than one line can do.
    bool Stays = true;
    for (int I = 0; I != Size; ++I)
      Stays &= Lanes[I] < 0 || Lanes[I] == (Rows ? I * Size + L : L * Size + I);
    if (Stays) {
      Index[L] = Indices[L];
      ++InPlace[From[L]];
    }
  }

  auto GetLine = [&](int L) {
    if (Constants[L])
      return Constants[L];
    return DAG.getTargetExtractSubreg(Index[L], DL, Line, V[From[L]]);
  };
  // Start with a constant only when one instruction makes several of the lines.
  for (int I : {0, 1})
    if (IsConstant[I] && (Count[I] < 2 || !hasInstruction(V[I], DAG)))
      InPlace[I] = 0;
  int Base = InPlace[1] > InPlace[0] ? 1 : 0;
  Moved = Size - InPlace[Base];
  if (InPlace[Base]) {
    // Put the other lines in a matrix.
    SDValue Result = V[Base];
    for (int L = 0; L != Size; ++L)
      if (From[L] >= 0 && (From[L] != Base || Index[L] != Indices[L]))
        Result = DAG.getTargetInsertSubreg(Indices[L], DL, VT, Result,
                                           GetLine(L));
    return Result;
  }
  SmallVector<SDValue, 4> Lines;
  for (int L = 0; L != Size; ++L)
    Lines.push_back(From[L] < 0 ? getUndef(DAG, DL, Line) : GetLine(L));
  return getSequence(DAG, DL, VT, Lines, Indices);
}

SDValue MipsSETargetLowering::lowerVFPUShuffle(SDValue Op,
                                               SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  ArrayRef<int> Mask = cast<ShuffleVectorSDNode>(Op)->getMask();
  int N = VT.getVectorNumElements();
  SDValue V[2] = {Op.getOperand(0), Op.getOperand(1)};

  if (isMatrix(VT)) {
    int Size = VT == MVT::v9f32 ? 3 : 4;
    bool HasFreeLine = false;
    for (int L = 0; L != Size; ++L) {
      bool FreeColumn = true, FreeRow = true;
      for (int I = 0; I != Size; ++I) {
        FreeColumn &= Mask[L * Size + I] < 0;
        FreeRow &= Mask[I * Size + L] < 0;
      }
      HasFreeLine |= FreeColumn || FreeRow;
    }
    // The transposed matrix. When some of its lines do not matter, moving the
    // others is better.
    if (V[1].isUndef() && !HasFreeLine && all_of(enumerate(Mask), [&](auto P) {
          int I = P.index();
          return P.value() < 0 || P.value() == I % Size * Size + I / Size;
        }))
      return SDValue(DAG.getMachineNode(Size == 3 ? Mips::PseudoVMTRN_T
                                                  : Mips::PseudoVMTRN_Q,
                                        DL, VT, V[0]),
                     0);
    // The columns, or the rows, may come whole from a column or a row.
    unsigned MovedColumns, MovedRows;
    SDValue ByColumns =
        shuffleLines(DAG, DL, VT, V, Mask, false, MovedColumns);
    SDValue ByRows = shuffleLines(DAG, DL, VT, V, Mask, true, MovedRows);
    if (ByColumns && (!ByRows || MovedColumns <= MovedRows))
      return ByColumns;
    if (ByRows)
      return ByRows;
    MVT Column = getColumnType(VT.getSimpleVT());
    ArrayRef<unsigned> Indices = getColumns(VT.getSimpleVT());
    SmallVector<SDValue, 4> Columns;
    for (int C = 0; C != Size; ++C) {
      // A column that comes whole from another
      int From = -1;
      bool Whole = true;
      for (int R = 0; R != Size; ++R) {
        int M = Mask[C * Size + R];
        if (M < 0)
          continue;
        if (M % N % Size != R || (From >= 0 && From != M / Size))
          Whole = false;
        From = M / Size;
      }
      if (From < 0) {
        Columns.push_back(getUndef(DAG, DL, Column));
      } else if (Whole) {
        Columns.push_back(DAG.getTargetExtractSubreg(
            Indices[From % Size], DL, Column, V[From / Size]));
      } else {
        SmallVector<SDValue, 4> Lanes;
        for (int M : Mask.slice(C * Size, Size))
          Lanes.push_back(M < 0 ? getUndef(DAG, DL, MVT::v1f32)
                                : extractLane(DAG, DL, V[M / N], M % N));
        Columns.push_back(buildFromLanes(DAG, DL, Column, Lanes));
      }
    }
    return getSequence(DAG, DL, VT, Columns, Indices);
  }

  // How many numbers stay where they are
  int InPlace[2] = {0, 0}, Used[2] = {0, 0};
  for (int I = 0; I != N; ++I)
    if (Mask[I] >= 0) {
      ++Used[Mask[I] / N];
      InPlace[Mask[I] / N] += Mask[I] % N == I;
    }
  auto PrefixFor = [&](int Which) {
    unsigned Prefix = MipsVFPU::NoSourcePrefix;
    for (int I = 0; I != N; ++I)
      if (Mask[I] >= 0 && Mask[I] / N == Which)
        Prefix = (Prefix & ~(3u << 2 * I)) | (Mask[I] % N) << 2 * I;
    return Prefix;
  };
  // Start with the vector that needs no change, or that gives the most.
  int Base = InPlace[1] == Used[1] && Used[1]
                 ? (InPlace[0] == Used[0] && Used[0] > Used[1] ? 0 : 1)
             : InPlace[0] == Used[0] && Used[0] ? 0
             : Used[1] > Used[0]                ? 1
                                                : 0;
  SDValue Result = V[Base];
  if (InPlace[Base] != Used[Base])
    Result = getMove(DAG, DL, Result, PrefixFor(Base));
  int Other = 1 - Base;
  if (!Used[Other])
    return Result;
  unsigned Kept = 0;
  for (int I = 0; I != N; ++I)
    if (Mask[I] < 0 || Mask[I] / N == Base)
      Kept |= 1u << (8 + I);
  return SDValue(
      DAG.getMachineNode(BY_SIZE(VT, PseudoVMOVM), DL, VT,
                         {Result, V[Other],
                          DAG.getTargetConstant(PrefixFor(Other), DL, MVT::i32),
                          DAG.getTargetConstant(Kept, DL, MVT::i32)}),
      0);
}

//===----------------------------------------------------------------------===//
// Comparisons
//===----------------------------------------------------------------------===//

/// The condition of vcmp, or its opposite
static MipsVFPU::Condition getCondition(ISD::CondCode CC, bool &Opposite) {
  using namespace MipsVFPU;
  Opposite = false;
  switch (CC) {
  case ISD::SETEQ:
  case ISD::SETOEQ:
    return EQ;
  case ISD::SETLT:
  case ISD::SETOLT:
    return LT;
  case ISD::SETLE:
  case ISD::SETOLE:
    return LE;
  case ISD::SETGT:
  case ISD::SETOGT:
    return GT;
  case ISD::SETGE:
  case ISD::SETOGE:
    return GE;
  case ISD::SETNE:
  case ISD::SETUNE:
    return NE;
  case ISD::SETULT:
    Opposite = true;
    return GE;
  case ISD::SETULE:
    Opposite = true;
    return GT;
  case ISD::SETUGT:
    Opposite = true;
    return LE;
  case ISD::SETUGE:
    Opposite = true;
    return LT;
  default:
    llvm_unreachable("a condition that vcmp does not have");
  }
}

static SDValue getSelect(SelectionDAG &DAG, const SDLoc &DL, SDValue A,
                         SDValue B, ISD::CondCode CC, SDValue T, SDValue F) {
  bool Opposite;
  unsigned Condition = getCondition(CC, Opposite);
  if (Opposite)
    std::swap(T, F);
  return DAG.getNode(MipsISD::VSELCC, DL, T.getValueType(), A, B,
                     DAG.getTargetConstant(Condition, DL, MVT::i32), T, F);
}

static bool hasCondition(ISD::CondCode CC) {
  return CC != ISD::SETO && CC != ISD::SETUO && CC != ISD::SETONE &&
         CC != ISD::SETUEQ;
}

SDValue MipsSETargetLowering::lowerVFPUSelect(SDValue Op,
                                              SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  if (Op.getOpcode() == ISD::SETCC) {
    SDValue A = Op.getOperand(0);
    if (!isFloatVector(A.getValueType()))
      return SDValue();
    return getSelect(DAG, DL, A, Op.getOperand(1),
                     cast<CondCodeSDNode>(Op.getOperand(2))->get(),
                     DAG.getAllOnesConstant(DL, VT), DAG.getConstant(0, DL, VT));
  }
  SDValue Mask = Op.getOperand(0), T = Op.getOperand(1), F = Op.getOperand(2);
  // All the bits of a mask are 1, which is not a number, or 0, which is.
  MVT FloatVT = MVT::getVectorVT(MVT::f32, VT.getVectorNumElements());
  SDValue Float = DAG.getNode(ISD::BITCAST, DL, FloatVT, Mask);
  return DAG.getNode(MipsISD::VSELCC, DL, VT, Float, Float,
                     DAG.getTargetConstant(MipsVFPU::EZ, DL, MVT::i32), F, T);
}

/// A number that is in the VFPU, though its type is the one of the FPU. Depth is
/// for the operations that go there with their operands.
static bool isInVFPU(SDValue V, unsigned Depth = 0) {
  switch (V.getOpcode()) {
  default:
    return false;
  case ISD::BITCAST:
    return V.getOperand(0).getValueType() == MVT::v1f32;
  case ISD::EXTRACT_VECTOR_ELT:
    return isVFPUType(V.getOperand(0).getValueType()) &&
           isa<ConstantSDNode>(V.getOperand(1));
  case ISD::FADD:
  case ISD::FSUB:
  case ISD::FMUL:
  case ISD::FNEG:
  case ISD::FABS:
    return Depth && V.hasOneUse() && any_of(V->op_values(), [&](SDValue Op) {
             return isInVFPU(Op, Depth - 1);
           });
  }
}

/// A comparison of two f32, as one of the VFPU: the operands of vcmp.s and its
/// condition. Always is for when the result must be in the VFPU too.
static bool getComparison(SDValue Cond, const MipsSubtarget &STI,
                          SelectionDAG &DAG, bool Always, SDValue &A,
                          SDValue &B, SDValue &Condition, bool &Opposite) {
  if (Cond.getOpcode() != ISD::SETCC ||
      Cond.getOperand(0).getValueType() != MVT::f32)
    return false;
  ISD::CondCode CC = cast<CondCodeSDNode>(Cond.getOperand(2))->get();
  if (!hasCondition(CC))
    return false;
  A = Cond.getOperand(0);
  B = Cond.getOperand(1);
  if (!Always && !STI.useVFPUFloat()) {
    // One of the two at least must be there, and the other not in the FPU.
    bool There[2] = {isInVFPU(A), isInVFPU(B)};
    if ((!There[0] && !isa<ConstantFPSDNode>(A)) ||
        (!There[1] && !isa<ConstantFPSDNode>(B)) || (!There[0] && !There[1]))
      return false;
  }
  SDLoc DL(Cond);
  unsigned C = getCondition(CC, Opposite);
  bool IsZero = isNullFPConstant(B) ||
                (isa<ConstantFPSDNode>(B) &&
                 cast<ConstantFPSDNode>(B)->getValueAPF().isZero());
  A = toVFPU(DAG, DL, A);
  B = toVFPU(DAG, DL, B);
  if (IsZero && (C == MipsVFPU::EQ || C == MipsVFPU::NE)) {
    C = C == MipsVFPU::EQ ? MipsVFPU::EZ : MipsVFPU::NZ;
    B = A;
  }
  Condition = DAG.getTargetConstant(C, DL, MVT::i32);
  return true;
}

/// A test of one bit of what vcmp gives: the operands of vcmp, its condition
/// with the number of the bit above, and Opposite when the bit must be zero.
static bool getComparedBit(SDValue Cond, SelectionDAG &DAG, SDValue &A,
                           SDValue &B, SDValue &Condition, bool &Opposite) {
  Opposite = false;
  unsigned Shift = 0;
  if (Cond.getOpcode() == ISD::SETCC) {
    ISD::CondCode CC = cast<CondCodeSDNode>(Cond.getOperand(2))->get();
    if ((CC != ISD::SETEQ && CC != ISD::SETNE) ||
        !isNullConstant(Cond.getOperand(1)))
      return false;
    Opposite = CC == ISD::SETEQ;
    Cond = Cond.getOperand(0);
  }
  if (Cond.getOpcode() != ISD::AND || !Cond.hasOneUse())
    return false;
  auto *Mask = dyn_cast<ConstantSDNode>(Cond.getOperand(1));
  if (!Mask || !Mask->getAPIntValue().isPowerOf2())
    return false;
  SDValue V = Cond.getOperand(0);
  if (V.getOpcode() == ISD::SRL && V.hasOneUse()) {
    auto *Amount = dyn_cast<ConstantSDNode>(V.getOperand(1));
    if (!Amount || Amount->getAPIntValue().uge(6))
      return false;
    Shift = Amount->getZExtValue();
    V = V.getOperand(0);
  }
  unsigned Bit = Mask->getAPIntValue().logBase2() + Shift;
  if (V.getOpcode() != ISD::INTRINSIC_WO_CHAIN || !V.hasOneUse() || Bit > 5)
    return false;
  switch (V.getConstantOperandVal(0)) {
  default:
    return false;
  case Intrinsic::mips_vfpu_vcmp_s:
  case Intrinsic::mips_vfpu_vcmp_p:
  case Intrinsic::mips_vfpu_vcmp_t:
  case Intrinsic::mips_vfpu_vcmp_q:
    break;
  }
  A = V.getOperand(2);
  B = V.getOperand(3);
  Condition = DAG.getTargetConstant((V.getConstantOperandVal(1) & 15) | Bit << 4,
                                    SDLoc(V), MVT::i32);
  return true;
}

/// How many divisions a branch could go around when only a select needs them: the
/// VFPU does one number at a time. A square root counts for two.
static unsigned countDivisions(SDValue V, unsigned Depth = 0) {
  // A vector with the same number everywhere uses it several times.
  if (Depth == 6 || V->use_empty() ||
      !all_equal(map_range(V->users(), [](SDNode *User) { return User; })))
    return 0;
  auto InOperands = [&] {
    unsigned Count = 0;
    SmallPtrSet<SDNode *, 4> Seen;
    for (SDValue Op : V->op_values())
      if (Seen.insert(Op.getNode()).second)
        Count += countDivisions(Op, Depth + 1);
    return Count;
  };
  // Where the lowering of a division puts its parts together
  if (V.isMachineOpcode())
    return V.getMachineOpcode() == TargetOpcode::REG_SEQUENCE ? InOperands()
                                                              : 0;
  EVT VT = V.getValueType();
  unsigned Lanes = VT.isVector() ? VT.getVectorNumElements() : 1;
  switch (V.getOpcode()) {
  default:
    return 0;
  case ISD::FDIV:
    return Lanes + InOperands();
  case ISD::FSQRT:
    return 2 * Lanes;
  case ISD::BITCAST:
  case ISD::BUILD_VECTOR:
  case ISD::FABS:
  case ISD::FADD:
  case ISD::FMUL:
  case ISD::FNEG:
  case ISD::FSUB:
  case ISD::INSERT_VECTOR_ELT:
  case ISD::SCALAR_TO_VECTOR:
  case ISD::VECTOR_SHUFFLE:
  case MipsISD::VSCALE:
    return InOperands();
  }
}

/// The time of one division is hardly more than that of a branch.
static bool isWorthABranch(SDValue V) { return countDivisions(V) > 1; }

/// A comparison with zero, or almost: it is there to avoid a division by zero, so
/// the quotient is nearly always the one that is chosen.
static bool isNearZeroTest(SDValue Cond, SDValue Condition) {
  unsigned C = cast<ConstantSDNode>(Condition)->getZExtValue() & 15;
  if (C == MipsVFPU::EZ || C == MipsVFPU::NZ)
    return true;
  return Cond.getOpcode() == ISD::SETCC &&
         any_of(Cond->op_values(), [](SDValue V) {
           auto *Constant = dyn_cast<ConstantFPSDNode>(V);
           return Constant &&
                  abs(Constant->getValueAPF()).convertToDouble() < 0.00390625;
         });
}

/// What depends on a comparison between numbers that are in the VFPU
SDValue MipsSETargetLowering::lowerVFPUCompare(SDValue Op,
                                               SelectionDAG &DAG) const {
  SDLoc DL(Op);
  SDValue A, B, Condition;
  bool Opposite;
  switch (Op.getOpcode()) {
  default:
    return SDValue();
  case ISD::BRCOND:
    if (!getComparedBit(Op.getOperand(1), DAG, A, B, Condition, Opposite) &&
        !getComparison(Op.getOperand(1), Subtarget, DAG, false, A, B, Condition,
                       Opposite))
      return SDValue();
    return DAG.getNode(Opposite ? MipsISD::VBRF : MipsISD::VBRT, DL, MVT::Other,
                       Op.getOperand(0), A, B, Condition, Op.getOperand(2));
  case ISD::SELECT:
  case ISD::SETCC: {
    if (Op.getValueType() != MVT::i32)
      return SDValue();
    bool IsSelect = Op.getOpcode() == ISD::SELECT;
    if (!getComparison(IsSelect ? Op.getOperand(0) : Op, Subtarget, DAG, false,
                       A, B, Condition, Opposite))
      return SDValue();
    SDValue T = IsSelect ? Op.getOperand(1) : DAG.getConstant(1, DL, MVT::i32);
    SDValue F = IsSelect ? Op.getOperand(2) : DAG.getConstant(0, DL, MVT::i32);
    if (Opposite)
      std::swap(T, F);
    return DAG.getNode(MipsISD::VSELCC, DL, MVT::i32, A, B, Condition, T, F);
  }
  }
}

//===----------------------------------------------------------------------===//

namespace {
/// Where a number comes from: a place in a vector, or a constant of a prefix
struct LaneSource {
  SDValue Vector;
  unsigned Bits = 0; // Of a prefix, as if it were its first number
};
} // namespace

static std::optional<LaneSource> findLane(SDValue V, int Lane) {
  LaneSource Result;
  bool Neg = false, Abs = false;
  for (unsigned Depth = 0; Depth != 16; ++Depth) {
    bool Single = Lane < 0;
    if (V.isUndef())
      return Result;
    switch (V.getOpcode()) {
    default:
      if (Single || !isVFPUType(V.getValueType()))
        return std::nullopt;
      Result.Vector = V;
      if (Lane > 3)
        return std::nullopt;
      Result.Bits = Lane | Abs << 8 | Neg << 16;
      return Result;
    case ISD::ConstantFP: {
      uint32_t Bits =
          cast<ConstantFPSDNode>(V)->getValueAPF().bitcastToAPInt()
              .getZExtValue();
      if (Abs)
        Bits &= 0x7FFFFFFF;
      Result.Bits = getPrefixConstant(Bits ^ (Neg ? 0x80000000 : 0));
      if (!Result.Bits)
        return std::nullopt;
      return Result;
    }
    case ISD::FNEG:
      Neg ^= !Abs;
      V = V.getOperand(0);
      break;
    case ISD::FABS:
      Abs = true;
      V = V.getOperand(0);
      break;
    case ISD::EXTRACT_VECTOR_ELT:
      if (!isa<ConstantSDNode>(V.getOperand(1)))
        return std::nullopt;
      Lane = V.getConstantOperandVal(1);
      V = V.getOperand(0);
      break;
    case ISD::BITCAST:
      if (!Single || V.getOperand(0).getValueType() != MVT::v1f32)
        return std::nullopt;
      V = V.getOperand(0);
      Lane = 0;
      break;
    case ISD::BUILD_VECTOR:
      V = V.getOperand(Lane);
      Lane = -1;
      break;
    case ISD::INSERT_VECTOR_ELT: {
      auto *Index = dyn_cast<ConstantSDNode>(V.getOperand(2));
      if (!Index)
        return std::nullopt;
      if (int(Index->getZExtValue()) == Lane) {
        V = V.getOperand(1);
        Lane = -1;
      } else {
        V = V.getOperand(0);
      }
      break;
    }
    case ISD::VECTOR_SHUFFLE: {
      int M = cast<ShuffleVectorSDNode>(V)->getMaskElt(Lane);
      if (M < 0)
        return Result;
      int N = V.getValueType().getVectorNumElements();
      V = V.getOperand(M / N);
      Lane = M % N;
      break;
    }
    }
  }
  return std::nullopt;
}

/// The numbers of one vector in another order, with other signs or with
/// constants: one move does it, or nothing when another instruction can take the
/// prefix.
static SDValue getPrefixedMove(SDNode *N, SelectionDAG &DAG) {
  EVT VT = N->getValueType(0);
  if (!isFloatVector(VT) || VT == MVT::v1f32)
    return SDValue();
  SDValue Source;
  unsigned Prefix = MipsVFPU::NoSourcePrefix, Changed = 0;
  bool OnlyPlaces = true;
  for (unsigned I = 0, E = VT.getVectorNumElements(); I != E; ++I) {
    std::optional<LaneSource> From = findLane(SDValue(N, 0), I);
    if (!From)
      return SDValue();
    if (!From->Vector && !From->Bits)
      continue;
    if (From->Vector) {
      if ((Source && Source != From->Vector) ||
          From->Vector.getValueType() != VT)
        return SDValue();
      Source = From->Vector;
    }
    Prefix = (Prefix & ~(3u << 2 * I)) | (From->Bits & 3) << 2 * I |
             (From->Bits & ~3u) << I;
    Changed += From->Bits != I;
    OnlyPlaces &= From->Bits < 4;
  }
  // The other ways are as good for one number, or for a mere shuffle.
  if (!Source || Changed < 2 ||
      (OnlyPlaces && N->getOpcode() == ISD::VECTOR_SHUFFLE))
    return SDValue();
  return getMove(DAG, SDLoc(N), Source, Prefix);
}

static SDValue getSplat(SDValue V, SelectionDAG &DAG);

SDValue MipsSETargetLowering::lowerVFPUOperation(SDValue Op,
                                                 SelectionDAG &DAG) const {
  SDLoc DL(Op);
  EVT VT = Op.getValueType();
  const TargetRegisterInfo &TRI = *Subtarget.getRegisterInfo();

  switch (Op.getOpcode()) {
  default:
    return SDValue();
  case ISD::BUILD_VECTOR:
    return lowerVFPUBuildVector(Op, DAG);
  case ISD::VECTOR_SHUFFLE:
    return lowerVFPUShuffle(Op, DAG);
  case ISD::VSELECT:
  case ISD::SETCC:
    return lowerVFPUSelect(Op, DAG);

  case ISD::SCALAR_TO_VECTOR: {
    SDValue V = toVFPU(DAG, DL, Op.getOperand(0));
    return VT == MVT::v1f32 ? V : getSequence(DAG, DL, VT, V, Mips::vs00);
  }
  case ISD::EXTRACT_VECTOR_ELT: {
    auto *Index = dyn_cast<ConstantSDNode>(Op.getOperand(1));
    SDValue V = Op.getOperand(0);
    if (V.getValueType() == MVT::v1f32)
      return fromVFPU(DAG, DL, V, VT);
    if (!Index || Index->getZExtValue() >=
                      V.getValueType().getVectorNumElements())
      return SDValue();
    return fromVFPU(DAG, DL, extractLane(DAG, DL, V, Index->getZExtValue()),
                    VT);
  }
  case ISD::INSERT_VECTOR_ELT: {
    SDValue Element = toVFPU(DAG, DL, Op.getOperand(1));
    if (VT == MVT::v1f32)
      return Element;
    auto *Index = dyn_cast<ConstantSDNode>(Op.getOperand(2));
    if (!Index || Index->getZExtValue() >= VT.getVectorNumElements())
      return SDValue();
    return DAG.getTargetInsertSubreg(getLane(VT, Index->getZExtValue()), DL, VT,
                                     Op.getOperand(0), Element);
  }

  case ISD::CONCAT_VECTORS:
  case ISD::INSERT_SUBVECTOR: {
    SmallVector<SDValue, 16> Lanes;
    unsigned N = VT.getVectorNumElements();
    if (Op.getOpcode() == ISD::INSERT_SUBVECTOR) {
      SDValue Sub = Op.getOperand(1);
      unsigned Index = Op.getConstantOperandVal(2);
      unsigned Count = Sub.getValueType().getVectorNumElements();
      if (!isVFPUType(Sub.getValueType()))
        return SDValue();
      SmallVector<int, 16> Places(Count);
      SDValue Result = Op.getOperand(0);
      // A part that is a register
      for (unsigned I = 1, E = TRI.getNumSubRegIndices(); I != E && Count > 1;
           ++I) {
        if (!TRI.getMatchingSuperRegClass(
                getRegClassFor(VT.getSimpleVT()),
                getRegClassFor(Sub.getSimpleValueType()), I))
          continue;
        bool Same = true;
        for (unsigned L = 0; L != Count && Same; ++L)
          Same = TRI.composeSubRegIndices(
                     I, getLane(Sub.getValueType(), L)) ==
                 getLane(VT, Index + L);
        if (Same)
          return DAG.getTargetInsertSubreg(I, DL, VT, Result, Sub);
      }
      for (unsigned L = 0; L != Count; ++L)
        Result = DAG.getTargetInsertSubreg(getLane(VT, Index + L), DL, VT,
                                           Result, extractLane(DAG, DL, Sub, L));
      return Result;
    }
    EVT PartVT = Op.getOperand(0).getValueType();
    if (!isVFPUType(PartVT))
      return SDValue();
    if (PartVT == MVT::v1f32 && !isMatrix(VT))
      if (SDValue Splat = getSplat(Op, DAG))
        return getMove(DAG, DL, getSequence(DAG, DL, VT, Splat, Mips::vs00), 0);
    if (VT == MVT::v4f32 || VT == MVT::v4i32)
      if (PartVT.getVectorNumElements() == 2)
        return getSequence(DAG, DL, VT, {Op.getOperand(0), Op.getOperand(1)},
                           {Mips::vpc00, Mips::vpc02});
    if (isMatrix(VT) && PartVT == getColumnType(VT.getSimpleVT())) {
      SmallVector<SDValue, 4> Parts(Op->op_values());
      return getSequence(DAG, DL, VT, Parts, getColumns(VT.getSimpleVT()));
    }
    for (SDValue Part : Op->op_values())
      for (unsigned L = 0, E = PartVT.getVectorNumElements(); L != E; ++L)
        Lanes.push_back(Part.isUndef() ? getUndef(DAG, DL, MVT::v1f32)
                                       : extractLane(DAG, DL, Part, L));
    assert(Lanes.size() == N && "wrong number of parts");
    (void)N;
    return buildFromLanes(DAG, DL, VT, Lanes);
  }
  case ISD::EXTRACT_SUBVECTOR: {
    SDValue V = Op.getOperand(0);
    if (!isVFPUType(V.getValueType()) || !isVFPUType(VT))
      return SDValue();
    unsigned First = Op.getConstantOperandVal(1);
    SmallVector<int, 16> Lanes;
    for (unsigned I = 0, E = VT.getVectorNumElements(); I != E; ++I)
      Lanes.push_back(First + I);
    if (VT == MVT::v1f32)
      return extractLane(DAG, DL, V, First);
    if (unsigned Index = findSubRegister(
            TRI, getRegClassFor(V.getSimpleValueType()), V.getValueType(),
            getRegClassFor(VT.getSimpleVT()), VT, Lanes))
      return DAG.getTargetExtractSubreg(Index, DL, VT, V);
    SmallVector<SDValue, 16> Parts;
    for (int L : Lanes)
      Parts.push_back(extractLane(DAG, DL, V, L));
    return buildFromLanes(DAG, DL, VT, Parts);
  }

  case ISD::FMINNUM:
  case ISD::FMAXNUM: {
    // The VFPU has an order for what is not a number.
    if (!Op->getFlags().hasNoNaNs())
      return DAG.UnrollVectorOp(Op.getNode());
    unsigned Opcode = Op.getOpcode() == ISD::FMINNUM
                          ? BY_SIZE(VT, PseudoVMIN)
                          : BY_SIZE(VT, PseudoVMAX);
    SDValue No =
        DAG.getTargetConstant(MipsVFPU::NoSourcePrefix, DL, MVT::i32);
    return SDValue(
        DAG.getMachineNode(Opcode, DL, VT,
                           {Op.getOperand(0), Op.getOperand(1), No, No,
                            DAG.getTargetConstant(0, DL, MVT::i32)}),
        0);
  }
  case ISD::FSQRT:
    // It is not exact.
    if (!Op->getFlags().hasApproximateFuncs())
      return DAG.UnrollVectorOp(Op.getNode());
    return SDValue(DAG.getMachineNode(BY_SIZE(VT, PseudoVSQRT), DL, VT,
                                      Op.getOperand(0)),
                   0);
  case ISD::VECREDUCE_FADD: {
    SDValue V = Op.getOperand(0);
    SDValue Sum;
    SDValue No =
        DAG.getTargetConstant(MipsVFPU::NoSourcePrefix, DL, MVT::i32);
    if (V.getOpcode() == ISD::FMUL && V.hasOneUse() &&
        V->getFlags().hasAllowContract())
      Sum = SDValue(DAG.getMachineNode(
                        BY_SIZE_2(V.getValueType(), PseudoVDOT), DL, MVT::v1f32,
                        {V.getOperand(0), V.getOperand(1), No, No,
                         DAG.getTargetConstant(0, DL, MVT::i32)}),
                    0);
    else
      Sum = SDValue(DAG.getMachineNode(BY_SIZE_2(V.getValueType(), VFAD), DL,
                                       MVT::v1f32, V),
                    0);
    return fromVFPU(DAG, DL, Sum, VT);
  }

  case ISD::FADD:
  case ISD::FSUB:
  case ISD::FMUL:
  case ISD::FDIV:
  case ISD::FNEG:
  case ISD::FABS: {
    if (!isMatrix(VT)) {
      // An erratum: after vdiv on several numbers, a load may give a wrong
      // value. One number at a time takes as long.
      assert(Op.getOpcode() == ISD::FDIV && "legal for vectors");
      static const unsigned Parts[] = {Mips::vs00, Mips::vs01, Mips::vs02,
                                       Mips::vs03};
      ArrayRef<unsigned> Indices(Parts, VT.getVectorNumElements());
      SDValue Divisor = getSplat(Op.getOperand(1), DAG);
      SmallVector<SDValue, 4> Quotients;
      for (unsigned Index : Indices) {
        SDValue By = Divisor ? Divisor
                             : DAG.getTargetExtractSubreg(
                                   Index, DL, MVT::v1f32, Op.getOperand(1));
        Quotients.push_back(DAG.getNode(
            ISD::FDIV, DL, MVT::v1f32,
            DAG.getTargetExtractSubreg(Index, DL, MVT::v1f32, Op.getOperand(0)),
            By, Op->getFlags()));
      }
      return getSequence(DAG, DL, VT, Quotients, Indices);
    }
    MVT Column = getColumnType(VT.getSimpleVT());
    ArrayRef<unsigned> Indices = getColumns(VT.getSimpleVT());
    SmallVector<SDValue, 4> Columns;
    for (unsigned Index : Indices) {
      SmallVector<SDValue, 2> Ops;
      for (SDValue V : Op->op_values())
        Ops.push_back(DAG.getTargetExtractSubreg(Index, DL, Column, V));
      Columns.push_back(
          DAG.getNode(Op.getOpcode(), DL, Column, Ops, Op->getFlags()));
    }
    return getSequence(DAG, DL, VT, Columns, Indices);
  }
  }
}

/// The number that a vector has everywhere, as a v1f32
static SDValue getSplat(SDValue V, SelectionDAG &DAG) {
  SDLoc DL(V);
  if (V.getOpcode() == ISD::BUILD_VECTOR) {
    SDValue Splat = cast<BuildVectorSDNode>(V)->getSplatValue();
    if (!Splat || Splat.isUndef())
      return SDValue();
    return DAG.getNode(ISD::SCALAR_TO_VECTOR, DL, MVT::v1f32, Splat);
  }
  if (V.getOpcode() == ISD::CONCAT_VECTORS &&
      V.getOperand(0).getValueType() == MVT::v1f32 && all_equal(V->op_values()))
    return V.getOperand(0);
  if (V.getOpcode() == ISD::VECTOR_SHUFFLE) {
    auto *Shuffle = cast<ShuffleVectorSDNode>(V);
    if (!Shuffle->isSplat() || Shuffle->getSplatIndex() < 0)
      return SDValue();
    unsigned Index = Shuffle->getSplatIndex();
    unsigned N = V.getValueType().getVectorNumElements();
    return DAG.getNode(
        ISD::SCALAR_TO_VECTOR, DL, MVT::v1f32,
        DAG.getNode(ISD::EXTRACT_VECTOR_ELT, DL, MVT::f32,
                    V.getOperand(Index / N),
                    DAG.getVectorIdxConstant(Index % N, DL)));
  }
  return SDValue();
}

SDValue MipsSETargetLowering::performVFPUCombine(SDNode *N,
                                                 DAGCombinerInfo &DCI) const {
  SelectionDAG &DAG = DCI.DAG;
  SDLoc DL(N);
  EVT VT = N->getValueType(0);

  switch (N->getOpcode()) {
  case ISD::VSELECT: {
    // Without a mask, which the comparison would have to put in a register
    SDValue Mask = N->getOperand(0);
    if (!isVFPUType(VT) || Mask.getOpcode() != ISD::SETCC ||
        !isFloatVector(Mask.getOperand(0).getValueType()))
      return SDValue();
    ISD::CondCode CC = cast<CondCodeSDNode>(Mask.getOperand(2))->get();
    if (!hasCondition(CC))
      return SDValue();
    return getSelect(DAG, DL, Mask.getOperand(0), Mask.getOperand(1), CC,
                     N->getOperand(1), N->getOperand(2));
  }

  case ISD::SELECT: {
    // vcmp, then vcmovt for the whole vector
    bool IsFloat = VT == MVT::f32 && Subtarget.useVFPUFloat();
    if (!IsFloat && (!isVFPUType(VT) || isMatrix(VT)))
      return SDValue();
    SDValue A, B, Condition;
    bool Opposite;
    unsigned Opcode = MipsISD::VSELCC;
    SDValue Cond = N->getOperand(0);
    if (getComparedBit(Cond, DAG, A, B, Condition, Opposite))
      Opcode = MipsISD::VSELBIT;
    else if (!getComparison(Cond, Subtarget, DAG, true, A, B, Condition,
                            Opposite))
      return SDValue();
    SDValue T = N->getOperand(1), F = N->getOperand(2);
    if ((isWorthABranch(T) || isWorthABranch(F)) &&
        !isNearZeroTest(Cond, Condition))
      Opcode = MipsISD::VSELBR;
    if (Opposite)
      std::swap(T, F);
    if (!IsFloat)
      return DAG.getNode(Opcode, DL, VT, A, B, Condition, T, F);
    return fromVFPU(DAG, DL,
                    DAG.getNode(Opcode, DL, MVT::v1f32, A, B, Condition,
                                toVFPU(DAG, DL, T), toVFPU(DAG, DL, F)),
                    VT);
  }

  case ISD::VECTOR_SHUFFLE:
  case ISD::INSERT_VECTOR_ELT:
    return getPrefixedMove(N, DAG);

  case ISD::FMUL:
    // By one number
    if (!isVFPUType(VT) || VT == MVT::v1f32)
      return SDValue();
    for (unsigned I : {1, 0})
      if (SDValue Splat = getSplat(N->getOperand(I), DAG))
        return DAG.getNode(MipsISD::VSCALE, DL, VT, N->getOperand(1 - I),
                           Splat);
    return SDValue();

  case ISD::BITCAST: {
    // Between two operations of the VFPU, one on a number is better there than
    // in the FPU.
    SDValue V = N->getOperand(0);
    if (VT != MVT::v1f32 || V.getValueType() != MVT::f32 || !V.hasOneUse())
      return SDValue();
    switch (V.getOpcode()) {
    default:
      return SDValue();
    case ISD::FADD:
    case ISD::FSUB:
    case ISD::FMUL:
    case ISD::FNEG:
    case ISD::FABS:
      break;
    }
    if (none_of(V->op_values(), [](SDValue Op) { return isInVFPU(Op, 2); }))
      return SDValue();
    SmallVector<SDValue, 2> Ops;
    for (SDValue Op : V->op_values())
      Ops.push_back(toVFPU(DAG, DL, Op));
    return DAG.getNode(V.getOpcode(), DL, VT, Ops, V->getFlags());
  }

  case ISD::BUILD_VECTOR: {
    if (!isVFPUType(VT) || VT == MVT::v1f32)
      return SDValue();
    const TargetRegisterInfo &TRI = *Subtarget.getRegisterInfo();
    SmallVector<int, 16> Lanes;
    if (SDValue Source = getOnlySource(N, Lanes)) {
      EVT SourceVT = Source.getValueType();
      if (isVFPUType(SourceVT) && SourceVT != VT &&
          SourceVT.getVectorElementType() == VT.getVectorElementType() &&
          SourceVT.getVectorNumElements() > VT.getVectorNumElements())
        if (unsigned Index = findSubRegister(
                TRI, getRegClassFor(SourceVT.getSimpleVT()), SourceVT,
                getRegClassFor(VT.getSimpleVT()), VT, Lanes))
          return DAG.getTargetExtractSubreg(Index, DL, VT, Source);
      // A matrix of 3x3 numbers in one of 4x4
      if (VT == MVT::v16f32 && SourceVT == MVT::v9f32 &&
          all_of(enumerate(Lanes), [](auto P) {
            int I = P.index(), L = P.value();
            return L < 0 || (I / 4 < 3 && I % 4 < 3 && L == I / 4 * 3 + I % 4);
          }))
        return DAG.getTargetInsertSubreg(Mips::vm300, DL, VT,
                                         getUndef(DAG, DL, VT), Source);
    }
    if (isMatrix(VT))
      return buildMatrixFromVectors(N, DAG);
    return getPrefixedMove(N, DAG);
  }
  }
  return SDValue();
}
