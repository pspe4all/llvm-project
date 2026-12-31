//===- MipsVFPUPasses.cpp - Prefixes and pseudos of the VFPU --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A prefix is an instruction that changes how the next one reads a source (each
// number can come from another place, be negated, made absolute or replaced by a
// constant) or writes its result (each number can be clamped or not written).
//
// Before the allocation of the registers, MipsVFPUFoldPrefixes makes a move with
// a prefix a part of the instruction that uses the result. After it,
// MipsVFPUExpand writes the instructions that the pseudos of MipsVFPUCodeGen.td
// stand for, the prefixes first.
//
//===----------------------------------------------------------------------===//

#include "MCTargetDesc/MipsVFPU.h"
#include "Mips.h"
#include "MipsInstrInfo.h"
#include "MipsSubtarget.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"

using namespace llvm;

namespace {

/// Where the prefixes of a pseudo are among its operands. 0 is for none.
struct PrefixOperands {
  unsigned Lanes = 0; // Of the sources
  unsigned S = 0, T = 0, D = 0;
  unsigned SourceS = 0, SourceT = 0;
  bool FoldS = true;
};

} // namespace

#define VFPU_ALL(OP)                                                           \
  case Mips::OP##_S:                                                           \
  case Mips::OP##_P:                                                           \
  case Mips::OP##_T:                                                           \
  case Mips::OP##_Q
#define VFPU_MORE(OP)                                                          \
  case Mips::OP##_P:                                                           \
  case Mips::OP##_T:                                                           \
  case Mips::OP##_Q

static unsigned lanesOf(const TargetRegisterClass *RC) {
  if (Mips::VFPR_SRegClass.hasSubClassEq(RC))
    return 1;
  if (Mips::VFPR_PRegClass.hasSubClassEq(RC))
    return 2;
  if (Mips::VFPR_TRegClass.hasSubClassEq(RC))
    return 3;
  assert(Mips::VFPR_QRegClass.hasSubClassEq(RC) && "not a vector");
  return 4;
}

static PrefixOperands getPrefixOperands(const MachineInstr &MI,
                                        const MipsRegisterInfo &RI) {
  PrefixOperands P;
  switch (MI.getOpcode()) {
  default:
    return P;
  VFPU_ALL(PseudoVADD):
  VFPU_ALL(PseudoVSUB):
  VFPU_ALL(PseudoVMUL):
  VFPU_ALL(PseudoVMIN):
  VFPU_ALL(PseudoVMAX):
  VFPU_MORE(PseudoVDOT):
    P.SourceS = 1, P.SourceT = 2, P.S = 3, P.T = 4, P.D = 5;
    break;
  VFPU_MORE(PseudoVHDP):
    // The processor uses the first prefix itself, for the last number.
    P.SourceS = 1, P.SourceT = 2, P.S = 3, P.T = 4, P.D = 5;
    P.FoldS = false;
    break;
  VFPU_MORE(PseudoVSCL):
    P.SourceS = 1, P.S = 3, P.D = 4;
    break;
  VFPU_ALL(PseudoVMOV):
    P.SourceS = 1, P.S = 2, P.D = 3;
    break;
  VFPU_ALL(PseudoVMOVM):
    P.SourceS = 2, P.S = 3, P.D = 4;
    break;
  }
  P.Lanes = lanesOf(RI.getRegClass(MI.getDesc().operands()[P.SourceS].RegClass));
  return P;
}

/// Whether a prefix changes one of the numbers that are read
static bool changesSource(unsigned Prefix, unsigned Lanes) {
  for (unsigned I = 0; I != Lanes; ++I)
    if ((Prefix >> 2 * I & 3) != I || (Prefix >> (8 + I) & 0x111))
      return true;
  return false;
}

