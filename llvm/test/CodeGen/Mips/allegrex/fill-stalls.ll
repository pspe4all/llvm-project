; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu,+single-float -target-abi=eabi -verify-machineinstrs < %s | FileCheck %s

; The pointers advance while the VFPU and the FPU calculate, and the store that
; follows has another offset. It can go to the delay slot then.

define void @scale(ptr noalias %out, ptr noalias %in, i32 %n) {
; CHECK-LABEL: scale:
; CHECK:       $[[LOOP:.*]]: # %loop
; CHECK:       lv.q [[V:C[0-9]+]], 0($5)
; CHECK-DAG:   addiu $5, $5, 16
; CHECK-DAG:   addiu $4, $4, 16
; CHECK:       vscl.q [[R:C[0-9]+]]
; CHECK-NEXT:  bnez {{.*}}, $[[LOOP]]
; CHECK-NEXT:  sv.q [[R]], -16($4)
entry:
  br label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %i1, %loop ]
  %p = getelementptr <4 x float>, ptr %in, i32 %i
  %q = getelementptr <4 x float>, ptr %out, i32 %i
  %v = load <4 x float>, ptr %p, align 16
  %d = call <1 x float> @llvm.mips.vfpu.vdot.q(<4 x float> %v, <4 x float> %v)
  %s = shufflevector <1 x float> %d, <1 x float> poison, <4 x i32> zeroinitializer
  %r = fmul <4 x float> %v, %s
  store <4 x float> %r, ptr %q, align 16
  %i1 = add nuw nsw i32 %i, 1
  %c = icmp eq i32 %i1, %n
  br i1 %c, label %end, label %loop
end:
  ret void
}

define void @fpu(ptr noalias %out, ptr noalias %in, float %a, float %b, i32 %n) {
; CHECK-LABEL: fpu:
; CHECK:       lwc1
; CHECK-DAG:   addiu $5, $5, 4
; CHECK-DAG:   addiu $4, $4, 4
; CHECK:       add.s
; CHECK:       swc1 {{.*}}, -4($4)
entry:
  br label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %i1, %loop ]
  %p = getelementptr float, ptr %in, i32 %i
  %q = getelementptr float, ptr %out, i32 %i
  %v = load float, ptr %p
  %m = fmul float %v, %a
  %r = fadd float %m, %b
  store float %r, ptr %q
  %i1 = add nuw nsw i32 %i, 1
  %c = icmp eq i32 %i1, %n
  br i1 %c, label %end, label %loop
end:
  ret void
}
