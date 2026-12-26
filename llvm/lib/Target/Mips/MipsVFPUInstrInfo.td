//===- MipsVFPUInstrInfo.td - Instructions of the VFPU -----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The instructions of the VFPU as the processor has them, for the assembler and
// the disassembler. Those that the code generator chooses are in
// MipsVFPUCodeGen.td.
//
//===----------------------------------------------------------------------===//

def HasVFPU : Predicate<"Subtarget->hasVFPU()">,
              AssemblerPredicate<(all_of FeatureVFPU)>;

def UseVFPUFloat : Predicate<"Subtarget->useVFPUFloat()">;

class ISA_VFPU {
  list<Predicate> InsnPredicates = [HasVFPU];
  list<Predicate> EncodingPredicates = [HasStdEnc];
  string DecoderNamespace = "VFPU";
}

class ISA_VFPU_ALIAS {
  list<Predicate> Predicates = [HasVFPU];
}

//===----------------------------------------------------------------------===//
// Operands
//===----------------------------------------------------------------------===//

// kinds: the first letters of the names; size: how many numbers on a side
class VFPURegAsmOperand<string kinds, int size, string rc> : AsmOperandClass {
  let Name = "VFPU"#kinds#size;
  let ParserMethod = "parseVFPURegister";
  let PredicateMethod = "isVFPUReg<Mips::"#rc#"RegClassID>";
  let RenderMethod = "addVFPURegOperands<Mips::"#rc#"RegClassID>";
}
class VFPURegOperand<RegisterClass rc, string kinds, int size>
    : RegisterOperand<rc, "printVFPURegister"> {
  let ParserMatchClass = VFPURegAsmOperand<kinds, size, !cast<string>(rc)>;
}

def VSOpnd : VFPURegOperand<VFPR_S, "S", 1>;
def VPOpnd : VFPURegOperand<VFPR_P, "CR", 2>;
def VTOpnd : VFPURegOperand<VFPR_T, "CR", 3>;
def VQOpnd : VFPURegOperand<VFPR_Q, "CR", 4>;
def VM2Opnd : VFPURegOperand<VFPR_ME2, "ME", 2>;
def VM3Opnd : VFPURegOperand<VFPR_ME3, "ME", 3>;
def VM4Opnd : VFPURegOperand<VFPR_ME4, "ME", 4>;

// The left factor of vmmul is written the way it is used, but encoded
// transposed.
class VFPUInvertedOperand<RegisterClass rc, int size>
    : VFPURegOperand<rc, "ME", size> {
  let EncoderMethod = "getVFPUTransposedEncoding";
  let DecoderMethod = "DecodeVFPUTransposed<Mips::"#!cast<string>(rc)
                      #"RegClassID>";
}
def VM2TOpnd : VFPUInvertedOperand<VFPR_ME2, 2>;
def VM3TOpnd : VFPUInvertedOperand<VFPR_ME3, 3>;
def VM4TOpnd : VFPUInvertedOperand<VFPR_ME4, 4>;

class VFPUNamedAsmOperand<string name> : AsmOperandClass {
  let Name = "VFPU"#name;
  let ParserMethod = "parseVFPU"#name;
  let PredicateMethod = "isImm";
  let RenderMethod = "addImmOperands";
}
class VFPUNamedOperand<string name> : Operand<i32> {
  let PrintMethod = "printVFPU"#name;
  let ParserMatchClass = VFPUNamedAsmOperand<name>;
}
// The condition of vcmp, the constant of vcst, the cosine and the sine of vrot
def vfpu_cond : VFPUNamedOperand<"Condition">;
def vfpu_const : VFPUNamedOperand<"Constant">;
def vfpu_rot : VFPUNamedOperand<"Rotation">;
// [x,-y,|z|,1/2] and [0:1,-1:1,,M]
def vfpu_prefix_source : VFPUNamedOperand<"SourcePrefix">;
def vfpu_prefix_target : VFPUNamedOperand<"TargetPrefix">;
// A constant of 16 bits: a half float
def vfpu_half : VFPUNamedOperand<"Half">;

