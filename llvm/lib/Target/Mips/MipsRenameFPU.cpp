//===- MipsRenameFPU.cpp - Do not write an FPU register again too soon ----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// On the Allegrex, mtc1 and lwc1 give their result after three cycles, but
// nothing may write to the same register before five. The register allocator
// often gives the same one to what comes next:
//
//   mtc1    $4, $f0
//   cvt.s.w $f0, $f0    # Waits for two cycles more than it must.
//
// This pass loads another register that is free there. It runs just before the
// scheduler that knows the registers.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsSubtarget.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/CodeGen/LiveRegUnits.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"

using namespace llvm;

#define DEBUG_TYPE "mips-rename-fpu"

STATISTIC(NumRenamed, "Number of registers of the FPU that were renamed");

// How many instructions may be between both writes: the scheduler may still
// bring them closer.
static const unsigned MaxDistance = 12;

// How many instructions around must not write to the new register either.
static const unsigned Margin = 6;

namespace {

class MipsRenameFPU : public MachineFunctionPass {
public:
  static char ID;
  MipsRenameFPU() : MachineFunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips Rename FPU Registers"; }
  bool runOnMachineFunction(MachineFunction &MF) override;
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
  MachineFunctionProperties getRequiredProperties() const override {
    return MachineFunctionProperties().setNoVRegs();
  }

private:
  const TargetRegisterInfo *TRI = nullptr;
  const MachineRegisterInfo *MRI = nullptr;

  bool renameBefore(MachineInstr &Last, const LiveRegUnits &LiveAfter);
  MCRegister findFree(const MachineInstr &First, const MachineInstr &Last,
                      const LiveRegUnits &LiveAfter,
                      const LiveRegUnits &Between) const;
};

} // end anonymous namespace

char MipsRenameFPU::ID = 0;

INITIALIZE_PASS(MipsRenameFPU, DEBUG_TYPE, "Mips Rename FPU Registers", false,
                false)

FunctionPass *llvm::createMipsRenameFPUPass() { return new MipsRenameFPU(); }

static bool isQuickLoad(const MachineInstr &MI) {
  return MI.getOpcode() == Mips::MTC1 || MI.getOpcode() == Mips::LWC1;
}

/// A register that nothing uses from First to Last, whose value nobody wants
/// after Last, and that is not written close to them. The ones that a function
/// saves may not be saved yet.
MCRegister MipsRenameFPU::findFree(const MachineInstr &First,
                                   const MachineInstr &Last,
                                   const LiveRegUnits &LiveAfter,
                                   const LiveRegUnits &Between) const {
  const MachineBasicBlock &MBB = *First.getParent();
  LiveRegUnits Written(*TRI), Read(*TRI);
  unsigned Count = 0;
  for (MachineBasicBlock::const_reverse_iterator I = First.getReverseIterator(),
                                                 E = MBB.rend();
       ++I != E && Count < Margin && !I->isCall(); Count += !I->isDebugInstr())
    LiveRegUnits::accumulateUsedDefed(*I, Written, Read, TRI);
  Count = 0;
  for (MachineBasicBlock::const_iterator I = Last.getIterator(), E = MBB.end();
       ++I != E && Count < Margin && !I->isCall(); Count += !I->isDebugInstr())
    LiveRegUnits::accumulateUsedDefed(*I, Written, Read, TRI);

  for (MCPhysReg Reg : Mips::FGR32RegClass)
    if (!MRI->isReserved(Reg) && LiveAfter.available(Reg) &&
        Between.available(Reg) && Written.available(Reg) &&
        !TRI->isCalleeSavedPhysReg(Reg, *MBB.getParent()))
      return Reg;
  return MCRegister();
}

/// Last writes to a register of the FPU: if mtc1 or lwc1 wrote to it just
/// before, and if all that read it are in between, gives them another one.
bool MipsRenameFPU::renameBefore(MachineInstr &Last,
                                 const LiveRegUnits &LiveAfter) {
  if (Last.isInlineAsm() || Last.isCall() || !Last.getDesc().getNumDefs())
    return false;
  const MachineOperand &Def = Last.getOperand(0);
  if (!Def.isReg() || !Def.isDef() ||
      !Mips::FGR32RegClass.contains(Def.getReg()))
    return false;
  Register Reg = Def.getReg();

  LiveRegUnits Between(*TRI);
  SmallVector<MachineOperand *, 4> Operands;
  unsigned Distance = 0;
  MachineInstr *First = nullptr;
  for (MachineBasicBlock::reverse_iterator I = Last.getReverseIterator(),
                                           E = Last.getParent()->rend();
       I != E && Distance <= MaxDistance; ++I) {
    MachineInstr &MI = *I;
    for (MachineOperand &MO : MI.operands()) {
      if (MO.isRegMask() && MO.clobbersPhysReg(Reg))
        return false;
      if (!MO.isReg() || !MO.getReg() || !TRI->regsOverlap(MO.getReg(), Reg) ||
          &MO == &Def)
        continue;
      if (MO.getReg() != Reg)
        return false;
      if (!MI.isDebugInstr()) {
        // All the instructions of the FPU take any of its registers, so this
        // does not need the operands to be marked as renamable: the ones that
        // are made once the registers are chosen are not.
        if (MI.isInlineAsm() || MO.isImplicit() || MO.isTied())
          return false;
        if (MO.isDef()) {
          if (!isQuickLoad(MI) || &MO != &MI.getOperand(0))
            return false;
          First = &MI;
        }
      }
      Operands.push_back(&MO);
    }
    if (MI.isDebugInstr())
      continue;
    Between.accumulate(MI);
    if (First)
      break;
    ++Distance;
  }
  if (!First)
    return false;

  MCRegister New = findFree(*First, Last, LiveAfter, Between);
  if (!New)
    return false;
  for (MachineOperand *MO : Operands)
    MO->setReg(New);
  ++NumRenamed;
  return true;
}

bool MipsRenameFPU::runOnMachineFunction(MachineFunction &MF) {
  const MipsSubtarget &STI = MF.getSubtarget<MipsSubtarget>();
  if (!STI.isAllegrex() || STI.useSoftFloat() || skipFunction(MF.getFunction()))
    return false;
  TRI = STI.getRegisterInfo();
  MRI = &MF.getRegInfo();

  bool Changed = false;
  LiveRegUnits Live(*TRI);
  for (MachineBasicBlock &MBB : MF) {
    Live.clear();
    Live.addLiveOuts(MBB);
    for (MachineInstr &MI : reverse(MBB)) {
      if (MI.isDebugInstr())
        continue;
      Changed |= renameBefore(MI, Live);
      Live.stepBackward(MI);
    }
  }
  return Changed;
}
