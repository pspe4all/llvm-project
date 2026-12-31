//===- MipsVFPUCodeGen.td - Code generation for the VFPU ---*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// A single number of the VFPU has the type v1f32, not f32: f32 is in the
// registers of the FPU. A bitcast goes from one to the other, and there is
// nothing between them but a general register.
//
// Most instructions here are pseudos that MipsVFPUPasses.cpp replaces after the
// allocation of the registers, because they need one of these:
//
// - Prefixes. An instruction that a prefix can change has it as an operand, so
//   that nothing can come between them.
// - Registers that do not overlap in part. Some instructions write a part of the
//   result before they have read all the sources. They may have the same register
//   as source and result when it is a column, as two columns are the same or
//   have nothing in common, or need the result to be apart from the sources.
//
//===----------------------------------------------------------------------===//

class VFPUPseudo<dag outs, dag ins, list<dag> pattern = []>
    : MipsPseudo<outs, ins, pattern>, ISA_VFPU {
  let hasSideEffects = 0;
  let mayLoad = 0;
  let mayStore = 0;
}
class VFPUMapped<string name, dag outs, dag ins, list<dag> pattern = []>
    : VFPUPseudo<outs, ins, pattern>, VFPURel {
  let VFPUName = name;
  let VFPUKind = "pseudo";
}

// The sizes, with the types
class VFPUTypes<string suffix, ValueType vt, ValueType ivt, RegisterClass rc,
                RegisterClass columns> {
  string Suffix = suffix;
  ValueType VT = vt;
  ValueType IVT = ivt;       // Integers; a single one is still v1f32.
  RegisterClass RC = rc;
  RegisterClass Columns = columns;
}
def VFPU_TS : VFPUTypes<"s", v1f32, v1f32, VFPR_S, VFPR_S>;
def VFPU_TP : VFPUTypes<"p", v2f32, v2i32, VFPR_P, VFPR_CP>;
def VFPU_TT : VFPUTypes<"t", v3f32, v3i32, VFPR_T, VFPR_CT>;
def VFPU_TQ : VFPUTypes<"q", v4f32, v4i32, VFPR_Q, VFPR_CQ>;
defvar TSPTQ = [VFPU_TS, VFPU_TP, VFPU_TT, VFPU_TQ];
defvar TPTQ = [VFPU_TP, VFPU_TT, VFPU_TQ];

defvar NoPS = 0xE4; // [x,y,z,w]
defvar NoPD = 0;

//===----------------------------------------------------------------------===//
// Between the VFPU, the FPU and the general registers
//===----------------------------------------------------------------------===//