def VFPUCtrlAsmOperand : AsmOperandClass {
  let Name = "VFPUControl";
  let ParserMethod = "parseVFPUControl";
  let PredicateMethod = "isImm";
  let RenderMethod = "addImmOperands";
}
def vfpu_control : Operand<i32> {
  let PrintMethod = "printVFPUControl";
  let ParserMatchClass = VFPUCtrlAsmOperand;
}

//===----------------------------------------------------------------------===//
// Formats
//===----------------------------------------------------------------------===//

// From a pseudo to the instruction that it becomes
class VFPURel {
  string VFPUName;
  string VFPUKind;
}
def getVFPUInstruction : InstrMapping {
  let FilterClass = "VFPURel";
  let RowFields = ["VFPUName"];
  let ColFields = ["VFPUKind"];
  let KeyCol = ["pseudo"];
  let ValueCols = [["real"]];
}

// base has the bits that never change
class VFPUInst<bits<32> base, dag outs, dag ins, string asmstr, string name>
    : InstSE<outs, ins, asmstr, [], FrmOther, name>, ISA_VFPU {
  let Inst = base;
  let hasSideEffects = 0;
  let AsmVariantName = "";
}

// The size of a vector is in bits 7 and 15.
class VFPUSize<string suffix, int n, RegisterOperand v, RegisterOperand m,
               RegisterOperand mt> {
  string Suffix = suffix;
  int N = n;
  RegisterOperand V = v;
  RegisterOperand M = m;
  RegisterOperand MT = mt;
  bits<32> Bits = !cond(!eq(n, 1) : 0, !eq(n, 2) : 0x80, !eq(n, 3) : 0x8000,
                        true : 0x8080);
}
def VFPU_S : VFPUSize<"s", 1, VSOpnd, VSOpnd, VSOpnd>;
def VFPU_P : VFPUSize<"p", 2, VPOpnd, VM2Opnd, VM2TOpnd>;
def VFPU_T : VFPUSize<"t", 3, VTOpnd, VM3Opnd, VM3TOpnd>;
def VFPU_Q : VFPUSize<"q", 4, VQOpnd, VM4Opnd, VM4TOpnd>;

defvar SPTQ = [VFPU_S, VFPU_P, VFPU_T, VFPU_Q];
defvar PTQ = [VFPU_P, VFPU_T, VFPU_Q];

class VFPU3<bits<32> base, string name, VFPUSize z, RegisterOperand d,
            RegisterOperand s, RegisterOperand t>
    : VFPUInst<!or(base, z.Bits), (outs d:$vd), (ins s:$vs, t:$vt),
               name#"."#z.Suffix#"\t$vd, $vs, $vt", name#"."#z.Suffix>, VFPURel {
  let VFPUName = name#"."#z.Suffix;
  let VFPUKind = "real";
  bits<7> vd;
  bits<7> vs;
  bits<7> vt;
  let Inst{6-0} = vd;
  let Inst{14-8} = vs;
  let Inst{22-16} = vt;
}
class VFPU2<bits<32> base, string name, VFPUSize z, RegisterOperand d,
            RegisterOperand s>
    : VFPUInst<!or(base, z.Bits), (outs d:$vd), (ins s:$vs),
               name#"."#z.Suffix#"\t$vd, $vs", name#"."#z.Suffix>, VFPURel {
  let VFPUName = name#"."#z.Suffix;
  let VFPUKind = "real";
  bits<7> vd;
  bits<7> vs;
  let Inst{6-0} = vd;
  let Inst{14-8} = vs;
}
class VFPU1<bits<32> base, string name, VFPUSize z, RegisterOperand d>
    : VFPUInst<!or(base, z.Bits), (outs d:$vd), (ins),
               name#"."#z.Suffix#"\t$vd", name#"."#z.Suffix> {
  bits<7> vd;
  let Inst{6-0} = vd;
}
// With a constant of 5 bits
class VFPU2I<bits<32> base, string name, VFPUSize z, RegisterOperand d,
             RegisterOperand s, DAGOperand imm>
    : VFPUInst<!or(base, z.Bits), (outs d:$vd), (ins s:$vs, imm:$imm),
               name#"."#z.Suffix#"\t$vd, $vs, $imm", name#"."#z.Suffix> {
  bits<7> vd;
  bits<7> vs;
  bits<5> imm;
  let Inst{6-0} = vd;
  let Inst{14-8} = vs;
  let Inst{20-16} = imm;
}

