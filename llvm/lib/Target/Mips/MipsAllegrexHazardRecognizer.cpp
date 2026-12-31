//===- MipsAllegrexHazardRecognizer.cpp - One instruction per cycle -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The scheduler that runs once the registers are chosen only knows latencies.
// This tells it the rest: the Allegrex issues one instruction in each cycle, a
// unit may be busy for several, and the VFPU writes its results in order, so a
// vmov just after a vdot waits, whatever the registers are.
//
//===----------------------------------------------------------------------===//

#include "MipsInstrInfo.h"
#include "MipsSubtarget.h"
#include "llvm/CodeGen/ScheduleDAG.h"
#include "llvm/CodeGen/ScheduleHazardRecognizer.h"
#include "llvm/CodeGen/TargetSchedule.h"

using namespace llvm;

namespace {

class MipsAllegrexHazardRecognizer : public ScheduleHazardRecognizer {
  TargetSchedModel Model;
  unsigned Cycle = 0;
  bool Issued = false;
  SmallVector<unsigned, 8> FreeCycle; // Of each unit
  unsigned LastResult = 0;            // Of the VFPU

  ArrayRef<MCWriteProcResEntry> getUnits(const MachineInstr &MI) const;
  unsigned getVFPUCycles(const MachineInstr &MI) const;

public:
  MipsAllegrexHazardRecognizer(const TargetSubtargetInfo &STI) {
    Model.init(&STI);
    MaxLookAhead = 1;
    Reset();
  }

  void Reset() override {
    Cycle = 0;
    Issued = false;
    FreeCycle.assign(Model.getNumProcResourceKinds(), 0);
    LastResult = 0;
  }
  bool atIssueLimit() const override { return Issued; }
  void AdvanceCycle() override {
    ++Cycle;
    Issued = false;
  }
  HazardType getHazardType(SUnit *SU, int Stalls) override;
  void EmitInstruction(SUnit *SU) override;
};

} // namespace

ArrayRef<MCWriteProcResEntry>
MipsAllegrexHazardRecognizer::getUnits(const MachineInstr &MI) const {
  const MCSchedClassDesc *Class = Model.resolveSchedClass(&MI);
  if (!Class->isValid())
    return {};
  return ArrayRef(Model.getWriteProcResBegin(Class),
                  Model.getWriteProcResEnd(Class));
}

/// How long MI holds the VFPU to write a register, or 0. If more than one, it
/// gives one number after another.
unsigned
MipsAllegrexHazardRecognizer::getVFPUCycles(const MachineInstr &MI) const {
  if (MI.getDesc().getNumDefs())
    for (const MCWriteProcResEntry &Unit : getUnits(MI))
      if (StringRef(Model.getProcResource(Unit.ProcResourceIdx)->Name) ==
          "AllegrexVFPU")
        return Unit.ReleaseAtCycle;
  return 0;
}

ScheduleHazardRecognizer::HazardType
MipsAllegrexHazardRecognizer::getHazardType(SUnit *SU, int Stalls) {
  if (!SU->isInstr() || SU->getInstr()->isTransient())
    return NoHazard;
  const MachineInstr &MI = *SU->getInstr();
  unsigned Start = Cycle + Stalls;
  for (const MCWriteProcResEntry &Unit : getUnits(MI))
    if (Start < FreeCycle[Unit.ProcResourceIdx])
      return Hazard;
  if (unsigned Cycles = getVFPUCycles(MI))
    if (Start + Model.computeInstrLatency(&MI) + 1 <= LastResult + Cycles)
      return Hazard;
  return NoHazard;
}

void MipsAllegrexHazardRecognizer::EmitInstruction(SUnit *SU) {
  if (!SU->isInstr() || SU->getInstr()->isTransient())
    return;
  const MachineInstr &MI = *SU->getInstr();
  Issued = true;
  for (const MCWriteProcResEntry &Unit : getUnits(MI))
    FreeCycle[Unit.ProcResourceIdx] = Cycle + Unit.ReleaseAtCycle;
  if (getVFPUCycles(MI))
    LastResult = std::max(LastResult, Cycle + Model.computeInstrLatency(&MI));
}

ScheduleHazardRecognizer *MipsInstrInfo::CreateTargetPostRAHazardRecognizer(
    const InstrItineraryData *II, const ScheduleDAG *DAG) const {
  if (Subtarget.isAllegrex())
    return new MipsAllegrexHazardRecognizer(Subtarget);
  return TargetInstrInfo::CreateTargetPostRAHazardRecognizer(II, DAG);
}
