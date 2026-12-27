; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu -verify-machineinstrs < %s | FileCheck %s
; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu-float -verify-machineinstrs < %s | FileCheck %s

; Numbers that stay in the VFPU instead of going through the FPU, and vectors made
; in one move

; The phi, the comparison and the saturation do not leave the VFPU.
define void @normalize(ptr %r, ptr %p) {
  %a = load <3 x float>, ptr %p, align 16
  %d = call <1 x float> @llvm.mips.vfpu.vdot.t(<3 x float> %a, <3 x float> %a)
  %f = extractelement <1 x float> %d, i64 0
  %zero = fcmp oeq float %f, 0.0
  br i1 %zero, label %end, label %inverse

inverse:
  %i = call <1 x float> @llvm.mips.vfpu.vrsq.s(<1 x float> %d)
  %g = extractelement <1 x float> %i, i64 0
  br label %end

end:
  %s = phi float [ 0.0, %0 ], [ %g, %inverse ]
  %b = bitcast float %s to <1 x float>
  %v = call <3 x float> @llvm.mips.vfpu.vscl.t(<3 x float> %a, <1 x float> %b)
  %w = call <3 x float> @llvm.mips.vfpu.vsat1.t(<3 x float> %v)
  store <3 x float> %w, ptr %r, align 16
  ret void
}
; CHECK-LABEL: normalize:
; CHECK-NOT:     {{mfv|mtv|c.eq.s}}
; CHECK:         vdot.t [[D:S[0-9]+]],
; CHECK-NOT:     {{mfv|mtv|c.eq.s}}
; CHECK:         vcmp.s EZ, [[D]], [[D]]
; CHECK-NOT:     {{mfv|mtv|c.eq.s}}
; CHECK:         vpfxd [-1:1,-1:1,-1:1,-1:1]
; CHECK-NEXT:    vscl.t
; CHECK-NOT:     vmov.t
; CHECK:         jr $ra

; The FPU has most to do with this one: it does not move.
define float @not_moved(float %x, float %y, <4 x float> %a, i1 %c) {
  %f = extractelement <4 x float> %a, i64 1
  br i1 %c, label %then, label %end

then:
  %m = fmul float %x, %y
  br label %end

end:
  %s = phi float [ %x, %0 ], [ %m, %then ]
  %t = fdiv float %s, %y
  %u = fadd float %t, %f
  ret float %u
}
; CHECK-LABEL: not_moved:
; CHECK:         jr $ra

; A condition that is true for what is not a number has the opposite branch.
declare void @f()
define void @unordered(<4 x float> %a) {
  %f = extractelement <4 x float> %a, i64 1
  %g = extractelement <4 x float> %a, i64 2
  %c = fcmp ult float %f, %g
  br i1 %c, label %then, label %end, !prof !0

then:
  call void @f()
  br label %end

end:
  ret void
}
!0 = !{!"branch_weights", i32 1, i32 1}
; CHECK-LABEL: unordered:
; CHECK:         vcmp.s GE, S{{[0-9]+}}, S{{[0-9]+}}
; CHECK-NEXT:    bvt 0,

define i32 @flag(<4 x float> %a) {
  %f = extractelement <4 x float> %a, i64 1
  %g = extractelement <4 x float> %a, i64 2
  %c = fcmp ole float %f, %g
  %r = zext i1 %c to i32
  ret i32 %r
}
; CHECK-LABEL: flag:
; CHECK-NOT:     mfv
; CHECK:         vcmp.s LE,
; CHECK-NOT:     mfv
; CHECK:         jr $ra

; One comparison for a whole vector
define <4 x float> @choose(<4 x float> %a, <4 x float> %b) {
  %f = extractelement <4 x float> %a, i64 0
  %c = fcmp olt float %f, 1.0
  %r = select i1 %c, <4 x float> %a, <4 x float> %b
  ret <4 x float> %r
}
; CHECK-LABEL: choose:
; CHECK:         vcmp.s LT,
; CHECK-NEXT:    vcmovt.q C{{[0-9]+}}, C{{[0-9]+}}, 0

