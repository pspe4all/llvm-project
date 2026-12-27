; RUN: llc < %s -mtriple=mipsallegrexel-sony-psp -relocation-model=static -mattr=+noabicalls | FileCheck %s

; A float in a register of integers, and the VFPU without its option.
define void @bits(float %a) {
; CHECK-LABEL: bits:
; CHECK:         mfc1 $[[R:[0-9]+]], $f12
; CHECK:         mtv $[[R]], S000
  call void asm sideeffect "mtv $0, S000", "r"(float %a)
  ret void
}

define float @back() {
; CHECK-LABEL: back:
; CHECK:         mfv $[[R:[0-9]+]], S000
; CHECK:         mtc1 $[[R]], $f0
  %r = call float asm sideeffect "mfv $0, S000", "=r"()
  ret float %r
}
