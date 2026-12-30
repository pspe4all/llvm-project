//===- MipsFillStalls.cpp - Advance a pointer while a result is awaited ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A loop often has nothing else to do than to advance its pointers while it
// waits for a result, but the schedulers keep an addition after the loads and
// the stores that use the register before it:
//
//   vdot.q  S010, C000, C000           vdot.q  S010, C000, C000
//   vscl.q  C000, C000, S010           addiu   $4, $4, 16
//   sv.q    C000, 0($4)          =>    vscl.q  C000, C000, S010
//   addiu   $4, $4, 16                 bne     $4, $2, loop
//   bne     $4, $2, loop               sv.q    C000, -16($4)
//
// This pass follows the cycles of a block, and where an instruction waits, it
// puts such an addition before it, with other offsets for what it passes.
//
//===----------------------------------------------------------------------===//

#include "Mips.h"
#include "MipsInstrInfo.h"
#include "MipsSubtarget.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/TargetSchedule.h"

using namespace llvm;

#define DEBUG_TYPE "mips-fill-stalls"

namespace {

class MipsFillStalls : public MachineFunctionPass {
public:
  static char ID;
  MipsFillStalls() : MachineFunctionPass(ID) {}

  StringRef getPassName() const override { return "Mips Fill Stalls"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }

  MachineFunctionProperties getRequiredProperties() const override {
    return MachineFunctionProperties().setNoVRegs();
  }

  bool runOnMachineFunction(MachineFunction &MF) override;

private:
  struct Definition {
    const MachineInstr *MI;
    unsigned Operand;
    unsigned Cycle;
  };

  const TargetRegisterInfo *TRI;
  const MachineRegisterInfo *MRI;
  TargetSchedModel Model;
  DenseMap<MCRegUnit, Definition> Definitions;

  unsigned readyCycle(const MachineInstr &MI) const;
  void issue(const MachineInstr &MI, unsigned Cycle);
  bool passes(const MachineInstr &MI, Register Reg, int64_t Step) const;
  MachineInstr *findAddition(MachineInstr &MI, unsigned Cycle) const;
  void hoist(MachineInstr &Add, MachineInstr &Before) const;
  bool runOnBlock(MachineBasicBlock &MBB);
};

} // namespace

char MipsFillStalls::ID = 0;

INITIALIZE_PASS(MipsFillStalls, DEBUG_TYPE,
                "Advance the pointers while a result is awaited", false, false)

FunctionPass *llvm::createMipsFillStallsPass() { return new MipsFillStalls(); }

/// The loads and stores with a register, a base and an offset.
static bool isSimpleMemory(const MachineInstr &MI) {
  switch (MI.getOpcode()) {
  case Mips::LB:
  case Mips::LBu:
  case Mips::LH:
  case Mips::LHu:
  case Mips::LW:
  case Mips::SB:
  case Mips::SH:
  case Mips::SW:
  case Mips::LWC1:
  case Mips::SWC1:
  case Mips::LV_S:
  case Mips::LV_Q:
  case Mips::SV_S:
  case Mips::SV_Q:
    return MI.getOperand(0).isReg() && MI.getOperand(1).isReg() &&
           MI.getOperand(2).isImm();
  default:
    return false;
  }
}

static bool isVFPUMemory(const MachineInstr &MI) {
  switch (MI.getOpcode()) {
  case Mips::LV_S:
  case Mips::LV_Q:
  case Mips::SV_S:
  case Mips::SV_Q:
    return true;
  default:
    return false;
  }
}

/// The first cycle where all that MI reads is there.
unsigned MipsFillStalls::readyCycle(const MachineInstr &MI) const {
  unsigned Ready = 0;
  for (const auto &[Idx, MO] : enumerate(MI.operands())) {
    if (!MO.isReg() || !MO.getReg() || !MO.readsReg())
      continue;
    for (MCRegUnit Unit : TRI->regunits(MO.getReg().asMCReg())) {
      auto It = Definitions.find(Unit);
      if (It == Definitions.end())
        continue;
      const Definition &Def = It->second;
      Ready = std::max(Ready, Def.Cycle + Model.computeOperandLatency(
                                              Def.MI, Def.Operand, &MI, Idx));
    }
  }
  return Ready;
}