multiclass VFPU3s<bits<32> base, string name, list<VFPUSize> sizes = SPTQ> {
  foreach z = sizes in
    def _#!toupper(z.Suffix) : VFPU3<base, name, z, z.V, z.V, z.V>;
}
multiclass VFPU2s<bits<32> base, string name, list<VFPUSize> sizes = SPTQ> {
  foreach z = sizes in
    def _#!toupper(z.Suffix) : VFPU2<base, name, z, z.V, z.V>;
}
multiclass VFPU1s<bits<32> base, string name, list<VFPUSize> sizes = SPTQ> {
  foreach z = sizes in
    def _#!toupper(z.Suffix) : VFPU1<base, name, z, z.V>;
}

//===----------------------------------------------------------------------===//
// Vectors
//===----------------------------------------------------------------------===//

defm VADD : VFPU3s<0x60000000, "vadd">;
defm VSUB : VFPU3s<0x60800000, "vsub">;
defm VDIV : VFPU3s<0x63800000, "vdiv">;
defm VMUL : VFPU3s<0x64000000, "vmul">;
defm VMIN : VFPU3s<0x6D000000, "vmin">;
defm VMAX : VFPU3s<0x6D800000, "vmax">;
defm VSCMP : VFPU3s<0x6E800000, "vscmp">;
defm VSGE : VFPU3s<0x6F000000, "vsge">;
defm VSLT : VFPU3s<0x6F800000, "vslt">;
def VSBN_S : VFPU3<0x61000000, "vsbn", VFPU_S, VSOpnd, VSOpnd, VSOpnd>;

foreach z = PTQ in {
  defvar n = !toupper(z.Suffix);
  def VDOT_#n : VFPU3<0x64800000, "vdot", z, VSOpnd, z.V, z.V>;
  def VSCL_#n : VFPU3<0x65000000, "vscl", z, z.V, z.V, VSOpnd>;
  def VHDP_#n : VFPU3<0x66000000, "vhdp", z, VSOpnd, z.V, z.V>;
  def VFAD_#n : VFPU2<0xD0460000, "vfad", z, VSOpnd, z.V>;
  def VAVG_#n : VFPU2<0xD0470000, "vavg", z, VSOpnd, z.V>;
}
def VCRS_T : VFPU3<0x66800000, "vcrs", VFPU_T, VTOpnd, VTOpnd, VTOpnd>;
def VDET_P : VFPU3<0x67000000, "vdet", VFPU_P, VSOpnd, VPOpnd, VPOpnd>;
// These write their result before they have read all their sources.
let Constraints = "@earlyclobber $vd" in {
def VCRSP_T : VFPU3<0xF2800000, "vcrsp", VFPU_T, VTOpnd, VTOpnd, VTOpnd>;
def VQMUL_Q : VFPU3<0xF2800000, "vqmul", VFPU_Q, VQOpnd, VQOpnd, VQOpnd>;
}

