; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu -verify-machineinstrs < %s | FileCheck %s

; Branches on what vcmp gives, without a general register

define i32 @any_q(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: any_q:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    bvf 4, $BB{{.*}}
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %t = icmp ne i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

define i32 @not_all_q(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: not_all_q:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    bvt 5, $BB{{.*}}
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 32
  %t = icmp eq i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

define i32 @third_t(<3 x float> %a, <3 x float> %b) {
; CHECK-LABEL: third_t:
; CHECK:         vcmp.t EQ, C000, C010
; CHECK-NEXT:    bvf 2, $BB{{.*}}
  %c = call i32 @llvm.mips.vfpu.vcmp.t(i32 1, <3 x float> %a, <3 x float> %b)
  %m = and i32 %c, 4
  %t = icmp ne i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

define i32 @shifted_p(<2 x float> %a, <2 x float> %b) {
; CHECK-LABEL: shifted_p:
; CHECK:         vcmp.p LE, C000, C010
; CHECK-NEXT:    bvf 5, $BB{{.*}}
  %c = call i32 @llvm.mips.vfpu.vcmp.p(i32 3, <2 x float> %a, <2 x float> %b)
  %h = lshr i32 %c, 5
  %m = and i32 %h, 1
  %t = icmp ne i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

; A condition on one number
define i32 @one_s(<1 x float> %a, <1 x float> %b) {
; CHECK-LABEL: one_s:
; CHECK:         vcmp.s EN, S001, S000
; CHECK-NEXT:    bvf 0, $BB{{.*}}
  %c = call i32 @llvm.mips.vfpu.vcmp.s(i32 9, <1 x float> %a, <1 x float> %b)
  %m = and i32 %c, 1
  %t = trunc i32 %m to i1
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

; Two bits have no branch.
define i32 @two_bits(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: two_bits:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    vnop
; CHECK-NEXT:    mfvc $1, VFPU_CC
; CHECK-NEXT:    andi $1, $1, 3
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 3
  %t = icmp ne i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 0
}

; The result has another use: vcmp is not done twice.
define i32 @used(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: used:
; CHECK:         vcmp.q LT, C000, C010
; CHECK-NEXT:    vnop
; CHECK-NEXT:    mfvc $2, VFPU_CC
; CHECK-NEXT:    andi $1, $2, 16
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %t = icmp ne i32 %m, 0
  br i1 %t, label %yes, label %no
yes:
  %r = call i32 @g()
  ret i32 %r
no:
  ret i32 %c
}

define i32 @loop(ptr %p, <4 x float> %b) {
; CHECK-LABEL: loop:
; CHECK:         lv.q C010, 0($4)
; CHECK-NEXT:    addiu $2, $2, 1
; CHECK-NEXT:    vcmp.q LT, C010, C000
; CHECK-NEXT:    bvf 4, $BB{{.*}}
; CHECK-NEXT:    addiu $4, $4, 16
entry:
  br label %again
again:
  %i = phi i32 [ 0, %entry ], [ %j, %again ]
  %j = add i32 %i, 1
  %q = getelementptr <4 x float>, ptr %p, i32 %i
  %a = load <4 x float>, ptr %q, align 16
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %a, <4 x float> %b)
  %m = and i32 %c, 16
  %t = icmp eq i32 %m, 0
  br i1 %t, label %again, label %found
found:
  ret i32 %i
}

declare i32 @g()