void MipsFillStalls::issue(const MachineInstr &MI, unsigned Cycle) {
  for (const auto &[Idx, MO] : enumerate(MI.operands()))
    if (MO.isReg() && MO.getReg() && MO.isDef())
      for (MCRegUnit Unit : TRI->regunits(MO.getReg().asMCReg()))
        Definitions[Unit] = {&MI, unsigned(Idx), Cycle};
}

/// Whether Reg += Step can go from after MI to before it.
bool MipsFillStalls::passes(const MachineInstr &MI, Register Reg,
                            int64_t Step) const {
  if (MI.isDebugInstr())
    return true;
  if (MI.isCall() || MI.isTerminator() || MI.isInlineAsm() || MI.isPosition() ||
      MI.isBundle())
    return false;
  if (!MI.readsRegister(Reg, TRI) && !MI.modifiesRegister(Reg, TRI))
    return true;
  if (!isSimpleMemory(MI) || MI.getOperand(1).getReg() != Reg ||
      TRI->regsOverlap(MI.getOperand(0).getReg(), Reg))
    return false;
  // lv and sv take a multiple of four.
  if (isVFPUMemory(MI) && Step % 4)
    return false;
  return isInt<16>(MI.getOperand(2).getImm() - Step);
}

/// An addition after MI that can go before it, in this cycle.
MachineInstr *MipsFillStalls::findAddition(MachineInstr &MI,
                                           unsigned Cycle) const {
  unsigned Limit = 64;
  MachineBasicBlock &MBB = *MI.getParent();
  for (MachineInstr &Add :
       make_range(std::next(MI.getIterator()), MBB.instr_end())) {
    if (Add.isDebugInstr())
      continue;
    if (Add.isTerminator() || Add.isCall() || Add.isInlineAsm() || !--Limit)
      return nullptr;
    if (Add.getOpcode() != Mips::ADDiu || !Add.getOperand(2).isImm())
      continue;
    Register Reg = Add.getOperand(0).getReg();
    int64_t Step = Add.getOperand(2).getImm();
    if (Reg != Add.getOperand(1).getReg() || MRI->isReserved(Reg) ||
        readyCycle(Add) > Cycle)
      continue;
    if (all_of(make_range(MI.getIterator(), Add.getIterator()),
               [&](const MachineInstr &Passed) {
                 return passes(Passed, Reg, Step);
               }))
      return &Add;
  }
  return nullptr;
}

void MipsFillStalls::hoist(MachineInstr &Add, MachineInstr &Before) const {
  Register Reg = Add.getOperand(0).getReg();
  int64_t Step = Add.getOperand(2).getImm();
  for (MachineInstr &MI :
       make_range(Before.getIterator(), Add.getIterator())) {
    if (MI.isDebugValue()) {
      if (MI.hasDebugOperandForReg(Reg))
        MI.setDebugValueUndef();
    } else if (!MI.isDebugInstr() && MI.readsRegister(Reg, TRI)) {
      MachineOperand &Offset = MI.getOperand(2);
      Offset.setImm(Offset.getImm() - Step);
    }
  }
  Add.moveBefore(&Before);
}

bool MipsFillStalls::runOnBlock(MachineBasicBlock &MBB) {
  bool Changed = false;
  unsigned Cycle = 0;
  Definitions.clear();
  for (MachineInstr &MI : MBB) {
    if (MI.isMetaInstruction())
      continue;
    unsigned Ready = readyCycle(MI);
    for (; Cycle < Ready; ++Cycle) {
      MachineInstr *Add = findAddition(MI, Cycle);
      if (!Add)
        break;
      hoist(*Add, MI);
      issue(*Add, Cycle);
      Changed = true;
    }
    Cycle = std::max(Cycle, Ready);
    issue(MI, Cycle);
    ++Cycle;
  }
  return Changed;
}

bool MipsFillStalls::runOnMachineFunction(MachineFunction &MF) {
  const MipsSubtarget &STI = MF.getSubtarget<MipsSubtarget>();
  if (!STI.isAllegrex() || skipFunction(MF.getFunction()))
    return false;
  TRI = STI.getRegisterInfo();
  MRI = &MF.getRegInfo();
  Model.init(&STI);
  bool Changed = false;
  for (MachineBasicBlock &MBB : MF)
    Changed |= runOnBlock(MBB);
  return Changed;
}