defm VMOV : VFPU2s<0xD0000000, "vmov">;
defm VABS : VFPU2s<0xD0010000, "vabs">;
defm VNEG : VFPU2s<0xD0020000, "vneg">;
defm VSAT0 : VFPU2s<0xD0040000, "vsat0">;
defm VSAT1 : VFPU2s<0xD0050000, "vsat1">;
defm VRCP : VFPU2s<0xD0100000, "vrcp">;
defm VRSQ : VFPU2s<0xD0110000, "vrsq">;
defm VSIN : VFPU2s<0xD0120000, "vsin">;
defm VCOS : VFPU2s<0xD0130000, "vcos">;
defm VEXP2 : VFPU2s<0xD0140000, "vexp2">;
defm VLOG2 : VFPU2s<0xD0150000, "vlog2">;
defm VSQRT : VFPU2s<0xD0160000, "vsqrt">;
defm VASIN : VFPU2s<0xD0170000, "vasin">;
defm VNRCP : VFPU2s<0xD0180000, "vnrcp">;
defm VNSIN : VFPU2s<0xD01A0000, "vnsin">;
defm VREXP2 : VFPU2s<0xD01C0000, "vrexp2">;
defm VOCP : VFPU2s<0xD0440000, "vocp">;
defm VSGN : VFPU2s<0xD04A0000, "vsgn">;

defm VIDT : VFPU1s<0xD0030000, "vidt">;
defm VZERO : VFPU1s<0xD0060000, "vzero">;
defm VONE : VFPU1s<0xD0070000, "vone">;

// The generator of random numbers has a state.
let hasSideEffects = 1 in {
  def VRNDS_S : VFPUInst<0xD0200000, (outs), (ins VSOpnd:$vs), "vrnds.s\t$vs",
                         "vrnds.s"> {
    bits<7> vs;
    let Inst{14-8} = vs;
  }
  defm VRNDI : VFPU1s<0xD0210000, "vrndi">;
  defm VRNDF1 : VFPU1s<0xD0220000, "vrndf1">;
  defm VRNDF2 : VFPU1s<0xD0230000, "vrndf2">;
}

// Other shapes
def VF2H_P : VFPU2<0xD0320000, "vf2h", VFPU_P, VSOpnd, VPOpnd>;
def VF2H_Q : VFPU2<0xD0320000, "vf2h", VFPU_Q, VPOpnd, VQOpnd>;
def VH2F_S : VFPU2<0xD0330000, "vh2f", VFPU_S, VPOpnd, VSOpnd>;
def VH2F_P : VFPU2<0xD0330000, "vh2f", VFPU_P, VQOpnd, VPOpnd>;
def VSBZ_S : VFPU2<0xD0360000, "vsbz", VFPU_S, VSOpnd, VSOpnd>;
def VLGB_S : VFPU2<0xD0370000, "vlgb", VFPU_S, VSOpnd, VSOpnd>;
def VUC2I_S : VFPU2<0xD0380000, "vuc2i", VFPU_S, VQOpnd, VSOpnd>;
def VC2I_S : VFPU2<0xD0390000, "vc2i", VFPU_S, VQOpnd, VSOpnd>;
def VUS2I_S : VFPU2<0xD03A0000, "vus2i", VFPU_S, VPOpnd, VSOpnd>;
def VUS2I_P : VFPU2<0xD03A0000, "vus2i", VFPU_P, VQOpnd, VPOpnd>;
def VS2I_S : VFPU2<0xD03B0000, "vs2i", VFPU_S, VPOpnd, VSOpnd>;
def VS2I_P : VFPU2<0xD03B0000, "vs2i", VFPU_P, VQOpnd, VPOpnd>;
def VI2UC_Q : VFPU2<0xD03C0000, "vi2uc", VFPU_Q, VSOpnd, VQOpnd>;
def VI2C_Q : VFPU2<0xD03D0000, "vi2c", VFPU_Q, VSOpnd, VQOpnd>;
def VI2US_P : VFPU2<0xD03E0000, "vi2us", VFPU_P, VSOpnd, VPOpnd>;
def VI2US_Q : VFPU2<0xD03E0000, "vi2us", VFPU_Q, VPOpnd, VQOpnd>;
def VI2S_P : VFPU2<0xD03F0000, "vi2s", VFPU_P, VSOpnd, VPOpnd>;
def VI2S_Q : VFPU2<0xD03F0000, "vi2s", VFPU_Q, VPOpnd, VQOpnd>;
defm VSRT1 : VFPU2s<0xD0400000, "vsrt1", [VFPU_Q]>;
defm VSRT2 : VFPU2s<0xD0410000, "vsrt2", [VFPU_Q]>;
defm VBFY1 : VFPU2s<0xD0420000, "vbfy1", [VFPU_P, VFPU_Q]>;
defm VBFY2 : VFPU2s<0xD0430000, "vbfy2", [VFPU_Q]>;
def VSOCP_S : VFPU2<0xD0450000, "vsocp", VFPU_S, VPOpnd, VSOpnd>;
def VSOCP_P : VFPU2<0xD0450000, "vsocp", VFPU_P, VQOpnd, VPOpnd>;
defm VSRT3 : VFPU2s<0xD0480000, "vsrt3", [VFPU_Q]>;
defm VSRT4 : VFPU2s<0xD0490000, "vsrt4", [VFPU_Q]>;
def VT4444_Q : VFPU2<0xD0590000, "vt4444", VFPU_Q, VPOpnd, VQOpnd>;
def VT5551_Q : VFPU2<0xD05A0000, "vt5551", VFPU_Q, VPOpnd, VQOpnd>;
def VT5650_Q : VFPU2<0xD05B0000, "vt5650", VFPU_Q, VPOpnd, VQOpnd>;