let Predicates = [HasVFPU] in {
def : Pat<(v1f32 (bitconvert GPR32:$a)), (MTV GPR32:$a)>;
def : Pat<(i32 (bitconvert (v1f32 VFPR_S:$a))), (MFV VFPR_S:$a)>;
def : Pat<(v1f32 (bitconvert FGR32:$a)), (MTV (MFC1 FGR32:$a))>;
def : Pat<(f32 (bitconvert (v1f32 VFPR_S:$a))), (MTC1 (MFV VFPR_S:$a))>;

foreach z = TPTQ in {
  def : Pat<(z.VT (bitconvert (z.IVT z.RC:$a))), (z.VT z.RC:$a)>;
  def : Pat<(z.IVT (bitconvert (z.VT z.RC:$a))), (z.IVT z.RC:$a)>;
}
def : Pat<(v16f32 (bitconvert (v16i32 VFPR_M4:$a))), (v16f32 VFPR_M4:$a)>;
def : Pat<(v16i32 (bitconvert (v16f32 VFPR_M4:$a))), (v16i32 VFPR_M4:$a)>;
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// The number is how far the last access is. An access in several parts cannot
// have the low half of the address of a symbol.
def vfpuaddr_s : ComplexPattern<iPTR, 2, "selectVFPUAddr<0>">;
def vfpuaddr_q : ComplexPattern<iPTR, 2, "selectVFPUAddr<0>">;
def vfpuaddr_p : ComplexPattern<iPTR, 2, "selectVFPUAddr<4>">;
def vfpuaddr_t : ComplexPattern<iPTR, 2, "selectVFPUAddr<8>">;
def vfpuaddr_uq : ComplexPattern<iPTR, 2, "selectVFPUAddr<12>">;
def vfpuaddr_m3 : ComplexPattern<iPTR, 2, "selectVFPUAddr<32>">;
def vfpuaddr_m4 : ComplexPattern<iPTR, 2, "selectVFPUAddr<48>">;
def vfpuaddr_um4 : ComplexPattern<iPTR, 2, "selectVFPUAddr<60>">;

def vfpu_load16 : PatFrag<(ops node:$a), (load node:$a), [{
  return cast<LoadSDNode>(N)->getAlign() >= Align(16);
}]>;
def vfpu_store16 : PatFrag<(ops node:$v, node:$a), (store node:$v, node:$a), [{
  return cast<StoreSDNode>(N)->getAlign() >= Align(16);
}]>;

class VFPULoadPseudo<RegisterClass rc>
    : VFPUPseudo<(outs rc:$vt), (ins MemBase:$base, mem_vfpu:$offset)> {
  let mayLoad = 1;
}
class VFPUStorePseudo<RegisterClass rc>
    : VFPUPseudo<(outs), (ins rc:$vt, MemBase:$base, mem_vfpu:$offset)> {
  let mayStore = 1;
}
// U: aligned to one number only
foreach m = [["P", "VFPR_P"], ["T", "VFPR_T"], ["QU", "VFPR_Q"],
             ["M2", "VFPR_M2"], ["M3", "VFPR_M3"], ["M4", "VFPR_M4"],
             ["M4U", "VFPR_M4"]] in {
  def PseudoLV_#m[0] : VFPULoadPseudo<!cast<RegisterClass>(m[1])>;
  def PseudoSV_#m[0] : VFPUStorePseudo<!cast<RegisterClass>(m[1])>;
}

multiclass VFPULoadStore<ValueType vt, RegisterClass rc, ComplexPattern addr,
                         Instruction ld, Instruction st, bit aligned = 0> {
  let Predicates = [HasVFPU], AddedComplexity = !if(aligned, 20, 0) in {
    if aligned then {
      def : Pat<(vt (vfpu_load16 (addr MemBase:$base, iPTR:$offset))),
                (ld MemBase:$base, iPTR:$offset)>;
      def : Pat<(vfpu_store16 (vt rc:$v), (addr MemBase:$base, iPTR:$offset)),
                (st rc:$v, MemBase:$base, iPTR:$offset)>;
    } else {
      def : Pat<(vt (load (addr MemBase:$base, iPTR:$offset))),
                (ld MemBase:$base, iPTR:$offset)>;
      def : Pat<(store (vt rc:$v), (addr MemBase:$base, iPTR:$offset)),
                (st rc:$v, MemBase:$base, iPTR:$offset)>;
    }
  }
}
defm : VFPULoadStore<v1f32, VFPR_S, vfpuaddr_s, LV_S, SV_S>;
foreach vt = [v2f32, v2i32] in
  defm : VFPULoadStore<vt, VFPR_P, vfpuaddr_p, PseudoLV_P, PseudoSV_P>;
foreach vt = [v3f32, v3i32] in
  defm : VFPULoadStore<vt, VFPR_T, vfpuaddr_t, PseudoLV_T, PseudoSV_T>;
// The numbers that follow are in the same 16 bytes: one access can read them all.
def vfpu_load16_part : PatFrag<(ops node:$a), (load node:$a), [{
  auto *LD = cast<LoadSDNode>(N);
  return LD->getAlign() >= Align(16) && LD->isSimple();
}]>;
let Predicates = [HasVFPU], AddedComplexity = 20 in {
  foreach vt = [v2f32, v2i32] in
    def : Pat<(vt (vfpu_load16_part
                       (vfpuaddr_q MemBase:$base, iPTR:$offset))),
              (EXTRACT_SUBREG (v4f32 (LV_Q MemBase:$base, iPTR:$offset)), vpc00)>;
  foreach vt = [v3f32, v3i32] in
    def : Pat<(vt (vfpu_load16_part
                       (vfpuaddr_q MemBase:$base, iPTR:$offset))),
              (EXTRACT_SUBREG (v4f32 (LV_Q MemBase:$base, iPTR:$offset)), vtc00)>;
}
foreach vt = [v4f32, v4i32] in {
  defm : VFPULoadStore<vt, VFPR_Q, vfpuaddr_q, LV_Q, SV_Q, 1>;
  defm : VFPULoadStore<vt, VFPR_Q, vfpuaddr_uq, PseudoLV_QU, PseudoSV_QU>;
}
defm : VFPULoadStore<v9f32, VFPR_M3, vfpuaddr_m3, PseudoLV_M3, PseudoSV_M3>;
foreach vt = [v16f32, v16i32] in {
  defm : VFPULoadStore<vt, VFPR_M4, vfpuaddr_m4, PseudoLV_M4, PseudoSV_M4, 1>;
  defm : VFPULoadStore<vt, VFPR_M4, vfpuaddr_um4, PseudoLV_M4U, PseudoSV_M4U>;
}

//===----------------------------------------------------------------------===//
// Vectors
//===----------------------------------------------------------------------===//

def MipsVScale : SDNode<"MipsISD::VSCALE",
                        SDTypeProfile<1, 2, [SDTCisSameAs<0, 1>,
                                             SDTCisVT<2, v1f32>]>>;
// lhs, rhs, condition of vcmp, value if true, value if false
def MipsVSelCC : SDNode<"MipsISD::VSELCC",
                        SDTypeProfile<1, 5, [SDTCisSameAs<1, 2>, SDTCisVT<3, i32>,
                                             SDTCisSameAs<0, 4>,
                                             SDTCisSameAs<0, 5>]>>;
// The same, but one result of vcmp decides for the whole vector. Its number is
// in bits 4 to 6 of the condition, as for the branches below.
def MipsVSelBit : SDNode<"MipsISD::VSELBIT",
                         SDTypeProfile<1, 5, [SDTCisVec<1>, SDTCisSameAs<1, 2>,
                                              SDTCisVT<3, i32>,
                                              SDTCisSameAs<0, 4>,
                                              SDTCisSameAs<0, 5>]>>;
// With a branch, for a value that is worth going around. One number compared alone
// has its result in bit 0, so the condition of vcmp.s is right as it is.
def MipsVSelBr : SDNode<"MipsISD::VSELBR",
                        SDTypeProfile<1, 5, [SDTCisVec<1>, SDTCisSameAs<1, 2>,
                                             SDTCisVT<3, i32>,
                                             SDTCisSameAs<0, 4>,
                                             SDTCisSameAs<0, 5>]>>;

// Branches when a result of vcmp is true, or when it is not. The number that
// follows what is compared has the condition, then which result in bits 4 to 6:
// that of one number, 4 for any of them, 5 for all.
def SDT_MipsVBr : SDTypeProfile<0, 4, [SDTCisVec<0>, SDTCisSameAs<0, 1>,
                                       SDTCisVT<2, i32>, SDTCisVT<3, OtherVT>]>;
def MipsVBrT : SDNode<"MipsISD::VBRT", SDT_MipsVBr, [SDNPHasChain]>;
def MipsVBrF : SDNode<"MipsISD::VBRF", SDT_MipsVBr, [SDNPHasChain]>;

// With prefixes
foreach op = ["vadd", "vsub", "vmul"] in
  foreach z = TSPTQ in
    def Pseudo#!toupper(op)#_#!toupper(z.Suffix)
        : VFPUMapped<op#"."#z.Suffix, (outs z.RC:$vd),
                     (ins z.RC:$vs, z.RC:$vt, i32imm:$ps, i32imm:$pt,
                          i32imm:$pd)>;
foreach op = ["vmin", "vmax"] in
  foreach z = TSPTQ in
    def Pseudo#!toupper(op)#_#!toupper(z.Suffix)
        : VFPUMapped<op#"."#z.Suffix, (outs z.RC:$vd),
                     (ins z.RC:$vs, z.RC:$vt, i32imm:$ps, i32imm:$pt,
                          i32imm:$pd)>;
foreach z = TPTQ in
  def PseudoVSCL_#!toupper(z.Suffix)
      : VFPUMapped<"vscl."#z.Suffix, (outs z.RC:$vd),
                   (ins z.RC:$vs, VFPR_S:$vt, i32imm:$ps, i32imm:$pd)>;
foreach op = ["vdot", "vhdp"] in
  foreach z = TPTQ in
    def Pseudo#!toupper(op)#_#!toupper(z.Suffix)
        : VFPUMapped<op#"."#z.Suffix, (outs VFPR_S:$vd),
                     (ins z.RC:$vs, z.RC:$vt, i32imm:$ps, i32imm:$pt,
                          i32imm:$pd)>;
foreach z = TSPTQ in {
  defvar N = !toupper(z.Suffix);
  def PseudoVMOV_#N
      : VFPUMapped<"vmov."#z.Suffix, (outs z.RC:$vd),
                   (ins z.RC:$vs, i32imm:$ps, i32imm:$pd)>;
  // Only a part of the result is written; the prefix of the target says which.
  let Constraints = "$vd = $old" in
  def PseudoVMOVM_#N
      : VFPUPseudo<(outs z.RC:$vd),
                   (ins z.RC:$old, z.RC:$vs, i32imm:$ps, i32imm:$pd)>;
  // vcmp, then vcmovt
  let Constraints = "$vd = $f", Defs = [VFPU_CC] in
  def PseudoVSELCC_#N
      : VFPUPseudo<(outs z.RC:$vd),
                   (ins z.RC:$vs, z.RC:$vt, i32imm:$cond, z.RC:$t, z.RC:$f)>;
  let Defs = [VFPU_CC] in
  def PseudoVCMP_#N
      : VFPUPseudo<(outs GPR32:$rd),
                   (ins i32imm:$cond, z.RC:$vs, z.RC:$vt)>;
  let usesCustomInserter = 1 in
  def PseudoSELECT_V#N
      : VFPUPseudo<(outs z.RC:$vd), (ins GPR32:$cond, z.RC:$t, z.RC:$f),
                   [(set z.VT:$vd, (select (i32 GPR32:$cond), z.VT:$t,
                                           z.VT:$f))]>;
}
// The same with one comparison for all the numbers
let Constraints = "$vd = $f", Defs = [VFPU_CC] in
foreach z = TPTQ in
  def PseudoVSELCS_#!toupper(z.Suffix)
      : VFPUPseudo<(outs z.RC:$vd),
                   (ins VFPR_S:$vs, VFPR_S:$vt, i32imm:$cond, z.RC:$t,
                        z.RC:$f)>;
// The same when one result of vcmp decides for all the numbers. The first letter
// is the size of what is compared.
let Constraints = "$vd = $f", Defs = [VFPU_CC] in
foreach c = TSPTQ in
  foreach z = TSPTQ in
    def PseudoVSELB_#!toupper(c.Suffix)#_#!toupper(z.Suffix)
        : VFPUPseudo<(outs z.RC:$vd),
                     (ins c.RC:$vs, c.RC:$vt, i32imm:$cond, z.RC:$t, z.RC:$f),
                     [(set z.VT:$vd, (MipsVSelBit c.VT:$vs, c.VT:$vt,
                                                  timm:$cond, z.VT:$t,
                                                  z.VT:$f))]>;
let usesCustomInserter = 1 in
foreach c = TSPTQ in
  foreach z = TSPTQ in
    def PseudoVSELBR_#!toupper(c.Suffix)#_#!toupper(z.Suffix)
        : VFPUPseudo<(outs z.RC:$vd),
                     (ins c.RC:$vs, c.RC:$vt, i32imm:$cond, z.RC:$t, z.RC:$f),
                     [(set z.VT:$vd, (MipsVSelBr c.VT:$vs, c.VT:$vt,
                                                 timm:$cond, z.VT:$t,
                                                 z.VT:$f))]>;
// Without vcmovt, for a general register
let usesCustomInserter = 1 in
def PseudoSELECT_VCC
    : VFPUPseudo<(outs GPR32:$rd),
                 (ins VFPR_S:$vs, VFPR_S:$vt, i32imm:$cond, GPR32:$t, GPR32:$f),
                 [(set i32:$rd, (MipsVSelCC v1f32:$vs, v1f32:$vt, timm:$cond,
                                            i32:$t, i32:$f))]>;
// vcmp, then bvt or bvf
let isBranch = 1, isTerminator = 1, Defs = [VFPU_CC, R1], Size = 12 in {
  def PseudoVBRT
      : VFPUPseudo<(outs), (ins VFPR_S:$vs, VFPR_S:$vt, i32imm:$cond,
                                brtarget:$offset),
                   [(MipsVBrT v1f32:$vs, v1f32:$vt, timm:$cond, bb:$offset)]>;
  def PseudoVBRF
      : VFPUPseudo<(outs), (ins VFPR_S:$vs, VFPR_S:$vt, i32imm:$cond,
                                brtarget:$offset),
                   [(MipsVBrF v1f32:$vs, v1f32:$vt, timm:$cond, bb:$offset)]>;
  foreach z = TPTQ in {
    defvar N = !toupper(z.Suffix);
    def PseudoVBRT_#N
        : VFPUPseudo<(outs), (ins z.RC:$vs, z.RC:$vt, i32imm:$cond,
                                  brtarget:$offset),
                     [(MipsVBrT z.VT:$vs, z.VT:$vt, timm:$cond, bb:$offset)]>;
    def PseudoVBRF_#N
        : VFPUPseudo<(outs), (ins z.RC:$vs, z.RC:$vt, i32imm:$cond,
                                  brtarget:$offset),
                     [(MipsVBrF z.VT:$vs, z.VT:$vt, timm:$cond, bb:$offset)]>;
  }
}
let usesCustomInserter = 1 in {
  def PseudoSELECT_VM3
      : VFPUPseudo<(outs VFPR_M3:$vd), (ins GPR32:$cond, VFPR_M3:$t, VFPR_M3:$f),
                   [(set v9f32:$vd, (select (i32 GPR32:$cond), v9f32:$t,
                                            v9f32:$f))]>;
  def PseudoSELECT_VM4
      : VFPUPseudo<(outs VFPR_M4:$vd), (ins GPR32:$cond, VFPR_M4:$t, VFPR_M4:$f),
                   [(set v16f32:$vd, (select (i32 GPR32:$cond), v16f32:$t,
                                             v16f32:$f))]>;
}

let Predicates = [HasVFPU] in {
foreach z = TSPTQ in {
  defvar N = !toupper(z.Suffix);
  foreach op = [["VADD", "fadd"], ["VSUB", "fsub"], ["VMUL", "fmul"]] in
    def : Pat<(z.VT (!cast<SDNode>(op[1]) z.VT:$a, z.VT:$b)),
              (!cast<Instruction>("Pseudo"#op[0]#"_"#N) $a, $b, NoPS, NoPS,
                                                        NoPD)>;
  // As changes to a source, so that they can become a part of what uses them
  def : Pat<(z.VT (fneg z.VT:$a)),
            (!cast<Instruction>("PseudoVMOV_"#N) $a, 0xF00E4, NoPD)>;
  def : Pat<(z.VT (fabs z.VT:$a)),
            (!cast<Instruction>("PseudoVMOV_"#N) $a, 0xFE4, NoPD)>;
  def : Pat<(z.VT (fneg (fabs z.VT:$a))),
            (!cast<Instruction>("PseudoVMOV_"#N) $a, 0xF0FE4, NoPD)>;
}
foreach z = TPTQ in {
  defvar N = !toupper(z.Suffix);
  def : Pat<(z.VT (MipsVScale z.VT:$a, v1f32:$b)),
            (!cast<Instruction>("PseudoVSCL_"#N) $a, $b, NoPS, NoPD)>;
  foreach vt = [z.VT, z.IVT] in
    def : Pat<(vt (MipsVSelCC v1f32:$a, v1f32:$b, timm:$c, vt:$t, vt:$f)),
              (!cast<Instruction>("PseudoVSELCS_"#N) $a, $b, timm:$c, $t, $f)>;
  def : Pat<(z.VT (MipsVSelCC z.VT:$a, z.VT:$b, timm:$c, z.VT:$t, z.VT:$f)),
            (!cast<Instruction>("PseudoVSELCC_"#N) $a, $b, timm:$c, $t, $f)>;
  def : Pat<(z.IVT (MipsVSelCC z.VT:$a, z.VT:$b, timm:$c, z.IVT:$t,
                               z.IVT:$f)),
            (!cast<Instruction>("PseudoVSELCC_"#N) $a, $b, timm:$c, $t, $f)>;
  def : Pat<(z.IVT (fp_to_sint z.VT:$a)),
            (!cast<Instruction>("VF2IZ_"#N) $a, 0)>;
  def : Pat<(z.VT (sint_to_fp z.IVT:$a)),
            (!cast<Instruction>("VI2F_"#N) $a, 0)>;
  def : Pat<(z.IVT (select (i32 GPR32:$c), z.IVT:$t, z.IVT:$f)),
            (!cast<Instruction>("PseudoSELECT_V"#N) $c, $t, $f)>;
}
foreach c = TSPTQ in
  foreach z = TPTQ in
    def : Pat<(z.IVT (MipsVSelBit c.VT:$a, c.VT:$b, timm:$c, z.IVT:$t,
                                  z.IVT:$f)),
              (!cast<Instruction>("PseudoVSELB_"#!toupper(c.Suffix)#"_"
                                  #!toupper(z.Suffix))
                   $a, $b, timm:$c, $t, $f)>;
foreach c = TSPTQ in
  foreach z = TPTQ in
    def : Pat<(z.IVT (MipsVSelBr c.VT:$a, c.VT:$b, timm:$c, z.IVT:$t,
                                 z.IVT:$f)),
              (!cast<Instruction>("PseudoVSELBR_"#!toupper(c.Suffix)#"_"
                                  #!toupper(z.Suffix))
                   $a, $b, timm:$c, $t, $f)>;
def : Pat<(v1f32 (MipsVSelCC v1f32:$a, v1f32:$b, timm:$c, v1f32:$t, v1f32:$f)),
          (PseudoVSELCC_S $a, $b, timm:$c, $t, $f)>;
def : Pat<(v16i32 (select (i32 GPR32:$c), v16i32:$t, v16i32:$f)),
          (PseudoSELECT_VM4 $c, $t, $f)>;
}

// The same register, or registers that have nothing in common
class VFPUColumns2<string op, VFPUTypes z, SDPatternOperator node = null_frag>
    : VFPUMapped<op#"."#z.Suffix, (outs z.Columns:$vd), (ins z.Columns:$vs),
                 [(set z.VT:$vd, (node z.VT:$vs))]>;
foreach op = ["vrcp", "vrsq", "vsin", "vcos", "vexp2", "vlog2", "vsqrt",
              "vasin", "vnrcp", "vnsin", "vrexp2"] in
  foreach z = TSPTQ in
    def Pseudo#!toupper(op)#_#!toupper(z.Suffix)
        : VFPUColumns2<op, z, !cast<Intrinsic>("int_mips_vfpu_"#op#"_"
                                               #z.Suffix)>;
// Only for one number: see the lowering of FDIV.
def PseudoVDIV_S : VFPUMapped<"vdiv.s", (outs VFPR_S:$vd),
                              (ins VFPR_S:$vs, VFPR_S:$vt),
                              [(set v1f32:$vd, (fdiv v1f32:$vs, v1f32:$vt))]>;

//===----------------------------------------------------------------------===//
// Intrinsics on vectors
//===----------------------------------------------------------------------===//

let Predicates = [HasVFPU] in {
foreach z = TSPTQ in {
  defvar s = z.Suffix;
  defvar N = !toupper(s);
  foreach op = ["vocp", "vsgn"] in
    def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s) z.VT:$a)),
              (!cast<Instruction>(!toupper(op)#"_"#N) $a)>;
  // Saturations are changes to the target.
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vsat0_"#s) z.VT:$a)),
            (!cast<Instruction>("PseudoVMOV_"#N) $a, NoPS, 0x55)>;
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vsat1_"#s) z.VT:$a)),
            (!cast<Instruction>("PseudoVMOV_"#N) $a, NoPS, 0xFF)>;
  foreach op = ["vmin", "vmax"] in
    def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s) z.VT:$a,
                                                                 z.VT:$b)),
              (!cast<Instruction>("Pseudo"#!toupper(op)#"_"#N) $a, $b, NoPS,
                                                               NoPS, NoPD)>;
  foreach op = ["vscmp", "vsge", "vslt"] in
    def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s) z.VT:$a,
                                                                 z.VT:$b)),
              (!cast<Instruction>(!toupper(op)#"_"#N) $a, $b)>;
  foreach op = ["vf2in", "vf2iz", "vf2iu", "vf2id"] in
    def : Pat<(z.IVT (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s)
                          z.VT:$a, timm:$i)),
              (!cast<Instruction>(!toupper(op)#"_"#N) $a, timm:$i)>;
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vi2f_"#s) z.IVT:$a,
                                                             timm:$i)),
            (!cast<Instruction>("VI2F_"#N) $a, timm:$i)>;
  def : Pat<(i32 (!cast<Intrinsic>("int_mips_vfpu_vcmp_"#s) timm:$c, z.VT:$a,
                                                            z.VT:$b)),
            (!cast<Instruction>("PseudoVCMP_"#N) timm:$c, $a, $b)>;
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vcst_"#s) timm:$c)),
            (!cast<Instruction>("VCST_"#N) timm:$c)>;
  foreach op = ["vrndi", "vrndf1", "vrndf2"] in
    def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s))),
              (!cast<Instruction>(!toupper(op)#"_"#N))>;
}
foreach z = TPTQ in {
  defvar s = z.Suffix;
  defvar N = !toupper(s);
  foreach op = ["vdot", "vhdp"] in
    def : Pat<(v1f32 (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s) z.VT:$a,
                                                                  z.VT:$b)),
              (!cast<Instruction>("Pseudo"#!toupper(op)#"_"#N) $a, $b, NoPS,
                                                               NoPS, NoPD)>;
  foreach op = ["vfad", "vavg"] in
    def : Pat<(v1f32 (!cast<Intrinsic>("int_mips_vfpu_"#op#"_"#s) z.VT:$a)),
              (!cast<Instruction>(!toupper(op)#"_"#N) $a)>;
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vscl_"#s) z.VT:$a,
                                                             v1f32:$b)),
            (!cast<Instruction>("PseudoVSCL_"#N) $a, $b, NoPS, NoPD)>;
  // This one needs its result apart from its source.
  def : Pat<(z.VT (!cast<Intrinsic>("int_mips_vfpu_vrot_"#s) v1f32:$a,
                                                             timm:$i)),
            (!cast<Instruction>("VROT_"#N) $a, timm:$i)>;
}
class VFPUIntr1<string name, ValueType d, ValueType s>
    : Pat<(d (!cast<Intrinsic>("int_mips_vfpu_"#name) s:$a)),
          (!cast<Instruction>(!toupper(name)) $a)>;
class VFPUIntr2<string name, ValueType d, ValueType s, ValueType t>
    : Pat<(d (!cast<Intrinsic>("int_mips_vfpu_"#name) s:$a, t:$b)),
          (!cast<Instruction>(!toupper(name)) $a, $b)>;
def : VFPUIntr2<"vsbn_s", v1f32, v1f32, v1f32>;
def : VFPUIntr2<"vcrs_t", v3f32, v3f32, v3f32>;
def : VFPUIntr2<"vcrsp_t", v3f32, v3f32, v3f32>;
def : VFPUIntr2<"vqmul_q", v4f32, v4f32, v4f32>;
def : VFPUIntr2<"vdet_p", v1f32, v2f32, v2f32>;
def : VFPUIntr1<"vsbz_s", v1f32, v1f32>;
def : VFPUIntr1<"vlgb_s", v1f32, v1f32>;
def : VFPUIntr1<"vsocp_s", v2f32, v1f32>;
def : VFPUIntr1<"vsocp_p", v4f32, v2f32>;
def : VFPUIntr1<"vbfy1_p", v2f32, v2f32>;
foreach op = ["vbfy1_q", "vbfy2_q", "vsrt1_q", "vsrt2_q", "vsrt3_q",
              "vsrt4_q"] in
  def : VFPUIntr1<op, v4f32, v4f32>;
// Small things in one number
def : VFPUIntr1<"vf2h_p", v1f32, v2f32>;
def : VFPUIntr1<"vf2h_q", v2i32, v4f32>;
def : VFPUIntr1<"vh2f_s", v2f32, v1f32>;
def : VFPUIntr1<"vh2f_p", v4f32, v2i32>;
foreach op = ["vuc2i_s", "vc2i_s"] in
  def : VFPUIntr1<op, v4i32, v1f32>;
foreach op = ["vus2i", "vs2i"] in {
  def : VFPUIntr1<op#"_s", v2i32, v1f32>;
  def : VFPUIntr1<op#"_p", v4i32, v2i32>;
}
foreach op = ["vi2uc_q", "vi2c_q"] in
  def : VFPUIntr1<op, v1f32, v4i32>;
foreach op = ["vi2us", "vi2s"] in {
  def : VFPUIntr1<op#"_p", v1f32, v2i32>;
  def : VFPUIntr1<op#"_q", v2i32, v4i32>;
}
foreach op = ["vt4444_q", "vt5551_q", "vt5650_q"] in
  def : VFPUIntr1<op, v2i32, v4i32>;
def : Pat<(v16f32 (int_mips_vfpu_columns v4f32:$a, v4f32:$b, v4f32:$c,
                                         v4f32:$d)),
          (REG_SEQUENCE VFPR_M4, VFPR_Q:$a, vqc0, VFPR_Q:$b, vqc1,
                                 VFPR_Q:$c, vqc2, VFPR_Q:$d, vqc3)>;
def : Pat<(v1f32 (int_mips_vfpu_vwbn_s v1f32:$a, timm:$i)),
          (VWBN_S $a, timm:$i)>;
def : Pat<(int_mips_vfpu_vrnds_s v1f32:$a), (VRNDS_S $a)>;
def : Pat<(i32 (int_mips_vfpu_mfvc timm:$c)), (MFVC timm:$c)>;
def : Pat<(int_mips_vfpu_mtvc i32:$v, timm:$c), (MTVC $v, timm:$c)>;
}

//===----------------------------------------------------------------------===//
// Matrices. The result is apart from the sources.
//===----------------------------------------------------------------------===//

// flags: 1 if the left factor is to be transposed, 2 for the right one
class VFPUProduct<string name, ValueType vd, RegisterClass d, ValueType vm,
                  RegisterClass m, ValueType vv, RegisterClass v>
    : VFPUPseudo<(outs d:$vd), (ins m:$vs, v:$vt, i32imm:$flags),
                 [(set vd:$vd, (!cast<Intrinsic>("int_mips_vfpu_"#name)
                                    vm:$vs, vv:$vt, timm:$flags))]> {
  let Constraints = "@earlyclobber $vd";
}
def PseudoVMMUL_P : VFPUProduct<"vmmul_p", v4f32, VFPR_M2, v4f32, VFPR_M2,
                                v4f32, VFPR_M2>;
def PseudoVMMUL_T : VFPUProduct<"vmmul_t", v9f32, VFPR_M3, v9f32, VFPR_M3,
                                v9f32, VFPR_M3>;
def PseudoVMMUL_Q : VFPUProduct<"vmmul_q", v16f32, VFPR_M4, v16f32, VFPR_M4,
                                v16f32, VFPR_M4>;
def PseudoVTFM2_P : VFPUProduct<"vtfm2_p", v2f32, VFPR_P, v4f32, VFPR_M2,
                                v2f32, VFPR_P>;
def PseudoVTFM3_T : VFPUProduct<"vtfm3_t", v3f32, VFPR_T, v9f32, VFPR_M3,
                                v3f32, VFPR_T>;
def PseudoVTFM4_Q : VFPUProduct<"vtfm4_q", v4f32, VFPR_Q, v16f32, VFPR_M4,
                                v4f32, VFPR_Q>;
// An erratum: the result cannot start at the third number of a column or a row,
// nor at the second for three of them.
def PseudoVHTFM2_P : VFPUProduct<"vhtfm2_p", v2f32, VFPR_PA, v4f32, VFPR_M2,
                                 v1f32, VFPR_S>;
def PseudoVHTFM3_T : VFPUProduct<"vhtfm3_t", v3f32, VFPR_TA, v9f32, VFPR_M3,
                                 v2f32, VFPR_P>;
def PseudoVHTFM4_Q : VFPUProduct<"vhtfm4_q", v4f32, VFPR_Q, v16f32, VFPR_M4,
                                 v3f32, VFPR_T>;

// Matrices that start at the first number of theirs are the same or have
// nothing in common; those of 3x3 numbers can overlap otherwise.
foreach m = [["P", "v4f32", "VFPR_M2"], ["T", "v9f32", "VFPR_M3A"],
             ["Q", "v16f32", "VFPR_M4"]] in {
  defvar rc = !cast<RegisterClass>(m[2]);
  defvar vt = !cast<ValueType>(m[1]);
  def PseudoVMSCL_#m[0]
      : VFPUPseudo<(outs rc:$vd), (ins rc:$vs, VFPR_S:$vt),
                   [(set vt:$vd, (!cast<Intrinsic>("int_mips_vfpu_vmscl_"
                                                   #!tolower(m[0]))
                                      vt:$vs, v1f32:$vt))]> {
    let Constraints = "@earlyclobber $vd";
  }
  // The transposed matrix
  def PseudoVMTRN_#m[0]
      : VFPUPseudo<(outs rc:$vd), (ins rc:$vs),
                   [(set vt:$vd, (!cast<Intrinsic>("int_mips_vfpu_vmtrn_"
                                                   #!tolower(m[0])) vt:$vs))]> {
    let Constraints = "@earlyclobber $vd";
  }
  def PseudoVMIDT_#m[0] : VFPUPseudo<(outs rc:$vd), (ins)>;
  def PseudoVMZERO_#m[0] : VFPUPseudo<(outs rc:$vd), (ins)>;
  def PseudoVMONE_#m[0] : VFPUPseudo<(outs rc:$vd), (ins)>;
}
let Predicates = [HasVFPU] in
def : Pat<(v16f32 (MipsVScale v16f32:$a, v1f32:$b)), (PseudoVMSCL_Q $a, $b)>;
let Predicates = [HasVFPU] in
def : Pat<(v9f32 (MipsVScale v9f32:$a, v1f32:$b)), (PseudoVMSCL_T $a, $b)>;

//===----------------------------------------------------------------------===//
// With every float in the VFPU. An instruction of the FPU then has a copy before
// and after it, so these come first.
//===----------------------------------------------------------------------===//

def vfpu_half_imm : PatLeaf<(fpimm), [{
  APFloat Half = N->getValueAPF();
  bool Lost;
  Half.convert(APFloat::IEEEhalf(), APFloat::rmNearestTiesToEven, &Lost);
  return !Lost && !Half.isDenormal() && !Half.isNaN();
}]>;
def vfpu_half_bits : SDNodeXForm<fpimm, [{
  APFloat Half = N->getValueAPF();
  bool Lost;
  Half.convert(APFloat::IEEEhalf(), APFloat::rmNearestTiesToEven, &Lost);
  return CurDAG->getTargetConstant(Half.bitcastToAPInt().getZExtValue(),
                                   SDLoc(N), MVT::i32);
}]>;

let Predicates = [HasVFPU, UseVFPUFloat], AddedComplexity = 200 in {
def : Pat<(f32 (bitconvert GPR32:$a)), (MTV GPR32:$a)>;
def : Pat<(i32 (bitconvert (f32 VFPR_S:$a))), (MFV VFPR_S:$a)>;
def : Pat<(f32 (bitconvert (v1f32 VFPR_S:$a))), (f32 VFPR_S:$a)>;
def : Pat<(v1f32 (bitconvert (f32 VFPR_S:$a))), (v1f32 VFPR_S:$a)>;

def : Pat<(f32 (load (vfpuaddr_s MemBase:$base, iPTR:$offset))),
          (LV_S MemBase:$base, iPTR:$offset)>;
def : Pat<(store (f32 VFPR_S:$v), (vfpuaddr_s MemBase:$base, iPTR:$offset)),
          (SV_S VFPR_S:$v, MemBase:$base, iPTR:$offset)>;

def : Pat<(f32 (fadd VFPR_S:$a, VFPR_S:$b)),
          (PseudoVADD_S $a, $b, NoPS, NoPS, NoPD)>;
def : Pat<(f32 (fsub VFPR_S:$a, VFPR_S:$b)),
          (PseudoVSUB_S $a, $b, NoPS, NoPS, NoPD)>;
def : Pat<(f32 (fmul VFPR_S:$a, VFPR_S:$b)),
          (PseudoVMUL_S $a, $b, NoPS, NoPS, NoPD)>;
def : Pat<(f32 (fdiv VFPR_S:$a, VFPR_S:$b)), (PseudoVDIV_S $a, $b)>;
def : Pat<(f32 (fneg VFPR_S:$a)), (VNEG_S $a)>;
def : Pat<(f32 (fabs VFPR_S:$a)), (VABS_S $a)>;
def : Pat<(f32 (sint_to_fp GPR32:$a)), (VI2F_S (MTV GPR32:$a), 0)>;
def : Pat<(i32 (bitconvert (f32 (MipsTruncIntFP (f32 VFPR_S:$a))))),
          (MFV (VF2IZ_S $a, 0))>;
def : Pat<(f32 (select GPR32:$c, VFPR_S:$t, VFPR_S:$f)),
          (PseudoSELECT_VS GPR32:$c, $t, $f)>;
def : Pat<(f32 vfpu_half_imm:$a), (VFIM_S (vfpu_half_bits $a))>;
}
let Predicates = [HasVFPU, UseVFPUFloat], AddedComplexity = 300 in
def : Pat<(f32 fpimm0), (VZERO_S)>;
