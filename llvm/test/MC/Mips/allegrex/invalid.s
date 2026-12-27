# What the Allegrex does not have, and what only it has.
# RUN: not llvm-mc %s -triple=mipsallegrexel-sony-psp 2>&1 | FileCheck %s
# RUN: not llvm-mc %s -triple=mipsel -mcpu=mips32r2 -defsym OTHER=1 2>&1 | FileCheck %s --check-prefix=OTHER

  .set noreorder
.ifndef OTHER
  teq    $4, $5         # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  tnei   $4, 3          # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  add.d  $f2, $f4, $f6  # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  movt   $2, $4, $fcc0  # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
# The VFPU has the codes of these.
  lwc2   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  swc2   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  ldc2   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  sdc2   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  lwc3   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  swc3   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  ldc3   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  sdc3   $2, 0($4)     # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  wait                  # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  deret                 # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  pref   0, 0($4)       # CHECK: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
.else
  wsbw   $2, $4         # OTHER: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  bitrev $2, $4         # OTHER: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
  vadd.q C000, C010, C020 # OTHER: :[[@LINE]]:{{.*}} error: instruction requires a CPU feature not currently enabled
.endif
