//=- MipsScheduleAllegrex.td - Allegrex Scheduling Definitions -*- tablegen -*-//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The Allegrex issues one instruction at a time, in order, and waits by itself
// for a result that is not ready. The integer and FPU figures are estimates;
// they only tell the scheduler which results are worth waiting for.
//
//===----------------------------------------------------------------------===//

def MipsAllegrexModel : SchedMachineModel {
  let IssueWidth = 1;
  let MicroOpBufferSize = 0;
  let LoadLatency = 2;
  let MispredictPenalty = 3;
  let HighLatency = 36;
  let PostRAScheduler = 1;
  // An instruction that is not below takes one cycle.
  let CompleteModel = 0;
}

let SchedModel = MipsAllegrexModel in {

def AllegrexIssue : ProcResource<1> { let BufferSize = 0; }
def AllegrexMDU   : ProcResource<1> { let BufferSize = 0; }
def AllegrexFDiv  : ProcResource<1> { let BufferSize = 0; }

def AllegrexWriteALU : SchedWriteRes<[AllegrexIssue]>;
def AllegrexWriteLoad : SchedWriteRes<[AllegrexIssue]> { let Latency = 2; }
def AllegrexWriteMul : SchedWriteRes<[AllegrexIssue, AllegrexMDU]> {
  let Latency = 5;
}
def AllegrexWriteDiv : SchedWriteRes<[AllegrexIssue, AllegrexMDU]> {
  let Latency = 36;
  let ReleaseAtCycles = [1, 36];
}
def AllegrexWriteFPU : SchedWriteRes<[AllegrexIssue]> { let Latency = 4; }
def AllegrexWriteFMove : SchedWriteRes<[AllegrexIssue]> { let Latency = 2; }
def AllegrexWriteFDiv : SchedWriteRes<[AllegrexIssue, AllegrexFDiv]> {
  let Latency = 28;
  let ReleaseAtCycles = [1, 28];
}

def : InstRW<[AllegrexWriteALU], (instrs ADDiu, ADDu, SUBu, AND, ANDi, OR, ORi,
                                  XOR, XORi, NOR, LUi, SLL, SRL, SRA, SLLV,
                                  SRLV, SRAV, SLT, SLTu, SLTi, SLTiu, ROTR,
                                  ROTRV, SEB, SEH, WSBH, EXT, INS, MOVZ_I_I,
                                  MOVN_I_I, CLZ_ALLEGREX, CLO_ALLEGREX,
                                  MAX_ALLEGREX, MIN_ALLEGREX, WSBW,
                                  BITREV_ALLEGREX, SW, SH, SB, SWC1)>;

def : InstRW<[AllegrexWriteLoad], (instrs LW, LH, LHu, LB, LBu, LWL, LWR,
                                   LWC1)>;

def : InstRW<[AllegrexWriteMul], (instrs MULT, MULTu, PseudoMULT, PseudoMULTu,
                                  MADD_ALLEGREX, MADDU_ALLEGREX, MSUB_ALLEGREX,
                                  MSUBU_ALLEGREX, PseudoMADD_ALLEGREX,
                                  PseudoMADDU_ALLEGREX, PseudoMSUB_ALLEGREX,
                                  PseudoMSUBU_ALLEGREX)>;

def : InstRW<[AllegrexWriteDiv], (instrs SDIV, UDIV, PseudoSDIV, PseudoUDIV)>;

def : InstRW<[AllegrexWriteFPU], (instrs FADD_S, FSUB_S, FMUL_S, CVT_S_W,
                                  CVT_W_S, TRUNC_W_S, ROUND_W_S, CEIL_W_S,
                                  FLOOR_W_S, FCMP_S32)>;

def : InstRW<[AllegrexWriteFMove], (instrs MTC1, MFC1)>;

def : InstRW<[AllegrexWriteFDiv], (instrs FDIV_S, FSQRT_S)>;

}