foreach z = SPTQ in {
  defvar n = !toupper(z.Suffix);
  def VF2IN_#n : VFPU2I<0xD2000000, "vf2in", z, z.V, z.V, uimm5>;
  def VF2IZ_#n : VFPU2I<0xD2200000, "vf2iz", z, z.V, z.V, uimm5>;
  def VF2IU_#n : VFPU2I<0xD2400000, "vf2iu", z, z.V, z.V, uimm5>;
  def VF2ID_#n : VFPU2I<0xD2600000, "vf2id", z, z.V, z.V, uimm5>;
  def VI2F_#n : VFPU2I<0xD2800000, "vi2f", z, z.V, z.V, uimm5>;

  def VCST_#n : VFPUInst<!or(0xD0600000, z.Bits), (outs z.V:$vd),
                         (ins vfpu_const:$imm),
                         "vcst."#z.Suffix#"\t$vd, $imm", "vcst."#z.Suffix> {
    bits<7> vd;
    bits<5> imm;
    let Inst{6-0} = vd;
    let Inst{20-16} = imm;
  }

  let Defs = [VFPU_CC] in
    def VCMP_#n : VFPUInst<!or(0x6C000000, z.Bits), (outs),
                           (ins vfpu_cond:$cond, z.V:$vs, z.V:$vt),
                           "vcmp."#z.Suffix#"\t$cond, $vs, $vt",
                           "vcmp."#z.Suffix> {
      bits<4> cond;
      bits<7> vs;
      bits<7> vt;
      let Inst{3-0} = cond;
      let Inst{14-8} = vs;
      let Inst{22-16} = vt;
    }

  let Uses = [VFPU_CC], Constraints = "$vd = $old" in {
    foreach w = [["T", "vcmovt", "0"], ["F", "vcmovf", "1"]] in
      def VCMOV#w[0]#_#n
          : VFPUInst<!or(0xD2A00000, z.Bits,
                         !if(!eq(w[2], "1"), 0x80000, 0)),
                     (outs z.V:$vd), (ins z.V:$old, z.V:$vs, uimm3:$cc),
                     w[1]#"."#z.Suffix#"\t$vd, $vs, $cc", w[1]#"."#z.Suffix> {
        bits<7> vd;
        bits<7> vs;
        bits<3> cc;
        let Inst{6-0} = vd;
        let Inst{14-8} = vs;
        let Inst{18-16} = cc;
      }
  }
}

