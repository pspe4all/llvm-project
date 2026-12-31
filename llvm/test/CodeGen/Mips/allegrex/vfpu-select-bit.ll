; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu -verify-machineinstrs < %s | FileCheck %s

; One result of vcmp chooses between two vectors, without a general register.

define <4 x float> @any_q(<4 x float> %a, <4 x float> %b, <4 x float> %t, <4 x float> %f) {
; CHECK-LABEL: any_q:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    vcmovt.q C030, C020, 4
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %z = icmp ne i32 %m, 0
  %r = select i1 %z, <4 x float> %t, <4 x float> %f
  ret <4 x float> %r
}

; The opposite: the two values change places.
define <4 x float> @not_third_q(<4 x float> %a, <4 x float> %b, <4 x float> %t, <4 x float> %f) {
; CHECK-LABEL: not_third_q:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    vcmovt.q C020, C030, 2
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 4
  %z = icmp eq i32 %m, 0
  %r = select i1 %z, <4 x float> %t, <4 x float> %f
  ret <4 x float> %r
}

; What is compared and what is chosen may have different sizes.
define <4 x float> @all_t(<3 x float> %a, <3 x float> %b, <4 x float> %t, <4 x float> %f) {
; CHECK-LABEL: all_t:
; CHECK:         vcmp.t LE, C000, C010
; CHECK-NEXT:    vcmovt.q C030, C020, 5
  %c = call i32 @llvm.mips.vfpu.vcmp.t(i32 3, <3 x float> %a, <3 x float> %b)
  %m = and i32 %c, 32
  %z = icmp ne i32 %m, 0
  %r = select i1 %z, <4 x float> %t, <4 x float> %f
  ret <4 x float> %r
}

define <2 x i32> @integers(<4 x float> %a, <4 x float> %b, <2 x i32> %t, <2 x i32> %f) {
; CHECK-LABEL: integers:
; CHECK:         vcmp.q EQ, C000, C010
; CHECK-NEXT:    vcmovt.p C030, C020, 5
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 1, <4 x float> %a, <4 x float> %b)
  %h = lshr i32 %c, 5
  %m = and i32 %h, 1
  %z = icmp ne i32 %m, 0
  %r = select i1 %z, <2 x i32> %t, <2 x i32> %f
  ret <2 x i32> %r
}

; What is compared may be what is chosen.
define <4 x float> @same(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: same:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    vcmovt.q C010, C000, 4
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %z = icmp ne i32 %m, 0
  %r = select i1 %z, <4 x float> %a, <4 x float> %b
  ret <4 x float> %r
}

; A branch goes around a division.
define <4 x float> @division(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: division:
; CHECK-NOT:     vcmovt
; CHECK-NOT:     mfvc
; CHECK:         vcmp.q LT,
; CHECK-NEXT:    bv{{[tf]}} 4,
; CHECK:         vdiv.s
  %d = fdiv <4 x float> %a, %b
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %z = icmp ne i32 %m, 0
  %r = select i1 %z, <4 x float> %d, <4 x float> %a
  ret <4 x float> %r
}

; The same when two numbers are compared.
define <4 x float> @division_numbers(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: division_numbers:
; CHECK-NOT:     vcmovt
; CHECK:         vcmp.s LT,
; CHECK-NEXT:    bv{{[tf]}} 0,
; CHECK:         vdiv.s
  %d = fdiv <4 x float> %a, %b
  %x = extractelement <4 x float> %a, i64 1
  %y = extractelement <4 x float> %b, i64 1
  %z = fcmp olt float %x, %y
  %r = select i1 %z, <4 x float> %d, <4 x float> %a
  ret <4 x float> %r
}

; One division takes hardly more time than a branch.
define <4 x float> @one_division(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: one_division:
; CHECK:         div.s
; CHECK-NOT:     bv{{[tf]}}
; CHECK:         vcmovt.q
  %x = extractelement <4 x float> %a, i64 1
  %y = extractelement <4 x float> %b, i64 1
  %q = fdiv float %x, %y
  %i = insertelement <4 x float> poison, float %q, i64 0
  %s = shufflevector <4 x float> %i, <4 x float> poison, <4 x i32> zeroinitializer
  %d = fmul <4 x float> %a, %s
  %z = fcmp olt float %x, %y
  %r = select i1 %z, <4 x float> %d, <4 x float> %a
  ret <4 x float> %r
}

; Zero is compared to avoid a division by it: the quotient nearly always serves.
define <4 x float> @not_zero(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: not_zero:
; CHECK:         vdiv.s
; CHECK-NOT:     bv{{[tf]}}
; CHECK:         vcmovt.q
  %d = fdiv <4 x float> %a, %b
  %y = extractelement <4 x float> %b, i64 1
  %z = fcmp ogt float %y, 0.0
  %r = select i1 %z, <4 x float> %d, <4 x float> %a
  ret <4 x float> %r
}

declare i32 @llvm.mips.vfpu.vcmp.t(i32 immarg, <3 x float>, <3 x float>)
declare i32 @llvm.mips.vfpu.vcmp.q(i32 immarg, <4 x float>, <4 x float>)