/// The prefix, without effect on the numbers after the last one: vdot.p adds the
/// four products, and [x,x,x,x] would give it a third and a fourth number.
static unsigned onlyLanes(unsigned Prefix, unsigned Lanes) {
  for (unsigned I = Lanes; I != 4; ++I)
    Prefix = (Prefix & ~(3u << 2 * I | 0x1100u << I | 0x10000u << I)) |
             I << 2 * I;
  return Prefix;
}

unsigned llvm::countMipsVFPUPrefixes(const MachineInstr &MI) {
  const auto &STI = MI.getMF()->getSubtarget<MipsSubtarget>();
  PrefixOperands P = getPrefixOperands(MI, *STI.getRegisterInfo());
  auto Changes = [&](unsigned Operand) {
    return Operand && changesSource(MI.getOperand(Operand).getImm(), P.Lanes);
  };
  return Changes(P.S) + Changes(P.T) +
         (P.D && MI.getOperand(P.D).getImm() != MipsVFPU::NoTargetPrefix);
}

/// What is the same as reading with Inner, then with Outer
static unsigned compose(unsigned Inner, unsigned Outer) {
  unsigned Result = 0;
  for (unsigned I = 0; I != 4; ++I) {
    unsigned Place = Outer >> 2 * I & 3;
    unsigned Abs = Outer >> (8 + I) & 1;
    unsigned Constant = Outer >> (12 + I) & 1;
    unsigned Neg = Outer >> (16 + I) & 1;
    if (!Constant) {
      unsigned From = Place;
      unsigned InnerAbs = Inner >> (8 + From) & 1;
      unsigned InnerNeg = Inner >> (16 + From) & 1;
      Constant = Inner >> (12 + From) & 1;
      Place = Inner >> 2 * From & 3;
      if (!Abs)
        Neg ^= InnerNeg;
      // For a constant, this bit is a part of its number.
      Abs = Constant ? InnerAbs : Abs | InnerAbs;
    }
    Result |= Place << 2 * I | Abs << (8 + I) | Constant << (12 + I) |
              Neg << (16 + I);
  }
  return Result;
}

//===----------------------------------------------------------------------===//

namespace {

class MipsVFPUFoldPrefixes : public MachineFunctionPass {
public:
  static char ID;
  MipsVFPUFoldPrefixes() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override { return "Mips VFPU prefix folding"; }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
  bool runOnMachineFunction(MachineFunction &MF) override;

private:
  MachineRegisterInfo *MRI = nullptr;
  const MipsRegisterInfo *RI = nullptr;

  MachineInstr *getMove(const MachineOperand &MO, unsigned Lanes) const;
  bool foldSource(MachineInstr &MI, unsigned Source, unsigned Prefix,
                  unsigned Lanes) const;
  bool foldTarget(MachineInstr &MI, const PrefixOperands &P) const;
};

} // namespace

char MipsVFPUFoldPrefixes::ID = 0;

INITIALIZE_PASS(MipsVFPUFoldPrefixes, "mips-vfpu-fold-prefixes",
                "Mips VFPU prefix folding", false, false)

FunctionPass *llvm::createMipsVFPUFoldPrefixesPass() {
  return new MipsVFPUFoldPrefixes();
}

/// The move that gives this operand, if it is one with a prefix for its source
MachineInstr *MipsVFPUFoldPrefixes::getMove(const MachineOperand &MO,
                                            unsigned Lanes) const {
  if (!MO.getReg().isVirtual() || MO.getSubReg() || MO.isUndef())
    return nullptr;
  MachineInstr *Def = MRI->getVRegDef(MO.getReg());
  if (!Def)
    return nullptr;
  switch (Def->getOpcode()) {
  default:
    return nullptr;
  VFPU_ALL(PseudoVMOV):
    break;
  }
  if (getPrefixOperands(*Def, *RI).Lanes != Lanes ||
      Def->getOperand(3).getImm() != MipsVFPU::NoTargetPrefix ||
      !Def->getOperand(1).getReg().isVirtual())
    return nullptr;
  return Def;
}