def VWBN_S : VFPUInst<0xD3000000, (outs VSOpnd:$vd),
                      (ins VSOpnd:$vs, uimm8:$imm), "vwbn.s\t$vd, $vs, $imm",
                      "vwbn.s"> {
  bits<7> vd;
  bits<7> vs;
  bits<8> imm;
  let Inst{6-0} = vd;
  let Inst{14-8} = vs;
  let Inst{23-16} = imm;
}

//===----------------------------------------------------------------------===//
// Matrices
//===----------------------------------------------------------------------===//

foreach z = PTQ in {
  defvar n = !toupper(z.Suffix);
  def VMMUL_#n : VFPU3<0xF0000000, "vmmul", z, z.M, z.MT, z.M>;
  def VMSCL_#n : VFPU3<0xF2000000, "vmscl", z, z.M, z.M, VSOpnd>;
  def VMMOV_#n : VFPU2<0xF3800000, "vmmov", z, z.M, z.M>;
  def VMIDT_#n : VFPU1<0xF3830000, "vmidt", z, z.M>;
  def VMZERO_#n : VFPU1<0xF3860000, "vmzero", z, z.M>;
  def VMONE_#n : VFPU1<0xF3870000, "vmone", z, z.M>;
  let Constraints = "@earlyclobber $vd" in
  def VROT_#n : VFPU2I<0xF3A00000, "vrot", z, z.V, VSOpnd, vfpu_rot>;
}
// The rows of the matrix are what multiplies the vector: M000 gives its
// transposed product, and E000 the product of its columns.
def VTFM2_P : VFPU3<0xF0800000, "vtfm2", VFPU_P, VPOpnd, VM2Opnd, VPOpnd>;
def VTFM3_T : VFPU3<0xF1000000, "vtfm3", VFPU_T, VTOpnd, VM3Opnd, VTOpnd>;
def VTFM4_Q : VFPU3<0xF1800000, "vtfm4", VFPU_Q, VQOpnd, VM4Opnd, VQOpnd>;
// The last number of the vector is taken as 1. The size bits are those of the
// size below.
class VHTFM<bits<32> base, string name, RegisterOperand d, RegisterOperand m,
            RegisterOperand t> : VFPU3<base, name, VFPU_S, d, m, t>;
def VHTFM2_P : VHTFM<0xF0800000, "vhtfm2", VPOpnd, VM2Opnd, VSOpnd> {
  let AsmString = "vhtfm2.p\t$vd, $vs, $vt";
}
def VHTFM3_T : VHTFM<0xF1000080, "vhtfm3", VTOpnd, VM3Opnd, VPOpnd> {
  let AsmString = "vhtfm3.t\t$vd, $vs, $vt";
}
def VHTFM4_Q : VHTFM<0xF1808000, "vhtfm4", VQOpnd, VM4Opnd, VTOpnd> {
  let AsmString = "vhtfm4.q\t$vd, $vs, $vt";
}

//===----------------------------------------------------------------------===//
// Constants, moves and memory
//===----------------------------------------------------------------------===//

class VFPUImm<bits<32> base, string name, DAGOperand imm_op>
    : VFPUInst<base, (outs VSOpnd:$vt), (ins imm_op:$imm),
               name#"\t$vt, $imm", name> {
  bits<7> vt;
  bits<16> imm;
  let Inst{22-16} = vt;
  let Inst{15-0} = imm;
}
def VIIM_S : VFPUImm<0xDF000000, "viim.s", simm16>;
def VFIM_S : VFPUImm<0xDF800000, "vfim.s", vfpu_half>;

def MFV : VFPUInst<0x48600000, (outs GPR32Opnd:$rt), (ins VSOpnd:$vd),
                   "mfv\t$rt, $vd", "mfv"> {
  bits<5> rt;
  bits<7> vd;
  let Inst{20-16} = rt;
  let Inst{6-0} = vd;
}
def MTV : VFPUInst<0x48E00000, (outs VSOpnd:$vd), (ins GPR32Opnd:$rt),
                   "mtv\t$rt, $vd", "mtv"> {
  bits<5> rt;
  bits<7> vd;
  let Inst{20-16} = rt;
  let Inst{6-0} = vd;
}

