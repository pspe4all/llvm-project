# RUN: not llvm-mc %s -triple=mipsallegrexel-sony-psp -mattr=+vfpu -filetype=null 2>&1 | FileCheck %s

# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: invalid operand for instruction
  vadd.q C001, C010, C020
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: invalid operand for instruction
  vadd.q C000.t, C010, C020
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: invalid operand for instruction
  vadd.p C001, C010, C020
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: invalid operand for instruction
  vmmul.q M000, C010, M200
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: expected memory with 16-bit signed offset and multiple of 4
  lv.q C000, 6($4)
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: invalid part 'q' in a source prefix
  vpfxs [x,q]
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: a prefix has at most 4 parts
  vpfxs [x,y,z,w,x]
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: a rotation has one cosine, and one sine or only sines
  vrot.q C000, S000, [c,c,0,0]
# CHECK: [[@LINE+1]]:{{[0-9]+}}: error: number too large for 16 bits
  vfim.s S000, 100000