bool MipsVFPUFoldPrefixes::foldSource(MachineInstr &MI, unsigned Source,
                                      unsigned Prefix, unsigned Lanes) const {
  MachineOperand &MO = MI.getOperand(Source);
  MachineInstr *Move = getMove(MO, Lanes);
  if (!Move)
    return false;
  // The move takes two instructions, and a prefix one for each use.
  Register Reg = MO.getReg();
  unsigned Outer = MI.getOperand(Prefix).getImm();
  if (!changesSource(Outer, Lanes) &&
      !hasNItemsOrLess(MRI->use_nodbg_operands(Reg), 2))
    return false;
  const MachineOperand &From = Move->getOperand(1);
  if (From.getSubReg() == 0 &&
      !MRI->constrainRegClass(From.getReg(), MRI->getRegClass(Reg)))
    return false;
  MI.getOperand(Prefix).setImm(compose(Move->getOperand(2).getImm(), Outer));
  MO.setReg(From.getReg());
  MO.setSubReg(From.getSubReg());
  MO.setIsUndef(From.isUndef());
  MRI->clearKillFlags(From.getReg());
  if (MRI->use_nodbg_empty(Reg)) {
    MRI->markUsesInDebugValueAsUndef(Reg);
    Move->eraseFromParent();
  }
  return true;
}

/// Clamp the result where it is computed.
bool MipsVFPUFoldPrefixes::foldTarget(MachineInstr &MI,
                                      const PrefixOperands &P) const {
  Register Reg = MI.getOperand(0).getReg();
  if (!Reg.isVirtual() || MI.getOperand(0).getSubReg() ||
      MI.getOperand(P.D).getImm() != MipsVFPU::NoTargetPrefix ||
      !MRI->hasOneNonDBGUse(Reg))
    return false;
  MachineInstr &Use = *MRI->use_instr_nodbg_begin(Reg);
  switch (Use.getOpcode()) {
  default:
    return false;
  VFPU_ALL(PseudoVMOV):
    break;
  }
  Register Result = Use.getOperand(0).getReg();
  unsigned Lanes = getPrefixOperands(Use, *RI).Lanes;
  if (!Result.isVirtual() || Use.getOperand(0).getSubReg() ||
      Use.getOperand(1).getSubReg() || Use.getParent() != MI.getParent() ||
      Use.getOperand(3).getImm() == MipsVFPU::NoTargetPrefix ||
      changesSource(Use.getOperand(2).getImm(), Lanes) ||
      !MRI->constrainRegClass(Result, MRI->getRegClass(Reg)))
    return false;
  MI.getOperand(P.D).setImm(Use.getOperand(3).getImm());
  MRI->markUsesInDebugValueAsUndef(Reg);
  Use.eraseFromParent();
  MI.getOperand(0).setReg(Result);
  return true;
}

bool MipsVFPUFoldPrefixes::runOnMachineFunction(MachineFunction &MF) {
  if (!MF.getSubtarget<MipsSubtarget>().hasVFPU() ||
      skipFunction(MF.getFunction()))
    return false;
  MRI = &MF.getRegInfo();
  RI = MF.getSubtarget<MipsSubtarget>().getRegisterInfo();
  assert(MRI->isSSA() && "expected SSA");

  bool Changed = false;
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : make_early_inc_range(MBB)) {
      PrefixOperands P = getPrefixOperands(MI, *RI);
      if (!P.Lanes)
        continue;
      if (P.FoldS)
        while (foldSource(MI, P.SourceS, P.S, P.Lanes))
          Changed = true;
      if (P.T)
        while (foldSource(MI, P.SourceT, P.T, P.Lanes))
          Changed = true;
    }
  for (MachineBasicBlock &MBB : MF)
    for (auto I = MBB.begin(); I != MBB.end(); ++I) {
      PrefixOperands P = getPrefixOperands(*I, *RI);
      if (P.Lanes)
        Changed |= foldTarget(*I, P);
    }
  return Changed;
}

