; RUN: llc < %s -mtriple=mipsel-linux-gnu -mcpu=mips32 | FileCheck %s
; RUN: llc < %s -mtriple=mipsel-linux-gnu -mcpu=mips32r2 | FileCheck %s

; The upper half of the shift is only known to be 0 once the shift has been
; lowered, which is after the select has become a CMovFP node. The combine of
; that node used to swap the two zeros forever.

define i64 @late_zero(float %a, float %b, i32 %x, i64 %n) {
; CHECK-LABEL: late_zero:
; CHECK:         c.olt.s
; CHECK:         mov{{[tf]}} $2, $zero, $fcc0
; CHECK:         addiu $3, $zero, 0
  %cmp = fcmp olt float %a, %b
  %ext = zext i32 %x to i64
  %shr = lshr i64 %ext, %n
  %sel = select i1 %cmp, i64 %shr, i64 0
  ret i64 %sel
}
