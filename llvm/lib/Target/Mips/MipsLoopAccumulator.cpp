//===- MipsLoopAccumulator.cpp - Keep the sum of a loop in hi and lo ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A sum of 64 bits that a loop carries is two registers of 32 bits, so each
// turn moves it to hi and lo, for madd or msub, and back:
//
//   loop:
//     lo = PHI [lo0, before], [lo2, loop]
//     hi = PHI [hi0, before], [hi2, loop]
//     ac = PseudoMTLOHI lo, hi
//     ac2 = PseudoMADD a, b, ac
//     lo2 = PseudoMFLO ac2
//     hi2 = PseudoMFHI ac2
//
// This pass carries ac instead, and takes the two halves out after the loop.
// The Allegrex has a single accumulator: nothing else in the loop may use it.
//
// It also puts the moves to hi and lo that are left just before what uses them,
// so that nothing between the two, a call for instance, has to save them.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsInstrInfo.h"
#include "MipsSubtarget.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineLoopInfo.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/InitializePasses.h"

using namespace llvm;

#define DEBUG_TYPE "mips-loop-accumulator"

namespace {

class MipsLoopAccumulator : public MachineFunctionPass {
public:
  static char ID;
  MipsLoopAccumulator() : MachineFunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips Loop Accumulator"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<MachineLoopInfoWrapperPass>();
    MachineFunctionPass::getAnalysisUsage(AU);
  }

  MachineFunctionProperties getRequiredProperties() const override {
    return MachineFunctionProperties().setIsSSA();
  }

  bool runOnMachineFunction(MachineFunction &MF) override;

private:
  const MipsInstrInfo *TII;
  const TargetRegisterInfo *TRI;
  MachineRegisterInfo *MRI;

  bool usesAccumulator(const MachineInstr &MI) const;
  Register initialValue(Register Reg) const;
  void takeOutAfterLoop(MachineLoop &L, MachineInstr &MoveLo,
                        MachineInstr &MoveHi);
  bool runOnLoop(MachineLoop &L);
  bool moveToUse(MachineInstr &MI);
};

} // namespace

char MipsLoopAccumulator::ID = 0;

INITIALIZE_PASS_BEGIN(MipsLoopAccumulator, DEBUG_TYPE, "Mips Loop Accumulator",
                      false, false)
INITIALIZE_PASS_DEPENDENCY(MachineLoopInfoWrapperPass)
INITIALIZE_PASS_END(MipsLoopAccumulator, DEBUG_TYPE, "Mips Loop Accumulator",
                    false, false)

FunctionPass *llvm::createMipsLoopAccumulatorPass() {
  return new MipsLoopAccumulator();
}

static bool isMultiplyAdd(const MachineInstr &MI) {
  switch (MI.getOpcode()) {
  case Mips::PseudoMADD_ALLEGREX:
  case Mips::PseudoMADDU_ALLEGREX:
  case Mips::PseudoMSUB_ALLEGREX:
  case Mips::PseudoMSUBU_ALLEGREX:
    return true;
  default:
    return false;
  }
}

/// True if MI writes hi or lo, or has an accumulator among its operands.
bool MipsLoopAccumulator::usesAccumulator(const MachineInstr &MI) const {
  for (const MachineOperand &MO : MI.operands())
    if (MO.isReg() && MO.getReg().isVirtual() &&
        TRI->getCommonSubClass(MRI->getRegClass(MO.getReg()),
                               &Mips::ACC64RegClass))
      return true;
  return MI.modifiesRegister(Mips::HI0, TRI) ||
         MI.modifiesRegister(Mips::LO0, TRI) ||
         MI.readsRegister(Mips::HI0, TRI) || MI.readsRegister(Mips::LO0, TRI);
}

/// The register to start from: $zero does not need another one.
Register MipsLoopAccumulator::initialValue(Register Reg) const {
  const MachineInstr *Def = MRI->getVRegDef(Reg);
  while (Def && Def->isFullCopy() && Def->getOperand(1).getReg().isVirtual())
    Def = MRI->getVRegDef(Def->getOperand(1).getReg());
  if (Def && Def->getOpcode() == Mips::ADDiu && Def->getOperand(1).isReg() &&
      Def->getOperand(1).getReg() == Mips::ZERO &&
      Def->getOperand(2).isImm() && Def->getOperand(2).getImm() == 0)
    return Mips::ZERO;
  return Reg;
}

