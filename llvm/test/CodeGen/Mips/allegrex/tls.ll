; The Allegrex has no rdhwr: a function finds the thread-local variables.
; RUN: llc -mtriple=mipsallegrexel-sony-psp < %s | FileCheck %s

@x = external thread_local global i32

define i32 @get() {
; CHECK-LABEL: get:
; CHECK-NOT:     rdhwr
; CHECK:         lui $[[R:[0-9]+]], %hi(__emutls_v.x)
; CHECK:         jal __emutls_get_address
; CHECK:         lw $2, 0($2)
  %p = call ptr @llvm.threadlocal.address.p0(ptr @x)
  %v = load i32, ptr %p
  ret i32 %v
}
