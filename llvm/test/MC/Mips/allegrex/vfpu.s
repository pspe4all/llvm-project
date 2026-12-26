# RUN: llvm-mc %s -triple=mipsallegrexel-sony-psp -mattr=+vfpu,+vfpu-raw -show-encoding | FileCheck %s
# RUN: not llvm-mc %s -triple=mipsallegrexel-sony-psp -filetype=null 2>&1 | FileCheck %s --check-prefix=OFF
# RUN: llvm-mc %s -triple=mipsallegrexel-sony-psp -mattr=+vfpu,+vfpu-raw -filetype=obj -o %t
# RUN: llvm-objdump -d --mattr=+vfpu --no-print-imm-hex %t | FileCheck %s --check-prefix=DIS

# OFF: error: instruction requires a CPU feature not currently enabled

  .set noreorder

# The registers, with or without the size
# CHECK: vadd.s S000, S123, S733        # encoding: [0x00,0x66,0x7f,0x60]
  vadd.s S000, S123, S733
# CHECK: vadd.p C002, R120, C730        # encoding: [0xc0,0x64,0x1f,0x60]
# DIS: vadd.p C002, R120, C730
  vadd.p C002.p, r120, c730
# CHECK: vadd.t C001, R113, C000        # encoding: [0x40,0xe7,0x00,0x60]
  vadd.t C001, R113, C000
# CHECK: vadd.q C010, R001, C100        # encoding: [0x81,0xa1,0x04,0x60]
  vadd.q C010.q, R001.q, C100.q

# The shapes that are not the same everywhere
# CHECK: vdot.q S000, C010, R002
  vdot.q S000, C010, R002
# CHECK: vscl.t C000, C010, S020
  vscl.t C000, C010, S020
# CHECK: vi2uc.q S000, C010
  vi2uc.q S000, C010
# CHECK: vh2f.p C000, C010
  vh2f.p C000, C010

# The left factor of a product of matrices has its bit of transposition inverted.
# CHECK: vmmul.q M000, M100, M200       # encoding: [0x80,0xa4,0x08,0xf0]
# DIS: vmmul.q M000, M100, M200
  vmmul.q M000, M100, M200
# CHECK: vmmul.q M000, E100, E200       # encoding: [0x80,0x84,0x28,0xf0]
  vmmul.q M000, E100, E200
# CHECK: vmmul.t M011, M100, M200
  vmmul.t M011, M100, M200
# CHECK: vmmul.p M022, M120, E202
  vmmul.p M022, M120, E202
# CHECK: vtfm4.q C000, E100, C010
  vtfm4.q C000, E100, C010
# CHECK: vhtfm4.q C000, E100, C010
  vhtfm4.q C000, E100, C010
# CHECK: vmidt.q M700
  vmidt.q M700

# The prefixes, alone and with the registers
# CHECK: vpfxs [x,-y,|z|,-|w|]          # encoding: [0xe4,0x0c,0x0a,0xdc]
  vpfxs [x, -y, |z|, -|w|]
# CHECK: vpfxt [0,1/2,3,-1/6]           # encoding: [0xcc,0xfc,0x08,0xdd]
  vpfxt [0,1/2,3,-1/6]
# CHECK: vpfxd [0:1,-1:1,M,-1:1M]       # encoding: [0xcd,0x0c,0x00,0xde]
  vpfxd [0:1,-1:1,M,-1:1M]
# CHECK: vpfxs [x,x,x,x]
# CHECK-NEXT: vpfxt [-x,-y,-z,-w]
# CHECK-NEXT: vpfxd [,,,M]
# CHECK-NEXT: vadd.q C000, C010, C020
  vadd.q C000[,,,M], C010[x,x,x,x], C020[-x,-y,-z,-w]
# CHECK-NEXT: vpfxs [x,y,0,1]
# CHECK-NEXT: vcmp.q EQ, C000, C010
  vcmp.q EQ, C000[x,y,0,1], C010
# CHECK-NEXT: vmov.s S000, S010
  vmov.s S000, S010

# CHECK: vcmp.q EZ, C010, C000
  vcmp.q EZ, C010
# CHECK: vcmp.t TR, C000, C000
  vcmp.t tr
# CHECK: vcmovt.q C000, C010, 6
  vcmovt.q C000, C010, 6
# CHECK: vcmovf.s S000, S010, 0
  vcmovf.s S000, S010, 0
# CHECK: bvt 4, label
# CHECK: nop
  bvt 4, label
  nop

# CHECK: vcst.s S000, VFPU_PI_2         # encoding: [0x00,0x00,0x68,0xd0]
  vcst.s S000, VFPU_PI_2
# CHECK: vrot.q C000, S010, [c,-s,0,0]  # encoding: [0x80,0x81,0xb4,0xf3]
  vrot.q C000, S010, [c,-s,0,0]
# CHECK: vrot.t C000, S010, [s,c,s]
  vrot.t C000, S010, [s,c,s]
# CHECK: vfim.s S000, 1.5               # encoding: [0x00,0x3e,0x80,0xdf]
  vfim.s S000, 1.5
# CHECK: vfim.s S000, -inf              # encoding: [0x00,0xfc,0x80,0xdf]
  vfim.s S000, -inf
# CHECK: vfim.s S000, 1                 # encoding: [0x00,0x3c,0x80,0xdf]
  vfim.s S000, 0x3C00
# CHECK: viim.s S000, -5
  viim.s S000, -5

# CHECK: mtv $4, S123                   # encoding: [0x66,0x00,0xe4,0x48]
  mtv $4, S123
# CHECK: mfv $4, S000
  mfv $4, S000
# CHECK: mfvc $4, VFPU_CC               # encoding: [0x83,0x00,0x64,0x48]
# CHECK: mfvc $4, VFPU_CC               # encoding: [0x83,0x00,0x64,0x48]
  mfvc $4, VFPU_CC
  mfvc $4, $131
# CHECK: vmtvc VFPU_RCX0, S000
  vmtvc VFPU_RCX0, S000

# CHECK: lv.s S123, 4($5)               # encoding: [0x07,0x00,0xa6,0xc8]
  lv.s S123, 4($5)
# CHECK: lv.q C120, 32($5)
  lv.q C120, 32($5)
# CHECK: lv.q R102, 32($5)              # encoding: [0x21,0x00,0xa6,0xd8]
# DIS: lv.q R102, 32($5)
  lv.q R102, 32($5)
# CHECK: sv.q C120, -16($5)
  sv.q C120, -16($5)
# CHECK: sv.q C120, -16($5), wb         # encoding: [0xf2,0xff,0xa6,0xf8]
  sv.q C120, -16($5), wb
# CHECK: lvl.q C120, 12($5)
  lvl.q C120, 12($5)
# CHECK: svr.q C120, 0($5)
  svr.q C120, 0($5)
# CHECK: lv.s S000, %lo(value)($5)
  lv.s S000, %lo(value)($5)
# CHECK: vsync
  vsync
label:

# A transposed matrix starts at a row and a column that change places in its
# encoding. The first matrix of vmmul has the encoding of the other name.
# CHECK: vmmov.p M000, E020 # encoding: [0x80,0x60,0x80,0xf3]
  vmmov.p M000, E020
# CHECK: vmmov.t M000, E001 # encoding: [0x00,0xa1,0x80,0xf3]
  vmmov.t M000, E001
# CHECK: vmmul.p M000, M020, E002 # encoding: [0x80,0x60,0x22,0xf0]
  vmmul.p M000, M020, E002