// The control registers: the prefixes, the comparisons, the random numbers
let hasSideEffects = 1 in {
  let Uses = [VFPU_CC] in {
    def MFVC : VFPUInst<0x48600080, (outs GPR32Opnd:$rt),
                        (ins vfpu_control:$ctl), "mfvc\t$rt, $ctl", "mfvc"> {
      bits<5> rt;
      bits<7> ctl;
      let Inst{20-16} = rt;
      let Inst{6-0} = ctl;
    }
    def VMFVC : VFPUInst<0xD0508000, (outs VSOpnd:$vd),
                         (ins vfpu_control:$ctl), "vmfvc\t$vd, $ctl",
                         "vmfvc"> {
      bits<7> vd;
      bits<7> ctl;
      let Inst{6-0} = vd;
      let Inst{14-8} = ctl;
    }
  }
  let Defs = [VFPU_CC] in {
    def MTVC : VFPUInst<0x48E00080, (outs),
                        (ins GPR32Opnd:$rt, vfpu_control:$ctl),
                        "mtvc\t$rt, $ctl", "mtvc"> {
      bits<5> rt;
      bits<7> ctl;
      let Inst{20-16} = rt;
      let Inst{6-0} = ctl;
    }
    def VMTVC : VFPUInst<0xD0510080, (outs),
                         (ins vfpu_control:$ctl, VSOpnd:$vs),
                         "vmtvc\t$ctl, $vs", "vmtvc"> {
      bits<7> ctl;
      bits<7> vs;
      let Inst{6-0} = ctl;
      let Inst{14-8} = vs;
    }
  }

  // What the next instruction does to its operands
  class VFPUPrefix<bits<32> base, string name, DAGOperand op>
      : VFPUInst<base, (outs), (ins op:$imm), name#"\t$imm", name> {
    bits<20> imm;
    let Inst{19-0} = imm;
  }
  def VPFXS : VFPUPrefix<0xDC000000, "vpfxs", vfpu_prefix_source>;
  def VPFXT : VFPUPrefix<0xDD000000, "vpfxt", vfpu_prefix_source>;
  def VPFXD : VFPUPrefix<0xDE000000, "vpfxd", vfpu_prefix_target>;

  def VNOP : VFPUInst<0xFFFF0000, (outs), (ins), "vnop", "vnop">;
  def VSYNC : VFPUInst<0xFFFF0320, (outs), (ins), "vsync", "vsync">;
  def VFLUSH : VFPUInst<0xFFFF040D, (outs), (ins), "vflush", "vflush">;
}

// The two low bits of the offset have other uses.
def mem_vfpu : MemoryOffset<simm16, SImmOffsetAsmOperand<14, 2>>;

