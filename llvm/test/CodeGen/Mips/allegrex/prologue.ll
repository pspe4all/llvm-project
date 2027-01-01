; RUN: llc -mtriple=mipsallegrexel-sony-psp < %s | FileCheck %s

; A store that follows a store waits two cycles: the prologue puts the moves of
; the arguments between the stores. The directives for the unwinder would stop
; the scheduler, so they are there only if somebody reads them.

declare i32 @g(i32, i32, i32, i32)

; CHECK-LABEL: plain:
; CHECK-NOT: .cfi_
; CHECK: addiu $sp, $sp, -32
; CHECK-NEXT: sw $[[#R:]], {{[0-9]+}}($sp)
; CHECK-NEXT: move $[[#R]], ${{[4-7]}}
; CHECK-NOT: .cfi_
; CHECK: jr $ra
define i32 @plain(i32 %a, i32 %b, i32 %c, i32 %d) nounwind {
  %1 = call i32 @g(i32 %d, i32 %c, i32 %b, i32 %a)
  %2 = call i32 @g(i32 %a, i32 %b, i32 %c, i32 %d)
  %3 = call i32 @g(i32 %b, i32 %a, i32 %d, i32 %c)
  %4 = add i32 %1, %2
  %5 = add i32 %4, %3
  ret i32 %5
}

; CHECK-LABEL: unwound:
; CHECK: .cfi_def_cfa_offset 32
; CHECK: .cfi_offset 31,
; CHECK: jal g
define i32 @unwound(i32 %a, i32 %b, i32 %c, i32 %d) {
  %1 = call i32 @g(i32 %d, i32 %c, i32 %b, i32 %a)
  %2 = call i32 @g(i32 %a, i32 %b, i32 %c, i32 %d)
  %3 = call i32 @g(i32 %b, i32 %a, i32 %d, i32 %c)
  %4 = add i32 %1, %2
  %5 = add i32 %4, %3
  ret i32 %5
}

; CHECK-LABEL: tabled:
; CHECK: .cfi_def_cfa_offset 16
define void @tabled() nounwind uwtable {
  %1 = call i32 @g(i32 0, i32 0, i32 0, i32 0)
  ret void
}