; A branch of the VFPU does not go further than the others.
define void @far(<4 x float> %a) {
  %f = extractelement <4 x float> %a, i64 1
  %c = fcmp olt float %f, 1.0
  br i1 %c, label %then, label %end

then:
  call void asm sideeffect ".space 200000", ""()
  br label %end

end:
  call void @f()
  ret void
}
; CHECK-LABEL: far:
; CHECK:         vcmp.s LT,
; CHECK-NEXT:    bvt 0, [[NEAR:\$BB[0-9_]+]]
; CHECK:         {{j|b}} $BB
; CHECK:       [[NEAR]]:

; Two constant columns: nothing is in memory.
define <16 x float> @constant_columns(<4 x float> %a, <4 x float> %b) {
  %m = shufflevector <4 x float> %a, <4 x float> %b, <16 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison>
  %r = shufflevector <16 x float> %m, <16 x float> <float 0.0, float 0.0, float 1.0, float 0.0, float 0.0, float 2.0, float 0.0, float 1.0, float poison, float poison, float poison, float poison, float poison, float poison, float poison, float poison>, <16 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7, i32 16, i32 17, i32 18, i32 19, i32 20, i32 21, i32 22, i32 23>
  ret <16 x float> %r
}
; CHECK-LABEL: constant_columns:
; CHECK-NOT:     lv.
; CHECK-DAG:     vidt.q C020
; CHECK-DAG:     vpfxs [0,2,0,1]
; CHECK-NOT:     lv.
; CHECK:         jr $ra

; Mostly zeros
define <4 x float> @mostly_zeros(<4 x float> %a) {
  %f = extractelement <4 x float> %a, i64 2
  %r = insertelement <4 x float> <float poison, float 0.0, float 0.0, float 0.0>, float %f, i64 0
  ret <4 x float> %r
}
; CHECK-LABEL: mostly_zeros:
; CHECK-NOT:     vmov.s
; CHECK:         jr $ra

; By the same number everywhere
define <4 x float> @scale(<4 x float> %a, <1 x float> %b) {
  %s = shufflevector <1 x float> %b, <1 x float> poison, <4 x i32> zeroinitializer
  %r = fmul <4 x float> %s, %a
  ret <4 x float> %r
}
; CHECK-LABEL: scale:
; CHECK:         vscl.q C000, C000, S010

; Other places and signs: one prefix
define <4 x float> @permute(<4 x float> %a) {
  %x = extractelement <4 x float> %a, i64 3
  %y = extractelement <4 x float> %a, i64 2
  %z = extractelement <4 x float> %a, i64 1
  %n = fneg float %z
  %1 = insertelement <4 x float> poison, float %x, i64 0
  %2 = insertelement <4 x float> %1, float %y, i64 1
  %3 = insertelement <4 x float> %2, float %n, i64 2
  %4 = shufflevector <4 x float> %3, <4 x float> %a, <4 x i32> <i32 0, i32 1, i32 2, i32 4>
  ret <4 x float> %4
}
; CHECK-LABEL: permute:
; CHECK:         vpfxs [w,z,-y,x]
; CHECK-NEXT:    vmov.q
; CHECK-NEXT:    jr $ra

; The copy to the VFPU at the start of a block is in two instructions, with $at:
; the first one does not go alone to the delay slot of the branch.
define <1 x float> @copy_in_successor(i32 %c, float %x, <1 x float> %a) {
  %z = icmp eq i32 %c, 0
  br i1 %z, label %end, label %then, !prof !1

then:
  %b = bitcast float %x to <1 x float>
  %s = fadd <1 x float> %a, %b
  %t = fmul <1 x float> %s, %s
  ret <1 x float> %t

end:
  call void @f()
  ret <1 x float> %a
}
!1 = !{!"branch_weights", i32 1, i32 1000}
; CHECK-LABEL: copy_in_successor:
; CHECK:         mfc1 [[T:\$[0-9]+]], $f12
; CHECK-NOT:     {{jr|jal|bne|beq|\$1,}}
; CHECK:         mtv [[T]],