//===----------------------------------------------------------------------===//

namespace {

class MipsVFPUExpand : public MachineFunctionPass {
public:
  static char ID;
  MipsVFPUExpand() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override {
    return "Mips VFPU pseudo instruction expansion";
  }
  MachineFunctionProperties getRequiredProperties() const override {
    return MachineFunctionProperties().setNoVRegs();
  }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
  bool runOnMachineFunction(MachineFunction &MF) override;

private:
  const MipsInstrInfo *TII = nullptr;
  const MipsRegisterInfo *RI = nullptr;

  bool expand(MachineInstr &MI);
  void expandMemory(MachineInstr &MI, unsigned Opcode,
                    ArrayRef<unsigned> Parts, unsigned Step);
  void expandProduct(MachineInstr &MI, unsigned Opcode,
                     const TargetRegisterClass &MatrixRC, bool TwoMatrices);
  MCRegister getTransposed(MCRegister Reg, const TargetRegisterClass &RC) const;
};

} // namespace

char MipsVFPUExpand::ID = 0;

INITIALIZE_PASS(MipsVFPUExpand, "mips-vfpu-expand",
                "Mips VFPU pseudo instruction expansion", false, false)

FunctionPass *llvm::createMipsVFPUExpandPass() { return new MipsVFPUExpand(); }

/// The other name of the same matrix: E000 for M000
MCRegister
MipsVFPUExpand::getTransposed(MCRegister Reg,
                              const TargetRegisterClass &RC) const {
  unsigned Size = &RC == &Mips::VFPR_ME2RegClass   ? 2
                  : &RC == &Mips::VFPR_ME3RegClass ? 3
                                                   : 4;
  unsigned Encoding =
      MipsVFPU::getTransposedMatrix(RI->getEncodingValue(Reg), Size);
  for (MCPhysReg Other : RC)
    if (RI->getEncodingValue(Other) == Encoding)
      return Other;
  llvm_unreachable("a matrix without its transposed name");
}

/// Whether a move gives the line of the identity matrix that is at the same
/// place as its register, which is what vidt does.
static bool isIdentityLine(const MachineInstr &MI, const MipsRegisterInfo &RI) {
  unsigned Prefix = MI.getOperand(2).getImm();
  if (MI.getOperand(3).getImm() != MipsVFPU::NoTargetPrefix ||
      Prefix >> 8 != 0xF0)
    return false;
  unsigned Line = RI.getEncodingValue(MI.getOperand(0).getReg()) & 3;
  return (Prefix & 0xFF) == 1u << 2 * Line;
}

/// One access for each part of the register
void MipsVFPUExpand::expandMemory(MachineInstr &MI, unsigned Opcode,
                                  ArrayRef<unsigned> Parts, unsigned Step) {
  MachineBasicBlock &MBB = *MI.getParent();
  const DebugLoc &DL = MI.getDebugLoc();
  bool IsLoad = MI.mayLoad();
  Register Reg = MI.getOperand(0).getReg();
  const MachineOperand &Base = MI.getOperand(1);
  int64_t Offset = MI.getOperand(2).getImm();
  bool Kill = !IsLoad && MI.getOperand(0).isKill();
  bool Undef = !IsLoad && MI.getOperand(0).isUndef();
  for (auto [I, Part] : enumerate(Parts)) {
    bool Last = I + 1 == Parts.size();
    MachineInstrBuilder MIB = BuildMI(MBB, MI, DL, TII->get(Opcode));
    Register PartReg = RI->getSubReg(Reg, Part);
    assert(PartReg && "a register without one of its parts");
    MIB.addReg(PartReg, IsLoad ? RegState::Define : getUndefRegState(Undef))
        .addReg(Base.getReg(), getKillRegState(Base.isKill() && Last))
        .addImm(Offset + I * Step);
    // All the parts may not have a value.
    if (!IsLoad)
      MIB.addReg(Reg, RegState::Implicit | getKillRegState(Kill && Last) |
                          getUndefRegState(Undef));
    MIB.cloneMemRefs(MI);
    MIB->setFlags(MI.getFlags());
  }
}

