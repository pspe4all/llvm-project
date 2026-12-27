//===- MipsAllegrexInstrInfo.td - Allegrex instructions ----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The integer instructions of the Allegrex, the MIPS II processor of the
// PlayStation Portable, that no other MIPS processor has, or that it encodes
// in its own way. Those it shares with MIPS32r2 are in MipsInstrInfo.td.
//
//===----------------------------------------------------------------------===//

class ALLEGREX_CLO_FM<bits<6> funct> : StdArch {
  bits<5> rd;
  bits<5> rs;

  bits<32> Inst;

  let Inst{31-26} = 0;
  let Inst{25-21} = rs;
  let Inst{20-16} = 0;
  let Inst{15-11} = rd;
  let Inst{10-6}  = 0;
  let Inst{5-0}   = funct;
}

class ALLEGREX_IC_FM<bits<6> funct> : StdArch {
  bits<5> rt;
  bits<5> rd;

  bits<32> Inst;

  let Inst{31-26} = 0x1c;
  let Inst{25-21} = 0;
  let Inst{20-16} = rt;
  let Inst{15-11} = rd;
  let Inst{10-6}  = 0;
  let Inst{5-0}   = funct;
}

class ALLEGREX_CFC0_FM<bits<5> fmt> : StdArch {
  bits<5> rt;
  bits<5> rd;

  bits<32> Inst;

  let Inst{31-26} = 0x10;
  let Inst{25-21} = fmt;
  let Inst{20-16} = rt;
  let Inst{15-11} = rd;
  let Inst{10-0}  = 0;
}

class ALLEGREX_HALT_FM : StdArch {
  bits<32> Inst = 0x70000000;
}

let AdditionalPredicates = [NotInMicroMips] in {
  def CLZ_ALLEGREX : CountLeading0<"clz", GPR32Opnd>, ALLEGREX_CLO_FM<0x16>,
                     ISA_ALLEGREX;
  def CLO_ALLEGREX : CountLeading1<"clo", GPR32Opnd>, ALLEGREX_CLO_FM<0x17>,
                     ISA_ALLEGREX;

  def MADD_ALLEGREX  : MArithR<"madd", 1>, MULT_FM<0, 0x1c>, ISA_ALLEGREX;
  def MADDU_ALLEGREX : MArithR<"maddu", 1>, MULT_FM<0, 0x1d>, ISA_ALLEGREX;
  def MSUB_ALLEGREX  : MArithR<"msub">, MULT_FM<0, 0x2e>, ISA_ALLEGREX;
  def MSUBU_ALLEGREX : MArithR<"msubu">, MULT_FM<0, 0x2f>, ISA_ALLEGREX;

  def MAX_ALLEGREX : ArithLogicR<"max", GPR32Opnd, 1, smax>, ADD_FM<0, 0x2c>,
                     ISA_ALLEGREX;
  def MIN_ALLEGREX : ArithLogicR<"min", GPR32Opnd, 1, smin>, ADD_FM<0, 0x2d>,
                     ISA_ALLEGREX;

  def WSBW : InstSE<(outs GPR32Opnd:$rd), (ins GPR32Opnd:$rt),
                    "wsbw\t$rd, $rt",
                    [(set GPR32Opnd:$rd, (bswap GPR32Opnd:$rt))], FrmR, "wsbw">,
             SEB_FM<3, 0x20>, ISA_ALLEGREX;
  def BITREV_ALLEGREX : InstSE<(outs GPR32Opnd:$rd), (ins GPR32Opnd:$rt),
                      "bitrev\t$rd, $rt",
                      [(set GPR32Opnd:$rd, (bitreverse GPR32Opnd:$rt))], FrmR,
                      "bitrev">,
               SEB_FM<0x14, 0x20>, ISA_ALLEGREX;

  // The control registers of the coprocessor 0: 32 words where the handler of
  // the exceptions saves registers. They have a number and no selection, as the
  // registers of the coprocessor 2.
  let hasSideEffects = 1 in {
    def CFC0 : InstSE<(outs GPR32Opnd:$rt), (ins COP2Opnd:$rd),
                      "cfc0\t$rt, $rd", [], FrmR, "cfc0">,
               ALLEGREX_CFC0_FM<2>, ISA_ALLEGREX;
    def CTC0 : InstSE<(outs COP2Opnd:$rd), (ins GPR32Opnd:$rt),
                      "ctc0\t$rt, $rd", [], FrmR, "ctc0">,
               ALLEGREX_CFC0_FM<6>, ISA_ALLEGREX;
  }

  // The interrupt controller of the processor, and its sleep.
  let hasSideEffects = 1 in {
    def MFIC : InstSE<(outs GPR32Opnd:$rt), (ins GPR32Opnd:$rd),
                      "mfic\t$rt, $rd", [], FrmR, "mfic">,
               ALLEGREX_IC_FM<0x24>, ISA_ALLEGREX;
    def MTIC : InstSE<(outs), (ins GPR32Opnd:$rt, GPR32Opnd:$rd),
                      "mtic\t$rt, $rd", [], FrmR, "mtic">,
               ALLEGREX_IC_FM<0x26>, ISA_ALLEGREX;
    def HALT : InstSE<(outs), (ins), "halt", [], FrmOther, "halt">,
               ALLEGREX_HALT_FM, ISA_ALLEGREX;
  }
}

