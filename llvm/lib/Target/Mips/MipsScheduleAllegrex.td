//=- MipsScheduleAllegrex.td - Allegrex Scheduling Definitions -*- tablegen -*-//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The Allegrex issues one instruction at a time, in order, and waits by itself
// for a result that is not ready. The figures of the caches are not here.
//
// All are measured on a PSP, with the hardware counters of the processor. In
// the VFPU, an instruction that works on one number at a time gives the last
// one first: the latency here is that of the first one, thus of all.
//
//===----------------------------------------------------------------------===//

def MipsAllegrexModel : SchedMachineModel {
  let IssueWidth = 1;
  let MicroOpBufferSize = 0;
  let LoadLatency = 3;
  let MispredictPenalty = 3;
  let HighLatency = 34;
  let PostRAScheduler = 1;
  // An instruction that is not below takes one cycle.
  let CompleteModel = 0;
}

let SchedModel = MipsAllegrexModel in {

def AllegrexIssue : ProcResource<1> { let BufferSize = 0; }
def AllegrexMDU   : ProcResource<1> { let BufferSize = 0; }
def AllegrexFDiv  : ProcResource<1> { let BufferSize = 0; }
// A load or a store that follows a store waits for the memory.
def AllegrexMem   : ProcResource<1> { let BufferSize = 0; }

def AllegrexWriteALU : SchedWriteRes<[AllegrexIssue]>;
def AllegrexWriteLoad : SchedWriteRes<[AllegrexIssue, AllegrexMem]> {
  let Latency = 3;
}
def AllegrexWriteStore : SchedWriteRes<[AllegrexIssue, AllegrexMem]> {
  let ReleaseAtCycles = [1, 3];
}
def AllegrexWriteMul : SchedWriteRes<[AllegrexIssue, AllegrexMDU]> {
  let Latency = 3;
}
def AllegrexWriteMAdd : SchedWriteRes<[AllegrexIssue, AllegrexMDU]> {
  let Latency = 3;
  let ReleaseAtCycles = [1, 4];
}
def AllegrexWriteDiv : SchedWriteRes<[AllegrexIssue, AllegrexMDU]> {
  let Latency = 34; // 18 for small numbers
  let ReleaseAtCycles = [1, 34];
}
def AllegrexWriteFPU : SchedWriteRes<[AllegrexIssue]> { let Latency = 5; }
def AllegrexWriteFCmp : SchedWriteRes<[AllegrexIssue]>;
// From the memory or from the processor to the FPU, the result is there after
// three cycles, but nothing writes to the same register before five. The next
// instruction often does, once the registers are chosen: four gives better code
// than three.
def AllegrexWriteToFPU : SchedWriteRes<[AllegrexIssue]> { let Latency = 4; }
def AllegrexWriteLoadFPU : SchedWriteRes<[AllegrexIssue, AllegrexMem]> {
  let Latency = 4;
}
def AllegrexWriteFromFPU : SchedWriteRes<[AllegrexIssue]> { let Latency = 3; }
def AllegrexWriteFDiv : SchedWriteRes<[AllegrexIssue, AllegrexFDiv]> {
  let Latency = 31;
  let ReleaseAtCycles = [1, 30];
}
def AllegrexWriteFSqrt : SchedWriteRes<[AllegrexIssue, AllegrexFDiv]> {
  let Latency = 30;
  let ReleaseAtCycles = [1, 29];
}

def : InstRW<[AllegrexWriteALU], (instrs ADDiu, ADDu, SUBu, AND, ANDi, OR, ORi,
                                  XOR, XORi, NOR, LUi, SLL, SRL, SRA, SLLV,
                                  SRLV, SRAV, SLT, SLTu, SLTi, SLTiu, ROTR,
                                  ROTRV, SEB, SEH, WSBH, EXT, INS, MOVZ_I_I,
                                  MOVN_I_I, CLZ_ALLEGREX, CLO_ALLEGREX,
                                  MAX_ALLEGREX, MIN_ALLEGREX, WSBW,
                                  BITREV_ALLEGREX)>;

def : InstRW<[AllegrexWriteStore], (instrs SW, SH, SB, SWC1)>;

def : InstRW<[AllegrexWriteLoad], (instrs LW, LH, LHu, LB, LBu, LWL, LWR)>;

def : InstRW<[AllegrexWriteMul], (instrs MULT, MULTu, PseudoMULT, PseudoMULTu)>;

def : InstRW<[AllegrexWriteMAdd], (instrs MADD_ALLEGREX, MADDU_ALLEGREX,
                                   MSUB_ALLEGREX, MSUBU_ALLEGREX,
                                   PseudoMADD_ALLEGREX, PseudoMADDU_ALLEGREX,
                                   PseudoMSUB_ALLEGREX,
                                   PseudoMSUBU_ALLEGREX)>;

def : InstRW<[AllegrexWriteDiv], (instrs SDIV, UDIV, PseudoSDIV, PseudoUDIV)>;

def : InstRW<[AllegrexWriteFPU], (instrs FADD_S, FSUB_S, FMUL_S, FMOV_S,
                                  FNEG_S, FABS_S, CVT_S_W,
                                  CVT_W_S, TRUNC_W_S, ROUND_W_S, CEIL_W_S,
                                  FLOOR_W_S)>;

def : InstRW<[AllegrexWriteFCmp], (instrs FCMP_S32)>;

def : InstRW<[AllegrexWriteToFPU], (instrs MTC1)>;
def : InstRW<[AllegrexWriteLoadFPU], (instrs LWC1)>;
def : InstRW<[AllegrexWriteFromFPU], (instrs MFC1)>;

def : InstRW<[AllegrexWriteFDiv], (instrs FDIV_S)>;
def : InstRW<[AllegrexWriteFSqrt], (instrs FSQRT_S)>;

// The VFPU: cycles before the next instruction, and before the result. The
// pseudos are those of MipsVFPUCodeGen.td.
def AllegrexVFPU : ProcResource<1> { let BufferSize = 0; }

class AllegrexVFPUWrite<int throughput, int latency>
    : SchedWriteRes<[AllegrexIssue, AllegrexVFPU]> {
  let Latency = latency;
  let ReleaseAtCycles = [1, throughput];
}

// Those that may need prefixes, one cycle for each: they are still a part of the
// pseudo when the order is chosen.
class AllegrexPrefixes<int count>
    : SchedPredicate<"countMipsVFPUPrefixes(*MI) == "#count>;
class AllegrexPrefixed<int count, int latency>
    : SchedWriteRes<[AllegrexIssue, AllegrexVFPU]> {
  let Latency = !add(count, latency);
  let ReleaseAtCycles = [!add(count, 1), !add(count, 1)];
}
foreach latency = [3, 5, 7] in {
  foreach count = [0, 1, 2, 3] in
    def AllegrexWriteVPrefixed#latency#_#count
        : AllegrexPrefixed<count, latency>;
  def AllegrexWriteVPrefixed#latency : SchedWriteVariant<[
    SchedVar<AllegrexPrefixes<1>,
             [!cast<SchedWrite>("AllegrexWriteVPrefixed"#latency#"_1")]>,
    SchedVar<AllegrexPrefixes<2>,
             [!cast<SchedWrite>("AllegrexWriteVPrefixed"#latency#"_2")]>,
    SchedVar<AllegrexPrefixes<3>,
             [!cast<SchedWrite>("AllegrexWriteVPrefixed"#latency#"_3")]>,
    SchedVar<NoSchedPred,
             [!cast<SchedWrite>("AllegrexWriteVPrefixed"#latency#"_0")]>]>;
}
def : InstRW<[AllegrexWriteVPrefixed3], (instregex "^PseudoVMOVM?_[SPTQ]$")>;
def : InstRW<[AllegrexWriteVPrefixed5],
             (instregex "^PseudoV(ADD|SUB|MUL|MIN|MAX|SCL)_[SPTQ]$")>;
def : InstRW<[AllegrexWriteVPrefixed7], (instregex "^PseudoV(DOT|HDP)_[PTQ]$")>;

def AllegrexWriteVMove : AllegrexVFPUWrite<1, 3>;
def : InstRW<[AllegrexWriteVMove],
             (instregex "^VMOV_[SPTQ]$",
                        "^(Pseudo)?V(SAT0|SAT1|ABS|NEG|ZERO|ONE|"
                        "CST)_[SPTQ]$", "^VCMP_[SPTQ]$",
                        "^VU?[SC]2I_[SP]$",
                        "^VI2U?[SC]_[PQ]$", "^VT(4444|5551|5650)_Q$",
                        "^VIDT_[SPTQ]$", "^VRNDS_S$", "^VM[TF]VC$",
                        "^PseudoVBR[TF](_[PTQ])?$")>;

def AllegrexWriteVAdd : AllegrexVFPUWrite<1, 5>;
def : InstRW<[AllegrexWriteVAdd],
             (instregex "^V(ADD|SUB|MUL|SCL|MIN|MAX)_[SPTQ]$",
                        "^(Pseudo)?V(OCP|CMOVT|CMOVF|SGN|SGE|SLT|"
                        "SCMP)_[SPTQ]$",
                        "^VF2I[NZUD]_[SPTQ]$", "^VI2F_[SPTQ]$",
                        "^V[FI]IM_S$", "^VSOCP_[SP]$", "^VBFY[12]_[PQ]$",
                        "^VSRT[1234]_Q$", "^VF2H_[PQ]$", "^VH2F_[SP]$",
                        "^VLGB_S$", "^VSB[NZ]_S$", "^VWBN_S$", "^VCRS_T$")>;

def AllegrexWriteVDot : AllegrexVFPUWrite<1, 7>;
def : InstRW<[AllegrexWriteVDot],
             (instregex "^V(DOT|HDP)_[PTQ]$",
                        "^(Pseudo)?V(FAD|AVG)_[PTQ]$",
                        "^VDET_P$",
                        "^(Pseudo)?V(RCP|RSQ|SIN|COS|EXP2|LOG2|SQRT|ASIN|"
                        "NRCP|NSIN|REXP2)_S$")>;

// Those that work on one number at a time
def AllegrexWriteVSlow2 : AllegrexVFPUWrite<2, 8>;
def AllegrexWriteVSlow3 : AllegrexVFPUWrite<3, 9>;
def AllegrexWriteVSlow4 : AllegrexVFPUWrite<4, 10>;
def : InstRW<[AllegrexWriteVSlow2],
             (instregex "^(Pseudo)?V(RCP|RSQ|SIN|COS|EXP2|LOG2|SQRT|ASIN|"
                        "NRCP|NSIN|REXP2)_P$",
                        "^(Pseudo)?VROT_[PTQ]$",
                        "^(Pseudo)?VH?TFM2_P$")>;
def : InstRW<[AllegrexWriteVSlow3],
             (instregex "^(Pseudo)?V(RCP|RSQ|SIN|COS|EXP2|LOG2|SQRT|ASIN|"
                        "NRCP|NSIN|REXP2)_T$",
                        "^(Pseudo)?VH?TFM3_T$", "^VCRSP_T$")>;
def : InstRW<[AllegrexWriteVSlow4],
             (instregex "^(Pseudo)?V(RCP|RSQ|SIN|COS|EXP2|LOG2|SQRT|ASIN|"
                        "NRCP|NSIN|REXP2)_Q$",
                        "^(Pseudo)?VH?TFM4_Q$", "^VQMUL_Q$")>;

def AllegrexWriteVRndS : AllegrexVFPUWrite<3, 5>;
def AllegrexWriteVRndP : AllegrexVFPUWrite<6, 8>;
def AllegrexWriteVRndT : AllegrexVFPUWrite<9, 11>;
def AllegrexWriteVRndQ : AllegrexVFPUWrite<12, 14>;
def : InstRW<[AllegrexWriteVRndS], (instregex "^VRND(I|F1|F2)_S$")>;
def : InstRW<[AllegrexWriteVRndP], (instregex "^VRND(I|F1|F2)_P$")>;
def : InstRW<[AllegrexWriteVRndT], (instregex "^VRND(I|F1|F2)_T$")>;
def : InstRW<[AllegrexWriteVRndQ], (instregex "^VRND(I|F1|F2)_Q$")>;

def AllegrexWriteVDivS : AllegrexVFPUWrite<14, 17>;
def AllegrexWriteVDivP : AllegrexVFPUWrite<28, 31>;
def AllegrexWriteVDivT : AllegrexVFPUWrite<42, 45>;
def AllegrexWriteVDivQ : AllegrexVFPUWrite<56, 59>;
def : InstRW<[AllegrexWriteVDivS], (instregex "^(Pseudo)?VDIV_S$")>;
def : InstRW<[AllegrexWriteVDivP], (instregex "^(Pseudo)?VDIV_P$")>;
def : InstRW<[AllegrexWriteVDivT], (instregex "^(Pseudo)?VDIV_T$")>;
def : InstRW<[AllegrexWriteVDivQ], (instregex "^(Pseudo)?VDIV_Q$")>;

def AllegrexWriteVMatP : AllegrexVFPUWrite<2, 4>;
def AllegrexWriteVMatT : AllegrexVFPUWrite<3, 5>;
def AllegrexWriteVMatQ : AllegrexVFPUWrite<4, 6>;
def : InstRW<[AllegrexWriteVMatP],
             (instregex "^(Pseudo)?VM(MOV|TRN|IDT|ZERO|ONE)_P$")>;
def : InstRW<[AllegrexWriteVMatT],
             (instregex "^(Pseudo)?VM(MOV|TRN|IDT|ZERO|ONE)_T$")>;
def : InstRW<[AllegrexWriteVMatQ],
             (instregex "^(Pseudo)?VM(MOV|TRN|IDT|ZERO|ONE)_Q$")>;

def AllegrexWriteVMSclP : AllegrexVFPUWrite<2, 6>;
def AllegrexWriteVMSclT : AllegrexVFPUWrite<3, 7>;
def AllegrexWriteVMSclQ : AllegrexVFPUWrite<4, 8>;
def : InstRW<[AllegrexWriteVMSclP], (instregex "^(Pseudo)?VMSCL_P$")>;
def : InstRW<[AllegrexWriteVMSclT], (instregex "^(Pseudo)?VMSCL_T$")>;
def : InstRW<[AllegrexWriteVMSclQ], (instregex "^(Pseudo)?VMSCL_Q$")>;

def AllegrexWriteVMMulP : AllegrexVFPUWrite<4, 10>;
def AllegrexWriteVMMulT : AllegrexVFPUWrite<9, 15>;
def AllegrexWriteVMMulQ : AllegrexVFPUWrite<16, 22>;
def : InstRW<[AllegrexWriteVMMulP], (instregex "^(Pseudo)?VMMUL_P$")>;
def : InstRW<[AllegrexWriteVMMulT], (instregex "^(Pseudo)?VMMUL_T$")>;
def : InstRW<[AllegrexWriteVMMulQ], (instregex "^(Pseudo)?VMMUL_Q$")>;

def AllegrexWriteVFromCPU : AllegrexVFPUWrite<1, 3>;
def : InstRW<[AllegrexWriteVFromCPU], (instregex "^MTVC?$")>;
def AllegrexWriteVLoad
    : SchedWriteRes<[AllegrexIssue, AllegrexVFPU, AllegrexMem]> {
  let Latency = 3;
}
def : InstRW<[AllegrexWriteVLoad], (instregex "^LV_[SQ]$", "^LV[LR]_Q$")>;
def AllegrexWriteVSync : AllegrexVFPUWrite<4, 4>;
def AllegrexWriteVFlush : AllegrexVFPUWrite<5, 5>;
def : InstRW<[AllegrexWriteVSync], (instrs VSYNC)>;
def : InstRW<[AllegrexWriteVFlush], (instrs VFLUSH)>;
// The processor waits for these.
def AllegrexWriteVStore : SchedWriteRes<[AllegrexIssue, AllegrexMem]> {
  let ReleaseAtCycles = [5, 7];
}
def AllegrexWriteVToCPU : SchedWriteRes<[AllegrexIssue]> {
  let Latency = 8;
  let ReleaseAtCycles = [6];
}
// The pseudos that become several instructions once the order is chosen
class AllegrexVLoads<int count>
    : SchedWriteRes<[AllegrexIssue, AllegrexVFPU, AllegrexMem]> {
  let Latency = !add(count, 2);
  let ReleaseAtCycles = [count, count, count];
}
class AllegrexVStores<int count>
    : SchedWriteRes<[AllegrexIssue, AllegrexMem]> {
  let ReleaseAtCycles = [!sub(!mul(count, 7), 2), !mul(count, 7)];
}
foreach count = [2, 3, 4, 9, 16] in {
  def AllegrexWriteVLoad#count : AllegrexVLoads<count>;
  def AllegrexWriteVStore#count : AllegrexVStores<count>;
}
foreach part = [["P", "2"], ["T", "3"], ["QU", "4"], ["M2", "4"], ["M3", "9"],
                ["M4", "4"], ["M4U", "16"]] in {
  def : InstRW<[!cast<SchedWrite>("AllegrexWriteVLoad"#part[1])],
               (instregex "^PseudoLV_"#part[0]#"$")>;
  def : InstRW<[!cast<SchedWrite>("AllegrexWriteVStore"#part[1])],
               (instregex "^PseudoSV_"#part[0]#"$")>;
}
// vcmp and vcmov
def AllegrexWriteVSelect : AllegrexVFPUWrite<2, 6> {
  let ReleaseAtCycles = [2, 2];
}
def : InstRW<[AllegrexWriteVSelect], (instregex "^PseudoVSELC[CS]_[SPTQ]$",
                                             "^PseudoVSELB_[SPTQ]_[SPTQ]$")>;
// vcmp, vnop and mfvc
def AllegrexWriteVCmpToCPU : SchedWriteRes<[AllegrexIssue]> {
  let Latency = 10;
  let ReleaseAtCycles = [8];
}
def : InstRW<[AllegrexWriteVCmpToCPU], (instregex "^PseudoVCMP_[SPTQ]$")>;
def : InstRW<[AllegrexWriteVStore], (instregex "^SV_[SQ]$", "^SV[LR]_Q$",
                                               "^SV_Q_WB$")>;
def : InstRW<[AllegrexWriteVToCPU], (instregex "^MFVC?$")>;

}
