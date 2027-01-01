; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu -verify-machineinstrs \
; RUN:   < %s | FileCheck %s
; RUN: llc -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu \
; RUN:   -disable-mips-df-likely < %s | FileCheck %s --check-prefix=OFF

; With nothing before the branch for its delay slot, the first instruction of
; the target goes there. A "likely" branch drops it when it is not taken.

; OFF-NOT: {{b[a-z]+l}} $

declare void @f(i32)
declare void @g()

; CHECK-LABEL: join:
; CHECK: beqzl $1, [[YES:\$BB[0-9_]+]]
; CHECK-NEXT: lw $1, 0($17)
; CHECK: jal g
; CHECK-NEXT: nop
; CHECK: lw $1, 0($17)
; CHECK-NEXT: [[YES]]:
; CHECK-NEXT: lw $17
define i32 @join(i32 %a, i32 %b, ptr %p) nounwind {
  call void @f(i32 %a)
  %v = load i32, ptr %p
  %c = icmp eq i32 %v, 0
  br i1 %c, label %yes, label %no

no:
  call void @g()
  br label %yes

yes:
  %w = load i32, ptr %p
  %s = add i32 %w, %b
  ret i32 %s
}

; Too far for a branch: it may have to be turned around.
; CHECK-LABEL: far:
; CHECK-NOT: {{b[a-z]+l}} $
; CHECK: .space 70000
define i32 @far(i32 %a, i32 %b, ptr %p) nounwind {
  call void @f(i32 %a)
  %v = load i32, ptr %p
  %c = icmp eq i32 %v, 0
  br i1 %c, label %yes, label %no

no:
  call void asm sideeffect ".space 70000", ""()
  call void @g()
  br label %yes

yes:
  %w = load i32, ptr %p
  %s = add i32 %w, %b
  ret i32 %s
}

; An instruction of the VFPU does not cross the branch.
; CHECK-LABEL: vector:
; CHECK-NOT: {{b[a-z]+l}} $
; CHECK: jr $ra
define void @vector(i32 %a, ptr %p, ptr %q) nounwind {
  call void @f(i32 %a)
  %v = load i32, ptr %p
  %c = icmp eq i32 %v, 0
  br i1 %c, label %yes, label %no

no:
  call void @g()
  br label %yes

yes:
  %w = load <4 x float>, ptr %q, align 16
  %s = fadd <4 x float> %w, %w
  store <4 x float> %s, ptr %q, align 16
  ret void
}

; The branches of the VFPU have their "likely" forms too.
; CHECK-LABEL: vcmp:
; CHECK: bv{{[tf]}}l 4, $BB
; CHECK-NEXT: lw $1, 0($16)
define i32 @vcmp(<4 x float> %a, <4 x float> %b, ptr %p) nounwind {
  call void @g()
  %x = load <4 x float>, ptr %p, align 16
  %c = call i32 @llvm.mips.vfpu.vcmp.q(i32 2, <4 x float> %x, <4 x float> %x)
  %m = and i32 %c, 16
  %t = icmp eq i32 %m, 0
  br i1 %t, label %yes, label %no

no:
  call void @g()
  br label %yes

yes:
  %w = load i32, ptr %p
  %s = add i32 %w, 1
  ret i32 %s
}

declare i32 @llvm.mips.vfpu.vcmp.q(i32 immarg, <4 x float>, <4 x float>)