/// flags: 1 to transpose the first matrix, 2 for the second
void MipsVFPUExpand::expandProduct(MachineInstr &MI, unsigned Opcode,
                                   const TargetRegisterClass &MatrixRC,
                                   bool TwoMatrices) {
  unsigned Flags = MI.getOperand(3).getImm();
  Register S = MI.getOperand(1).getReg(), T = MI.getOperand(2).getReg();
  Register ReadS = S, ReadT = T;
  // vtfm has the product of the rows, as M000 is encoded; vmmul has a name that
  // is already the other way.
  if (bool(Flags & 1) == TwoMatrices)
    ReadS = getTransposed(S, MatrixRC);
  if (TwoMatrices && Flags & 2)
    ReadT = getTransposed(T, MatrixRC);
  // E000 is not a part of M000 for the compiler: what is read is M000.
  auto MIB = BuildMI(*MI.getParent(), MI, MI.getDebugLoc(), TII->get(Opcode),
                     MI.getOperand(0).getReg())
                 .addReg(ReadS, getUndefRegState(ReadS != S))
                 .addReg(ReadT, getUndefRegState(ReadT != T));
  if (ReadS != S)
    MIB.addReg(S, RegState::Implicit);
  if (ReadT != T)
    MIB.addReg(T, RegState::Implicit);
}