let DecoderNamespace = "" in {
def PseudoMADD_ALLEGREX  : MAddSubPseudo<MADD_ALLEGREX, MipsMAdd>, ISA_ALLEGREX;
def PseudoMADDU_ALLEGREX : MAddSubPseudo<MADDU_ALLEGREX, MipsMAddu>,
                           ISA_ALLEGREX;
def PseudoMSUB_ALLEGREX  : MAddSubPseudo<MSUB_ALLEGREX, MipsMSub>, ISA_ALLEGREX;
def PseudoMSUBU_ALLEGREX : MAddSubPseudo<MSUBU_ALLEGREX, MipsMSubu>,
                           ISA_ALLEGREX;
}

let AdditionalPredicates = [NotInMicroMips] in {
  // The register of the interrupt controller is always 0.
  def : MipsInstAlias<"mfic $rt", (MFIC GPR32Opnd:$rt, R0), 0>, ISA_ALLEGREX;
  def : MipsInstAlias<"mtic $rt", (MTIC GPR32Opnd:$rt, R0), 0>, ISA_ALLEGREX;
}

// The clearing of a field that andi cannot do. ins writes over its source: with
// a mask that is loaded in one instruction, it wins only if the source dies.
def ClearedFieldPos : SDNodeXForm<imm, [{
  return CurDAG->getTargetConstant(
      llvm::countr_zero(~uint32_t(N->getZExtValue())), SDLoc(N), MVT::i32);
}]>;
def ClearedFieldSize : SDNodeXForm<imm, [{
  return CurDAG->getTargetConstant(
      llvm::popcount(~uint32_t(N->getZExtValue())), SDLoc(N), MVT::i32);
}]>;
def and_clears_field : PatFrag<(ops node:$a, node:$m), (and node:$a, node:$m), [{
  auto *C = dyn_cast<ConstantSDNode>(N->getOperand(1));
  if (!C)
    return false;
  uint32_t Mask = C->getZExtValue();
  if (Mask <= 0xffff || !isShiftedMask_32(~Mask))
    return false;
  bool IsOneInstruction = isInt<16>(int32_t(Mask)) || (Mask & 0xffff) == 0;
  return !IsOneInstruction || N->getOperand(0).hasOneUse();
}]>;
let AdditionalPredicates = [NotInMicroMips], AddedComplexity = 10 in
def : MipsPat<(and_clears_field GPR32:$a, imm:$m),
              (INS R0, (ClearedFieldPos imm:$m), (ClearedFieldSize imm:$m),
                   GPR32:$a)>, ISA_ALLEGREX;
