# RUN: llvm-mc %s -triple=mipsallegrexel-sony-psp -mattr=+vfpu | FileCheck %s
# RUN: not llvm-mc %s -triple=mipsallegrexel-sony-psp -mattr=+vfpu -defsym=ERR=1 2>&1 | FileCheck %s --check-prefix=ERR

# The errata of the VFPU, from the assembler and from inline assembly
.set noreorder

# One vdiv.s for each number
# CHECK-LABEL: b0:
# CHECK-NEXT: vdiv.s S000, S010, S020
# CHECK-NEXT: vdiv.s S001, S011, S021
# CHECK-NEXT: vdiv.s S002, S012, S022
# CHECK-NEXT: vdiv.s S003, S013, S023
# CHECK-NEXT: vdiv.s S001, S011, S100
# CHECK-NEXT: vdiv.s S002, S012, S110
# CHECK-NEXT: vdiv.s S003, S013, S120
# CHECK-NEXT: vdiv.s S020, S012, S122
# CHECK-NEXT: vdiv.s S030, S013, S132
# CHECK-NEXT: vdiv.s S000, S000, S020
# CHECK-NEXT: vdiv.s S001, S001, S021
# CHECK-NEXT: vdiv.s S002, S002, S022
# CHECK-NEXT: vdiv.s S003, S003, S023
# CHECK-NEXT: vdiv.s S000, S000, S020
# CHECK-NEXT: vdiv.s S001, S010, S021
# CHECK-NEXT: vdiv.s S002, S020, S022
# CHECK-NEXT: vdiv.s S003, S030, S023
b0:
  vdiv.q C000, C010, C020
  vdiv.t C001, C011, R100
  vdiv.p R020, C012, R122
  vdiv.q C000, C000, C020
  vdiv.q C000, R000, C020

# Never lvl.q
# CHECK-LABEL: b1:
# CHECK-NEXT: lv.s S100, 4($4)
# CHECK-NEXT: lv.s S110, 8($4)
# CHECK-NEXT: lv.s S120, 12($4)
# CHECK-NEXT: lv.s S130, 16($4)
# CHECK-NEXT: svl.q C010, 20($4)
# CHECK-NEXT: svr.q C010, 8($4)
b1:
  ulv.q R100, 4($4)
  usv.q C010, 8($4)

# One vnop before an instruction that writes, five before a load
# CHECK-LABEL: b2:
# CHECK-NEXT: sv.q C000, 0($4), wb
# CHECK-NEXT: addu $2, $3, $4
# CHECK-NEXT: vnop
# CHECK-NEXT: vadd.q C010, C020, C030
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: lv.q C010, 0($5)
b2:
  sv.q C000, 0($4), wb
  addu $2, $3, $4
  vadd.q C010, C020, C030
  lv.q C010, 0($5)

# Only the next instruction of the VFPU is concerned
# CHECK-LABEL: b3:
# CHECK-NEXT: sv.q C000, 0($4), wb
# CHECK-NEXT: vpfxt {{\[}}-x,y,z,w{{\]}}
# CHECK-NEXT: vadd.q C010, C020, C030
# CHECK-NEXT: vflush
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: lv.s S000, 0($5)
b3:
  sv.q C000, 0($4), wb
  vadd.q C010, C020, C030[-x,y,z,w]
  vflush
  lv.s S000, 0($5)

# Those of the programmer count
# CHECK-LABEL: b4:
# CHECK-NEXT: sv.q C000, 0($4), wb
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: lv.q C010, 0($5)
b4:
  sv.q C000, 0($4), wb
  vnop
  vnop
  lv.q C010, 0($5)

# Nobody knows what comes after a jump
# CHECK-LABEL: b5:
# CHECK-NEXT: vflush
# CHECK-NEXT: mfv $2, S000
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: jr $ra
# CHECK-NEXT: nop
# CHECK-NEXT: sv.q C000, 0($4), wb
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: bvt 0, 4
# CHECK-NEXT: nop
b5:
  vflush
  mfv $2, S000
  jr $31
  nop
  sv.q C000, 0($4), wb
  bvt 0, 4
  nop

# Nothing without the buffer
# CHECK-LABEL: b6:
# CHECK-NEXT: sv.q C000, 0($4)
# CHECK-NEXT: lv.q C010, 0($5)
b6:
  sv.q C000, 0($4)
  lv.q C010, 0($5)

# Nor after the end
# CHECK-LABEL: b7:
# CHECK-NEXT: sv.q C000, 16($4), wb
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NEXT: vnop
# CHECK-NOT: vnop

.ifdef ERR
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: a prefix would only change the first number of this division
  vdiv.q C000, C010[-x,y,z,w], C020
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: this division becomes several vdiv.s, and one would overwrite a source of the next ones
  vdiv.q C010, R000, C020
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: lvl.q corrupts the FPU, use ulv.q or lv.s
  lvl.q C000, 0($4)
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: lvr.q corrupts the FPU, use ulv.q or lv.s
  lvr.q C000, 0($4)
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: vhtfm gives a wrong result in a register that does not start a column or a row
  vhtfm2.p C002, E100, S200
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: vhtfm gives a wrong result in a register that does not start a column or a row
  vhtfm3.t R010, E100, C200
  vone.s S000
# ERR: :[[#@LINE+2]]:{{[0-9]+}}: error: this division becomes several vdiv.s, which do not fit in a delay slot
  jr $31
  vdiv.p C000, C010, C020
  vone.s S000
# ERR: :[[#@LINE+2]]:{{[0-9]+}}: error: this instruction becomes several ones, which do not fit in a delay slot
  jr $31
  ulv.q C000, 0($4)
  vone.s S000
# ERR: :[[#@LINE+2]]:{{[0-9]+}}: warning: in a delay slot, nothing can protect the next instructions of the VFPU from its errata
  jr $31
  vflush
  vone.s S000
# ERR: :[[#@LINE+1]]:{{[0-9]+}}: error: expected a constant offset below 32756
  ulv.q C000, 32756($4)
  vone.s S000
.endif

b7:
  sv.q C000, 16($4), wb
