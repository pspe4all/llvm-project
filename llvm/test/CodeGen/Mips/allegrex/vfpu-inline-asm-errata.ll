; RUN: llc < %s -mtriple=mipsallegrexel-sony-psp -mattr=+vfpu,+noabicalls -relocation-model=static -filetype=obj -o %t
; RUN: llvm-objdump -d --mattr=+vfpu --no-show-raw-insn --no-print-imm-hex %t | FileCheck %s

; The load after the inline assembly is not touched by the errata of "wb".
define <4 x float> @write(<4 x float> %a, ptr %p, ptr %q) {
; CHECK-LABEL: <write>:
; CHECK:      sv.q C000, 0($4), wb
; CHECK-NEXT: vnop
; CHECK-NEXT: vnop
; CHECK-NEXT: vnop
; CHECK-NEXT: vnop
; CHECK-NEXT: vnop
; CHECK:      lv.q
  call void asm sideeffect "sv.q $1, 0($0), wb", "r,C"(ptr %p, <4 x float> %a)
  %r = load <4 x float>, ptr %q
  ret <4 x float> %r
}

define <4 x float> @divide(<4 x float> %a, <4 x float> %b) {
; CHECK-LABEL: <divide>:
; CHECK-COUNT-4: vdiv.s
  %r = call <4 x float> asm "vdiv.q $0, $1, $2", "=C,C,C"(<4 x float> %a, <4 x float> %b)
  ret <4 x float> %r
}