/// The two halves are only wanted after the loop: move them there. All that is
/// after the loop and uses them comes through its only exit.
void MipsLoopAccumulator::takeOutAfterLoop(MachineLoop &L, MachineInstr &MoveLo,
                                           MachineInstr &MoveHi) {
  MachineBasicBlock *Exiting = L.getExitingBlock();
  MachineBasicBlock *Exit = L.getExitBlock();
  if (!Exiting || !Exit)
    return;
  Register Halves[] = {MoveLo.getOperand(0).getReg(),
                       MoveHi.getOperand(0).getReg()};
  bool IsUsed = false;
  for (Register Half : Halves)
    for (const MachineInstr &User : MRI->use_nodbg_instructions(Half)) {
      if (L.contains(User.getParent()))
        return;
      IsUsed = true;
    }

  if (IsUsed) {
    if (Exit->isEHPad())
      return;
    if (Exit->pred_size() != 1) {
      Exit = Exiting->SplitCriticalEdge(Exit, *this);
      if (!Exit)
        return;
    }
    MachineBasicBlock::iterator Place = Exit->getFirstNonPHI();
    for (MachineInstr *Move : {&MoveLo, &MoveHi}) {
      Register Old = Move->getOperand(0).getReg();
      if (MRI->use_nodbg_empty(Old))
        continue;
      Register New = MRI->cloneVirtualRegister(Old);
      BuildMI(*Exit, Place, Move->getDebugLoc(), Move->getDesc(), New)
          .addReg(Move->getOperand(1).getReg());
      SmallSetVector<MachineInstr *, 4> Users;
      for (MachineInstr &User : MRI->use_nodbg_instructions(Old))
        Users.insert(&User);
      for (MachineInstr *User : Users) {
        if (User->isPHI() && User->getParent() == Exit) {
          // It reads its value before the new move. With one predecessor, it is
          // a copy.
          User->setDesc(TII->get(TargetOpcode::COPY));
          User->removeOperand(2);
          User->getOperand(1).setReg(New);
          User->moveBefore(&*Place);
          continue;
        }
        User->substituteRegister(Old, New, 0, *TRI);
      }
      MRI->clearKillFlags(New);
    }
  }
  for (MachineInstr *Move : {&MoveLo, &MoveHi}) {
    MRI->markUsesInDebugValueAsUndef(Move->getOperand(0).getReg());
    Move->eraseFromParent();
  }
}

