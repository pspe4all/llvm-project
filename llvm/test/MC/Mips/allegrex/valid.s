# RUN: llvm-mc %s -triple=mipsallegrexel-sony-psp -show-encoding | FileCheck %s
# RUN: llvm-mc %s -triple=mipsallegrexel-sony-psp -filetype=obj -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --no-print-imm-hex --mcpu=allegrex %t | FileCheck %s --check-prefix=DIS
# RUN: llvm-readobj -h %t | FileCheck %s --check-prefix=ELF

# ELF: EF_MIPS_ABI_EABI32
# ELF: EF_MIPS_ARCH_2

  .set noreorder
  clz    $2, $4         # CHECK: clz $2, $4 # encoding: [0x16,0x10,0x80,0x00]
  clo    $2, $4         # CHECK: clo $2, $4 # encoding: [0x17,0x10,0x80,0x00]
  madd   $4, $5         # CHECK: madd $4, $5 # encoding: [0x1c,0x00,0x85,0x00]
  maddu  $4, $5         # CHECK: maddu $4, $5 # encoding: [0x1d,0x00,0x85,0x00]
  msub   $4, $5         # CHECK: msub $4, $5 # encoding: [0x2e,0x00,0x85,0x00]
  msubu  $4, $5         # CHECK: msubu $4, $5 # encoding: [0x2f,0x00,0x85,0x00]
  max    $2, $4, $5     # CHECK: max $2, $4, $5 # encoding: [0x2c,0x10,0x85,0x00]
  min    $2, $4, $5     # CHECK: min $2, $4, $5 # encoding: [0x2d,0x10,0x85,0x00]
  wsbw   $2, $4         # CHECK: wsbw $2, $4 # encoding: [0xe0,0x10,0x04,0x7c]
  bitrev $2, $4         # CHECK: bitrev $2, $4 # encoding: [0x20,0x15,0x04,0x7c]
  halt                  # CHECK: halt # encoding: [0x00,0x00,0x00,0x70]
  mfic   $2, $0         # CHECK: mfic $2, $zero # encoding: [0x24,0x00,0x02,0x70]
  mtic   $3             # CHECK: mtic $3, $zero # encoding: [0x26,0x00,0x03,0x70]

# Those of the kernel
  cfc0   $3, $4         # CHECK: cfc0 $3, $4 # encoding: [0x00,0x20,0x43,0x40]
  ctc0   $2, $5         # CHECK: ctc0 $2, $5 # encoding: [0x00,0x28,0xc2,0x40]
# The VFPU needs no option to be written by hand.
  vmidt.q M100          # CHECK: vmidt.q M100
  eret                  # CHECK: eret # encoding: [0x18,0x00,0x00,0x42]
  cache  20, 0($4)      # CHECK: cache 20, 0($4) # encoding: [0x00,0x00,0x94,0xbc]

# Those of MIPS32r2
  seb    $2, $4         # CHECK: seb $2, $4 # encoding: [0x20,0x14,0x04,0x7c]
  seh    $2, $4         # CHECK: seh $2, $4 # encoding: [0x20,0x16,0x04,0x7c]
  wsbh   $2, $4         # CHECK: wsbh $2, $4 # encoding: [0xa0,0x10,0x04,0x7c]
  ext    $2, $4, 5, 11  # CHECK: ext $2, $4, 5, 11 # encoding: [0x40,0x51,0x82,0x7c]
  ins    $2, $4, 8, 10  # CHECK: ins $2, $4, 8, 10 # encoding: [0x04,0x8a,0x82,0x7c]
  rotr   $2, $4, 7      # CHECK: rotr $2, $4, 7 # encoding: [0xc2,0x11,0x24,0x00]
  rotrv  $2, $4, $5     # CHECK: rotrv $2, $4, $5 # encoding: [0x46,0x10,0xa4,0x00]
  movz   $2, $4, $5     # CHECK: movz $2, $4, $5 # encoding: [0x0a,0x10,0x85,0x00]
  movn   $2, $4, $5     # CHECK: movn $2, $4, $5 # encoding: [0x0b,0x10,0x85,0x00]

# DIS: clz $2, $4
# DIS: clo $2, $4
# DIS: madd $4, $5
# DIS: maddu $4, $5
# DIS: msub $4, $5
# DIS: msubu $4, $5
# DIS: max $2, $4, $5
# DIS: min $2, $4, $5
# DIS: wsbw $2, $4
# DIS: bitrev $2, $4
# DIS: halt
# DIS: mfic $2, $zero
# DIS: mtic $3, $zero
# DIS: cfc0 $3, $4
# DIS: ctc0 $2, $5
# DIS: eret
# DIS: cache 20, 0($4)
# DIS: seb $2, $4
# DIS: seh $2, $4
# DIS: wsbh $2, $4
# DIS: ext $2, $4, 5, 11
# DIS: ins $2, $4, 8, 10
# DIS: rotr $2, $4, 7
# DIS: rotrv $2, $4, $5
# DIS: movz $2, $4, $5
# DIS: movn $2, $4, $5
