//===- MipsVFPURegisterInfo.td - Registers of the VFPU -----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The VFPU of the Allegrex has 128 numbers, in eight matrices of 4x4. They are
// in columns: S<matrix><column><row>. The same numbers are also seen as
//
//   C, R  columns and rows of 2, 3 or 4 numbers
//   M     square matrices of 2x2, 3x3 or 4x4 numbers
//   E     the same matrices, transposed
//
// Where a pair, a triple or a small matrix may start is limited. The names say
// where: C<m><column><first row>, R<m><first column><row>, M<m><column><row>.
//
// A register here has the single numbers it is made of as its only declared
// sub-registers, and TableGen deduces what is inside what. E000 has the same
// numbers as M000, and TableGen has no way to say that of two registers. E is
// thus only for the assembler: code generation never has it, but instructions
// that can read a matrix transposed have a flag for it.
//
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
// The parts of a register. A vector has its numbers in vs00 to vs03, whether it
// is a column or a row, and a matrix has vs<column><row>.
//===----------------------------------------------------------------------===//

let Namespace = "Mips" in {
foreach c = 0-3 in
  foreach r = 0-3 in
    def vs#c#r : SubRegIndex<32, -1>;

class VFPUParts<int n, list<SubRegIndex> numbers>
    : SubRegIndex<!mul(n, 32), -1> {
  let CoveringSubRegIndices = numbers;
}

// Pairs, along a column and along a row
foreach c = 0-3 in
  foreach r = 0-2 in
    if !not(!and(!eq(c, 3), !eq(r, 1))) then {
      def vpc#c#r : VFPUParts<2, [!cast<SubRegIndex>("vs"#c#r),
                                  !cast<SubRegIndex>("vs"#c#!add(r, 1))]>;
      def vpr#r#c : VFPUParts<2, [!cast<SubRegIndex>("vs"#r#c),
                                  !cast<SubRegIndex>("vs"#!add(r, 1)#c)]>;
    }

// Triples
foreach c = 0-3 in
  foreach r = 0-1 in {
    def vtc#c#r : VFPUParts<3, [!cast<SubRegIndex>("vs"#c#r),
                                !cast<SubRegIndex>("vs"#c#!add(r, 1)),
                                !cast<SubRegIndex>("vs"#c#!add(r, 2))]>;
    def vtr#r#c : VFPUParts<3, [!cast<SubRegIndex>("vs"#r#c),
                                !cast<SubRegIndex>("vs"#!add(r, 1)#c),
                                !cast<SubRegIndex>("vs"#!add(r, 2)#c)]>;
  }

// Quads
foreach i = 0-3 in {
  def vqc#i : VFPUParts<4, [!cast<SubRegIndex>("vs"#i#"0"),
                            !cast<SubRegIndex>("vs"#i#"1"),
                            !cast<SubRegIndex>("vs"#i#"2"),
                            !cast<SubRegIndex>("vs"#i#"3")]>;
  def vqr#i : VFPUParts<4, [!cast<SubRegIndex>("vs0"#i),
                            !cast<SubRegIndex>("vs1"#i),
                            !cast<SubRegIndex>("vs2"#i),
                            !cast<SubRegIndex>("vs3"#i)]>;
}

// 2x2 and 3x3 matrices
foreach at = [[0, 0], [0, 1], [1, 0], [1, 1], [0, 2], [2, 0], [2, 2]] in {
  defvar c = !head(at);
  defvar r = !head(!tail(at));
  def vm2#c#r : VFPUParts<4, [!cast<SubRegIndex>("vs"#c#r),
                              !cast<SubRegIndex>("vs"#c#!add(r, 1)),
                              !cast<SubRegIndex>("vs"#!add(c, 1)#r),
                              !cast<SubRegIndex>("vs"#!add(c, 1)#!add(r, 1))]>;
}
foreach c = 0-1 in
  foreach r = 0-1 in
    def vm3#c#r : VFPUParts<9, !foldl([]<SubRegIndex>, [0, 1, 2], all, i,
                      !listconcat(all, !foreach(j, [0, 1, 2],
                        !cast<SubRegIndex>("vs"#!add(c, i)#!add(r, j)))))>;
}

//===----------------------------------------------------------------------===//
// The registers. Their encoding has 7 bits: the column in 0 and 1, the matrix
// in 2 to 4, and the row in 5 and 6. For a vector or a matrix, bit 5 says that
// it is a row or transposed; bits 0 and 1 are then the row, and bit 6 says that
// the numbers do not start at the first one.
//===----------------------------------------------------------------------===//

class VFPUReg<int enc, string n, list<Register> numbers,
              list<SubRegIndex> parts>
    : MipsRegWithSubRegs<0, n, numbers> {
  let HWEncoding = enc;
  let SubRegIndices = parts;
  let CoveredBySubRegs = 1;
}

defvar VFPUVectorParts = [vs00, vs01, vs02, vs03];

foreach m = 0-7 in {
  defvar base = !mul(m, 4);

  foreach c = 0-3 in
    foreach r = 0-3 in
      def S#m#c#r : MipsReg<0, "S"#m#c#r> {
        let HWEncoding = !add(base, c, !mul(r, 32));
      }

  foreach a = 0-3 in {
    foreach s = [0, 2] in {
      defvar enc = !add(base, a, !mul(s, 32));
      def C#m#a#s#_P : VFPUReg<enc, "C"#m#a#s#".p",
                          !foreach(i, [0, 1],
                                   !cast<Register>("S"#m#a#!add(s, i))),
                          [vs00, vs01]>;
      def R#m#s#a#_P : VFPUReg<!add(enc, 32), "R"#m#s#a#".p",
                          !foreach(i, [0, 1],
                                   !cast<Register>("S"#m#!add(s, i)#a)),
                          [vs00, vs01]>;
    }
    foreach s = [0, 1] in {
      defvar enc = !add(base, a, !mul(s, 64));
      def C#m#a#s#_T : VFPUReg<enc, "C"#m#a#s#".t",
                          !foreach(i, [0, 1, 2],
                                   !cast<Register>("S"#m#a#!add(s, i))),
                          [vs00, vs01, vs02]>;
      def R#m#s#a#_T : VFPUReg<!add(enc, 32), "R"#m#s#a#".t",
                          !foreach(i, [0, 1, 2],
                                   !cast<Register>("S"#m#!add(s, i)#a)),
                          [vs00, vs01, vs02]>;
    }
    def C#m#a#0_Q : VFPUReg<!add(base, a), "C"#m#a#"0.q",
                       !foreach(i, [0, 1, 2, 3], !cast<Register>("S"#m#a#i)),
                       VFPUVectorParts>;
    def R#m#0#a#_Q : VFPUReg<!add(base, a, 32), "R"#m#"0"#a#".q",
                        !foreach(i, [0, 1, 2, 3], !cast<Register>("S"#m#i#a)),
                        VFPUVectorParts>;
  }

  foreach c = [0, 2] in
    foreach r = [0, 2] in {
      defvar enc = !add(base, c, !mul(r, 32));
      def M#m#c#r#_P : VFPUReg<enc, "M"#m#c#r#".p",
                          [!cast<Register>("S"#m#c#r),
                           !cast<Register>("S"#m#c#!add(r, 1)),
                           !cast<Register>("S"#m#!add(c, 1)#r),
                           !cast<Register>("S"#m#!add(c, 1)#!add(r, 1))],
                          [vs00, vs01, vs10, vs11]>;
      def E#m#c#r#_P : MipsReg<0, "E"#m#c#r#".p"> {
        let HWEncoding = !add(base, r, !mul(c, 32), 32);
      }
    }

  foreach c = [0, 1] in
    foreach r = [0, 1] in {
      defvar enc = !add(base, c, !mul(r, 64));
      def M#m#c#r#_T : VFPUReg<enc, "M"#m#c#r#".t",
                          !foldl([]<Register>, [0, 1, 2], all, i,
                            !listconcat(all, !foreach(j, [0, 1, 2],
                              !cast<Register>("S"#m#!add(c, i)#!add(r, j))))),
                          [vs00, vs01, vs02, vs10, vs11, vs12, vs20, vs21,
                           vs22]>;
      def E#m#c#r#_T : MipsReg<0, "E"#m#c#r#".t"> {
        let HWEncoding = !add(base, r, !mul(c, 64), 32);
      }
    }

  def M#m#00_Q : VFPUReg<base, "M"#m#"00.q",
                    !foldl([]<Register>, [0, 1, 2, 3], all, i,
                      !listconcat(all, !foreach(j, [0, 1, 2, 3],
                        !cast<Register>("S"#m#i#j)))),
                    [vs00, vs01, vs02, vs03, vs10, vs11, vs12, vs13,
                     vs20, vs21, vs22, vs23, vs30, vs31, vs32, vs33]>;
  def E#m#00_Q : MipsReg<0, "E"#m#"00.q"> {
    let HWEncoding = !add(base, 32);
  }
}

// The results of the last comparison: one bit for each number, then whether any
// of them is true, and whether all are.
def VFPU_CC : MipsReg<3, "vfpu_cc">;

//===----------------------------------------------------------------------===//
// The classes. The order is that of the allocation: M0 to M3, which calls do not
// preserve, come first, and columns before rows, so that values fill whole
// columns and leave the matrices free.
//===----------------------------------------------------------------------===//

class VFPUClass<list<ValueType> types, int size, int align, dag regs>
    : RegisterClass<"Mips", types, align, regs> {
  let Size = size;
}

// All the registers of a kind: C#m#c#r#suffix and so on
class VFPUList<string kind, list<int> first, list<int> second, string suffix> {
  dag Regs = !foldl((add), [0, 1, 2, 3, 4, 5, 6, 7], ms, m,
               !foldl(ms, first, as, a,
                 !foldl(as, second, bs, b,
                   !con(bs, (add !cast<Register>(kind#m#a#b#suffix))))));
}

def VFPR_S : VFPUClass<[v1f32, f32], 32, 32,
                       VFPUList<"S", [0, 1, 2, 3], [0, 1, 2, 3], "">.Regs>;

def VFPR_CP : VFPUClass<[v2f32, v2i32], 64, 32,
                        VFPUList<"C", [0, 1, 2, 3], [0, 2], "_P">.Regs>;
def VFPR_RP : VFPUClass<[v2f32, v2i32], 64, 32,
                        VFPUList<"R", [0, 2], [0, 1, 2, 3], "_P">.Regs>;
def VFPR_P : VFPUClass<[v2f32, v2i32], 64, 32, (add VFPR_CP, VFPR_RP)>;

// Those whose encoding has not the bit 6
def VFPR_PA : VFPUClass<[v2f32, v2i32], 64, 32,
                        (add VFPUList<"C", [0, 1, 2, 3], [0], "_P">.Regs,
                             VFPUList<"R", [0], [0, 1, 2, 3], "_P">.Regs)>;

def VFPR_CT : VFPUClass<[v3f32, v3i32], 96, 32,
                        VFPUList<"C", [0, 1, 2, 3], [0], "_T">.Regs>;
def VFPR_RT : VFPUClass<[v3f32, v3i32], 96, 32,
                        VFPUList<"R", [0], [0, 1, 2, 3], "_T">.Regs>;
def VFPR_T : VFPUClass<[v3f32, v3i32], 96, 32,
                       (add VFPR_CT,
                        VFPUList<"R", [0], [0, 1, 2, 3], "_T">.Regs,
                        VFPUList<"C", [0, 1, 2, 3], [1], "_T">.Regs,
                        VFPUList<"R", [1], [0, 1, 2, 3], "_T">.Regs)>;

def VFPR_TA : VFPUClass<[v3f32, v3i32], 96, 32,
                        (add VFPR_CT, VFPUList<"R", [0], [0, 1, 2, 3],
                                               "_T">.Regs)>;

def VFPR_CQ : VFPUClass<[v4f32, v4i32], 128, 128,
                        VFPUList<"C", [0, 1, 2, 3], [0], "_Q">.Regs>;
def VFPR_RQ : VFPUClass<[v4f32, v4i32], 128, 128,
                        VFPUList<"R", [0], [0, 1, 2, 3], "_Q">.Regs>;
def VFPR_Q : VFPUClass<[v4f32, v4i32], 128, 128, (add VFPR_CQ, VFPR_RQ)>;

def VFPR_M2 : VFPUClass<[v4f32], 128, 32,
                        VFPUList<"M", [0, 2], [0, 2], "_P">.Regs>;
// Those that start at the first number of a matrix
def VFPR_M3A : VFPUClass<[v9f32], 288, 128,
                         VFPUList<"M", [0], [0], "_T">.Regs>;
def VFPR_M3 : VFPUClass<[v9f32], 288, 128,
                        (add VFPR_M3A, VFPUList<"M", [0, 1], [0, 1],
                                                "_T">.Regs)>;
def VFPR_M4 : VFPUClass<[v16f32, v16i32], 512, 128,
                        VFPUList<"M", [0], [0], "_Q">.Regs>;

let isAllocatable = 0 in {
def VFPR_E2 : VFPUClass<[v4f32], 128, 32,
                        VFPUList<"E", [0, 2], [0, 2], "_P">.Regs>;
def VFPR_E3 : VFPUClass<[v9f32], 288, 128,
                        VFPUList<"E", [0, 1], [0, 1], "_T">.Regs>;
def VFPR_E4 : VFPUClass<[v16f32], 512, 128,
                        VFPUList<"E", [0], [0], "_Q">.Regs>;
def VFPUCC : RegisterClass<"Mips", [i32], 32, (add VFPU_CC)>;
}

// The matrices of the assembler
def VFPR_ME2 : VFPUClass<[v4f32], 128, 32, (add VFPR_M2, VFPR_E2)>;
def VFPR_ME3 : VFPUClass<[v9f32], 288, 128, (add VFPR_M3, VFPR_E3)>;
def VFPR_ME4 : VFPUClass<[v16f32], 512, 128, (add VFPR_M4, VFPR_E4)>;
