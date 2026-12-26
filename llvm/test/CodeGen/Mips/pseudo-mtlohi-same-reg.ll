; RUN: llc < %s -mtriple=mipsel-linux-gnu -mcpu=mips32r2 \
; RUN:   -verify-machineinstrs | FileCheck %s
; RUN: llc < %s -mtriple=mipsel-linux-gnu -mcpu=mips32r2 -mattr=+dsp \
; RUN:   -verify-machineinstrs | FileCheck %s
; RUN: llc < %s -mtriple=mipsel-linux-gnu -mcpu=mips32r2 -mattr=+micromips \
; RUN:   -verify-machineinstrs | FileCheck %s

; Both halves of the accumulator start from the same register. The mtlo must
; not kill it, since the mthi reads it after.

define i64 @same_halves(i32 %x, i32 %a, i32 %b) {
; CHECK-LABEL: same_halves:
; CHECK:         mtlo $4
; CHECK:         mthi $4
; CHECK:         madd {{.*}}$5, $6
  %lo = zext i32 %x to i64
  %hi = shl i64 %lo, 32
  %sum = or i64 %hi, %lo
  %a.ext = sext i32 %a to i64
  %b.ext = sext i32 %b to i64
  %mul = mul i64 %a.ext, %b.ext
  %add = add i64 %sum, %mul
  ret i64 %add
}