let DecoderMethod = "DecodeVFPUMem", AddedComplexity = 0 in {
  class VFPUMemS<bits<32> opcode, dag outs, dag ins, string name>
      : VFPUInst<opcode, outs, ins, name#"\t$vt, ${offset}(${base})", name> {
    bits<7> vt;
    bits<5> base;
    bits<16> offset;
    let Inst{25-21} = base;
    let Inst{20-16} = vt{4-0};
    let Inst{15-2} = offset{15-2};
    let Inst{1-0} = vt{6-5};
  }
  // which: bit 1, that says which half or that the write goes by the buffer
  class VFPUMemQ<bits<32> opcode, dag outs, dag ins, string name,
                 bit which = 0, string more = "">
      : VFPUInst<opcode, outs, ins, name#"\t$vt, ${offset}(${base})"#more, name> {
    bits<7> vt;
    bits<5> base;
    bits<16> offset;
    let Inst{25-21} = base;
    let Inst{20-16} = vt{4-0};
    let Inst{15-2} = offset{15-2};
    let Inst{1} = which;
    let Inst{0} = vt{5};
  }

  let mayLoad = 1, canFoldAsLoad = 1 in {
    def LV_S : VFPUMemS<0xC8000000, (outs VSOpnd:$vt), (ins MemBase:$base, mem_vfpu:$offset), "lv.s">;
    def LV_Q : VFPUMemQ<0xD8000000, (outs VQOpnd:$vt), (ins MemBase:$base, mem_vfpu:$offset), "lv.q">;
  }
  let mayLoad = 1, Constraints = "$vt = $old" in {
    def LVL_Q : VFPUMemQ<0xD4000000, (outs VQOpnd:$vt),
                         (ins MemBase:$base, mem_vfpu:$offset, VQOpnd:$old), "lvl.q", 0>;
    def LVR_Q : VFPUMemQ<0xD4000000, (outs VQOpnd:$vt),
                         (ins MemBase:$base, mem_vfpu:$offset, VQOpnd:$old), "lvr.q", 1>;
  }
  let mayStore = 1 in {
    def SV_S : VFPUMemS<0xE8000000, (outs), (ins VSOpnd:$vt, MemBase:$base, mem_vfpu:$offset), "sv.s">;
    def SV_Q : VFPUMemQ<0xF8000000, (outs), (ins VQOpnd:$vt, MemBase:$base, mem_vfpu:$offset), "sv.q">;
    def SVL_Q : VFPUMemQ<0xF4000000, (outs), (ins VQOpnd:$vt, MemBase:$base, mem_vfpu:$offset),
                         "svl.q", 0>;
    def SVR_Q : VFPUMemQ<0xF4000000, (outs), (ins VQOpnd:$vt, MemBase:$base, mem_vfpu:$offset),
                         "svr.q", 1>;
    def SV_Q_WB : VFPUMemQ<0xF8000000, (outs), (ins VQOpnd:$vt, MemBase:$base, mem_vfpu:$offset),
                           "sv.q", 1, ", wb">;
  }
}

// An address that is only a multiple of 4
let mayLoad = 1 in
def ULV_Q : MipsAsmPseudoInst<(outs VQOpnd:$vt), (ins MemBase:$base, mem_vfpu:$offset),
                              "ulv.q\t$vt, ${offset}(${base})">;
let mayStore = 1 in
def USV_Q : MipsAsmPseudoInst<(outs), (ins VQOpnd:$vt, MemBase:$base, mem_vfpu:$offset),
                              "usv.q\t$vt, ${offset}(${base})">;

// Branches on one of the results of a comparison
let isBranch = 1, isTerminator = 1, hasDelaySlot = 1, Uses = [VFPU_CC],
    Defs = [R1] in {
  class VFPUBranch<bits<32> base, string name>
      : VFPUInst<base, (outs), (ins uimm3:$cc, brtarget:$offset),
                 name#"\t$cc, $offset", name> {
    bits<3> cc;
    bits<16> offset;
    let Inst{20-18} = cc;
    let Inst{15-0} = offset;
  }
  def BVF : VFPUBranch<0x49000000, "bvf">;
  def BVT : VFPUBranch<0x49010000, "bvt">;
  def BVFL : VFPUBranch<0x49020000, "bvfl">;
  def BVTL : VFPUBranch<0x49030000, "bvtl">;
}

// Conditions on one vector, and those that need none
foreach z = SPTQ in {
  defvar inst = !cast<Instruction>("VCMP_"#!toupper(z.Suffix));
  defvar zero = !cast<Register>(!if(!eq(z.N, 1), "S000",
                                    "C000_"#!toupper(z.Suffix)));
  def : InstAlias<"vcmp."#z.Suffix#" $cond, $vs",
                  (inst vfpu_cond:$cond, z.V:$vs, zero), 0>,
        ISA_VFPU_ALIAS;
  def : InstAlias<"vcmp."#z.Suffix#" $cond",
                  (inst vfpu_cond:$cond, zero, zero), 0>,
        ISA_VFPU_ALIAS;
}