bool MipsVFPUExpand::expand(MachineInstr &MI) {
  using namespace Mips;
  static const unsigned Singles[] = {vs00, vs01, vs02, vs03};
  static const unsigned Singles2[] = {vs00, vs01, vs10, vs11};
  static const unsigned Singles3[] = {vs00, vs01, vs02, vs10, vs11,
                                      vs12, vs20, vs21, vs22};
  static const unsigned Singles4[] = {vs00, vs01, vs02, vs03, vs10, vs11,
                                      vs12, vs13, vs20, vs21, vs22, vs23,
                                      vs30, vs31, vs32, vs33};
  static const unsigned Quads[] = {vqc0, vqc1, vqc2, vqc3};
  ArrayRef<unsigned> Vector(Singles);

  MachineBasicBlock &MBB = *MI.getParent();
  const DebugLoc &DL = MI.getDebugLoc();
  unsigned Opcode = MI.getOpcode();

  // One of four instructions, for a pseudo whose first operand is a vector
  auto BySize = [&](unsigned S, unsigned P, unsigned T, unsigned Q) {
    const unsigned All[] = {S, P, T, Q};
    return All[lanesOf(RI->getRegClass(
                   MI.getDesc().operands()[1].RegClass)) - 1];
  };

  switch (Opcode) {
  case PseudoLV_P:
    expandMemory(MI, LV_S, Vector.take_front(2), 4);
    return true;
  case PseudoSV_P:
    expandMemory(MI, SV_S, Vector.take_front(2), 4);
    return true;
  case PseudoLV_T:
    expandMemory(MI, LV_S, Vector.take_front(3), 4);
    return true;
  case PseudoSV_T:
    expandMemory(MI, SV_S, Vector.take_front(3), 4);
    return true;
  case PseudoLV_QU:
    expandMemory(MI, LV_S, Vector, 4);
    return true;
  case PseudoSV_QU:
    expandMemory(MI, SV_S, Vector, 4);
    return true;
  case PseudoLV_M2:
    expandMemory(MI, LV_S, Singles2, 4);
    return true;
  case PseudoSV_M2:
    expandMemory(MI, SV_S, Singles2, 4);
    return true;
  case PseudoLV_M3:
    expandMemory(MI, LV_S, Singles3, 4);
    return true;
  case PseudoSV_M3:
    expandMemory(MI, SV_S, Singles3, 4);
    return true;
  case PseudoLV_M4U:
    expandMemory(MI, LV_S, Singles4, 4);
    return true;
  case PseudoSV_M4U:
    expandMemory(MI, SV_S, Singles4, 4);
    return true;
  case PseudoLV_M4:
    expandMemory(MI, LV_Q, Quads, 16);
    return true;
  case PseudoSV_M4:
    expandMemory(MI, SV_Q, Quads, 16);
    return true;

  case PseudoVMMUL_P:
    expandProduct(MI, VMMUL_P, VFPR_ME2RegClass, true);
    return true;
  case PseudoVMMUL_T:
    expandProduct(MI, VMMUL_T, VFPR_ME3RegClass, true);
    return true;
  case PseudoVMMUL_Q:
    expandProduct(MI, VMMUL_Q, VFPR_ME4RegClass, true);
    return true;
  case PseudoVTFM2_P:
    expandProduct(MI, VTFM2_P, VFPR_ME2RegClass, false);
    return true;
  case PseudoVTFM3_T:
    expandProduct(MI, VTFM3_T, VFPR_ME3RegClass, false);
    return true;
  case PseudoVTFM4_Q:
    expandProduct(MI, VTFM4_Q, VFPR_ME4RegClass, false);
    return true;
  case PseudoVHTFM2_P:
    expandProduct(MI, VHTFM2_P, VFPR_ME2RegClass, false);
    return true;
  case PseudoVHTFM3_T:
    expandProduct(MI, VHTFM3_T, VFPR_ME3RegClass, false);
    return true;
  case PseudoVHTFM4_Q:
    expandProduct(MI, VHTFM4_Q, VFPR_ME4RegClass, false);
    return true;

  VFPU_MORE(PseudoVMTRN): {
    const TargetRegisterClass &RC = Opcode == PseudoVMTRN_P ? VFPR_ME2RegClass
                                    : Opcode == PseudoVMTRN_T
                                        ? VFPR_ME3RegClass
                                        : VFPR_ME4RegClass;
    unsigned Real = Opcode == PseudoVMTRN_P   ? VMMOV_P
                    : Opcode == PseudoVMTRN_T ? VMMOV_T
                                              : VMMOV_Q;
    Register S = MI.getOperand(1).getReg();
    BuildMI(MBB, MI, DL, TII->get(Real), MI.getOperand(0).getReg())
        .addReg(getTransposed(S, RC), RegState::Undef)
        .addReg(S, RegState::Implicit);
    return true;
  }

#define VFPU_MATRIX(OP)                                                        \
  case PseudoV##OP##_P:                                                        \
    MI.setDesc(TII->get(V##OP##_P));                                           \
    return false;                                                              \
  case PseudoV##OP##_T:                                                        \
    MI.setDesc(TII->get(V##OP##_T));                                           \
    return false;                                                              \
  case PseudoV##OP##_Q:                                                        \
    MI.setDesc(TII->get(V##OP##_Q));                                           \
    return false;
    VFPU_MATRIX(MSCL)
    VFPU_MATRIX(MIDT)
    VFPU_MATRIX(MZERO)
    VFPU_MATRIX(MONE)

  VFPU_ALL(PseudoVSELCC): {
    BuildMI(MBB, MI, DL,
            TII->get(BySize(VCMP_S, VCMP_P, VCMP_T, VCMP_Q)))
        .addImm(MI.getOperand(3).getImm())
        .add(MI.getOperand(1))
        .add(MI.getOperand(2));
    // The operands above may be the same registers as those below.
    for (MachineOperand &MO : std::prev(MI.getIterator())->explicit_uses())
      if (MO.isReg())
        MO.setIsKill(false);
    unsigned Move = BySize(VCMOVT_S, VCMOVT_P, VCMOVT_T, VCMOVT_Q);
    BuildMI(MBB, MI, DL, TII->get(Move), MI.getOperand(0).getReg())
        .add(MI.getOperand(5))
        .add(MI.getOperand(4))
        .addImm(6);
    return true;
  }

  VFPU_MORE(PseudoVSELCS): {
    BuildMI(MBB, MI, DL, TII->get(VCMP_S))
        .addImm(MI.getOperand(3).getImm())
        .addReg(MI.getOperand(1).getReg())
        .addReg(MI.getOperand(2).getReg());
    unsigned Move = Opcode == PseudoVSELCS_P   ? VCMOVT_P
                    : Opcode == PseudoVSELCS_T ? VCMOVT_T
                                               : VCMOVT_Q;
    BuildMI(MBB, MI, DL, TII->get(Move), MI.getOperand(0).getReg())
        .add(MI.getOperand(5))
        .add(MI.getOperand(4))
        .addImm(0);
    return true;
  }

  VFPU_ALL(PseudoVSELB_S):
  VFPU_ALL(PseudoVSELB_P):
  VFPU_ALL(PseudoVSELB_T):
  VFPU_ALL(PseudoVSELB_Q): {
    unsigned Compare = BySize(VCMP_S, VCMP_P, VCMP_T, VCMP_Q);
    const unsigned Moves[] = {VCMOVT_S, VCMOVT_P, VCMOVT_T, VCMOVT_Q};
    unsigned Move = Moves[lanesOf(RI->getRegClass(
                              MI.getDesc().operands()[0].RegClass)) - 1];
    // The condition, then the result that decides. What is compared may be in
    // the registers of the two values, so it is not killed here.
    unsigned Condition = MI.getOperand(3).getImm();
    BuildMI(MBB, MI, DL, TII->get(Compare))
        .addImm(Condition & 15)
        .addReg(MI.getOperand(1).getReg())
        .addReg(MI.getOperand(2).getReg());
    BuildMI(MBB, MI, DL, TII->get(Move), MI.getOperand(0).getReg())
        .add(MI.getOperand(5))
        .add(MI.getOperand(4))
        .addImm(Condition >> 4);
    return true;
  }

  case PseudoVBRT:
  case PseudoVBRF:
  VFPU_MORE(PseudoVBRT):
  VFPU_MORE(PseudoVBRF): {
    unsigned Compare = VCMP_S;
    if (Opcode == PseudoVBRT_P || Opcode == PseudoVBRF_P)
      Compare = VCMP_P;
    else if (Opcode == PseudoVBRT_T || Opcode == PseudoVBRF_T)
      Compare = VCMP_T;
    else if (Opcode == PseudoVBRT_Q || Opcode == PseudoVBRF_Q)
      Compare = VCMP_Q;
    bool IsTrue = Opcode == PseudoVBRT || Opcode == PseudoVBRT_P ||
                  Opcode == PseudoVBRT_T || Opcode == PseudoVBRT_Q;
    // The condition, then the result that decides
    unsigned Condition = MI.getOperand(2).getImm();
    BuildMI(MBB, MI, DL, TII->get(Compare))
        .addImm(Condition & 15)
        .add(MI.getOperand(0))
        .add(MI.getOperand(1));
    BuildMI(MBB, MI, DL, TII->get(IsTrue ? BVT : BVF))
        .addImm(Condition >> 4)
        .add(MI.getOperand(3));
    return true;
  }

  VFPU_ALL(PseudoVCMP):
    BuildMI(MBB, MI, DL,
            TII->get(Opcode == PseudoVCMP_S   ? VCMP_S
                     : Opcode == PseudoVCMP_P ? VCMP_P
                     : Opcode == PseudoVCMP_T ? VCMP_T
                                              : VCMP_Q))
        .add(MI.getOperand(1))
        .add(MI.getOperand(2))
        .add(MI.getOperand(3));
    BuildMI(MBB, MI, DL, TII->get(VNOP));
    BuildMI(MBB, MI, DL, TII->get(MFVC), MI.getOperand(0).getReg())
        .addImm(3);
    return true;

  VFPU_ALL(PseudoVMOV): {
    if (Opcode == PseudoVMOV_Q && isIdentityLine(MI, *RI)) {
      BuildMI(MBB, MI, DL, TII->get(VIDT_Q), MI.getOperand(0).getReg());
      return true;
    }
    // One instruction does this when nothing has taken the prefix.
    PrefixOperands P = getPrefixOperands(MI, *RI);
    unsigned Prefix = onlyLanes(MI.getOperand(P.S).getImm(), P.Lanes);
    unsigned All = (1u << P.Lanes) - 1;
    bool Neg = Prefix == (MipsVFPU::NoSourcePrefix | All << 16);
    bool Abs = Prefix == (MipsVFPU::NoSourcePrefix | All << 8);
    if ((!Neg && !Abs) ||
        MI.getOperand(P.D).getImm() != MipsVFPU::NoTargetPrefix)
      break;
    BuildMI(MBB, MI, DL,
            TII->get(Neg ? BySize(VNEG_S, VNEG_P, VNEG_T, VNEG_Q)
                         : BySize(VABS_S, VABS_P, VABS_T, VABS_Q)),
            MI.getOperand(0).getReg())
        .add(MI.getOperand(1));
    return true;
  }

  VFPU_ALL(PseudoVMOVM):
    break;
  default: {
    int Real = Mips::getVFPUInstruction(Opcode);
    if (Real < 0)
      return false;
    break;
  }
  }

  // The prefixes, then the instruction
  PrefixOperands P = getPrefixOperands(MI, *RI);
  if (P.S && changesSource(MI.getOperand(P.S).getImm(), P.Lanes))
    BuildMI(MBB, MI, DL, TII->get(VPFXS))
        .addImm(onlyLanes(MI.getOperand(P.S).getImm(), P.Lanes));
  if (P.T && changesSource(MI.getOperand(P.T).getImm(), P.Lanes))
    BuildMI(MBB, MI, DL, TII->get(VPFXT))
        .addImm(onlyLanes(MI.getOperand(P.T).getImm(), P.Lanes));
  if (P.D && MI.getOperand(P.D).getImm() != MipsVFPU::NoTargetPrefix)
    BuildMI(MBB, MI, DL, TII->get(VPFXD)).addImm(MI.getOperand(P.D).getImm());

  if (P.SourceS == 2) {
    // PseudoVMOVM: what is not written stays.
    unsigned Real = BySize(VMOV_S, VMOV_P, VMOV_T, VMOV_Q);
    BuildMI(MBB, MI, DL, TII->get(Real), MI.getOperand(0).getReg())
        .add(MI.getOperand(2))
        .addReg(MI.getOperand(1).getReg(),
                RegState::Implicit |
                    getUndefRegState(MI.getOperand(1).isUndef()));
    return true;
  }
  MachineInstrBuilder MIB =
      BuildMI(MBB, MI, DL, TII->get(Mips::getVFPUInstruction(Opcode)));
  for (unsigned I = 0, E = MIB->getDesc().getNumOperands(); I != E; ++I)
    MIB.add(MI.getOperand(I));
  MIB.copyImplicitOps(MI);
  MIB->setFlags(MI.getFlags());
  return true;
}

bool MipsVFPUExpand::runOnMachineFunction(MachineFunction &MF) {
  if (!MF.getSubtarget<MipsSubtarget>().hasVFPU())
    return false;
  TII = MF.getSubtarget<MipsSubtarget>().getInstrInfo();
  RI = MF.getSubtarget<MipsSubtarget>().getRegisterInfo();
  bool Changed = false;
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : make_early_inc_range(MBB))
      if (expand(MI)) {
        MI.eraseFromParent();
        Changed = true;
      }
  return Changed;
}