bool MipsLoopAccumulator::runOnLoop(MachineLoop &L) {
  MachineBasicBlock *Header = L.getHeader();
  MachineBasicBlock *Latch = L.getLoopLatch();
  MachineBasicBlock *Before = L.getLoopPredecessor();
  if (!Latch || !Before || Header->pred_size() != 2 || Header->isEHPad())
    return false;

  // The only move to hi and lo, and the multiply-adds from it.
  MachineInstr *Start = nullptr;
  for (MachineBasicBlock *MBB : L.blocks())
    for (MachineInstr &MI : *MBB)
      if (MI.getOpcode() == Mips::PseudoMTLOHI) {
        if (Start)
          return false;
        Start = &MI;
      }
  if (!Start)
    return false;

  SmallPtrSet<const MachineInstr *, 8> Chain;
  Chain.insert(Start);
  Register Sum = Start->getOperand(0).getReg();
  MachineInstr *MoveLo = nullptr, *MoveHi = nullptr;
  while (!MoveLo && !MoveHi) {
    MachineInstr *Next = nullptr;
    for (MachineInstr &User : MRI->use_nodbg_instructions(Sum)) {
      if (User.getOpcode() == Mips::PseudoMFLO && !MoveLo)
        MoveLo = &User;
      else if (User.getOpcode() == Mips::PseudoMFHI && !MoveHi)
        MoveHi = &User;
      else if (isMultiplyAdd(User) && !Next)
        Next = &User;
      else
        return false;
    }
    if (Next) {
      // A value in the middle would need a second accumulator or more moves.
      if (MoveLo || MoveHi)
        return false;
      Chain.insert(Next);
      Sum = Next->getOperand(0).getReg();
    } else if (!MoveLo || !MoveHi) {
      return false;
    }
  }
  if (Chain.size() < 2)
    return false;
  Chain.insert(MoveLo);
  Chain.insert(MoveHi);
  for (const MachineInstr *MI : Chain)
    if (!L.contains(MI->getParent()))
      return false;

  // What the loop carries
  MachineInstr *Phis[2];
  Register Initial[2];
  const MachineInstr *Moves[] = {MoveLo, MoveHi};
  for (unsigned I = 0; I != 2; ++I) {
    const MachineOperand &Half = Start->getOperand(1 + I);
    if (!Half.getReg().isVirtual() || Half.getSubReg())
      return false;
    MachineInstr *Phi = MRI->getVRegDef(Half.getReg());
    if (!Phi || !Phi->isPHI() || Phi->getParent() != Header ||
        !MRI->hasOneNonDBGUse(Half.getReg()))
      return false;
    unsigned FromLatch = Phi->getOperand(2).getMBB() == Latch ? 1 : 3;
    unsigned FromBefore = 4 - FromLatch;
    if (Phi->getOperand(FromLatch).getReg() !=
            Moves[I]->getOperand(0).getReg() ||
        Phi->getOperand(FromLatch).getSubReg() ||
        Phi->getOperand(FromBefore).getSubReg())
      return false;
    Phis[I] = Phi;
    Initial[I] = Phi->getOperand(FromBefore).getReg();
  }

  for (MachineBasicBlock *MBB : L.blocks())
    for (const MachineInstr &MI : *MBB)
      if (!MI.isDebugInstr() && !Chain.contains(&MI) && usesAccumulator(MI))
        return false;

  Register First = MRI->createVirtualRegister(&Mips::ACC64RegClass);
  for (Register &Reg : Initial) {
    Reg = initialValue(Reg);
    if (Reg.isVirtual())
      MRI->clearKillFlags(Reg);
  }
  BuildMI(*Before, Before->getFirstTerminator(), Start->getDebugLoc(),
          TII->get(Mips::PseudoMTLOHI), First)
      .addReg(Initial[0])
      .addReg(Initial[1]);
  Register Carried = Start->getOperand(0).getReg();
  BuildMI(*Header, Header->begin(), Start->getDebugLoc(),
          TII->get(TargetOpcode::PHI), Carried)
      .addReg(First)
      .addMBB(Before)
      .addReg(Sum)
      .addMBB(Latch);
  Start->eraseFromParent();
  for (MachineInstr *Phi : Phis) {
    MRI->markUsesInDebugValueAsUndef(Phi->getOperand(0).getReg());
    Phi->eraseFromParent();
  }
  MRI->clearKillFlags(Carried);
  MRI->clearKillFlags(Sum);

  takeOutAfterLoop(L, *MoveLo, *MoveHi);
  return true;
}

bool MipsLoopAccumulator::moveToUse(MachineInstr &MI) {
  Register Accumulator = MI.getOperand(0).getReg();
  if (!Accumulator.isVirtual() || !MRI->hasOneNonDBGUse(Accumulator))
    return false;
  MachineInstr &User = *MRI->use_instr_nodbg_begin(Accumulator);
  if (User.isPHI() || User.getParent() != MI.getParent() ||
      MI.getNextNode() == &User)
    return false;
  for (const MachineOperand &MO : MI.uses())
    if (MO.isReg() && MO.getReg().isPhysical() && MO.getReg() != Mips::ZERO)
      return false;
  for (const MachineOperand &MO : MI.uses())
    if (MO.isReg() && MO.getReg().isVirtual())
      MRI->clearKillFlags(MO.getReg());
  MI.moveBefore(&User);
  return true;
}

bool MipsLoopAccumulator::runOnMachineFunction(MachineFunction &MF) {
  const auto &STI = MF.getSubtarget<MipsSubtarget>();
  if (!STI.isAllegrex() || skipFunction(MF.getFunction()))
    return false;
  TII = STI.getInstrInfo();
  TRI = STI.getRegisterInfo();
  MRI = &MF.getRegInfo();
  bool Changed = false;
  auto &MLI = getAnalysis<MachineLoopInfoWrapperPass>().getLI();
  for (MachineLoop *L : MLI.getLoopsInPreorder())
    Changed |= runOnLoop(*L);
  for (MachineBasicBlock &MBB : MF)
    for (MachineInstr &MI : make_early_inc_range(MBB))
      if (MI.getOpcode() == Mips::PseudoMTLOHI)
        Changed |= moveToUse(MI);
  return Changed;
}
