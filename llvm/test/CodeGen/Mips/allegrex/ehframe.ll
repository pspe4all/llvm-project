; RUN: llc -mtriple=mipsallegrexel-sony-psp -relocation-model=static < %s | \
; RUN:   FileCheck %s
; RUN: llc -mtriple=mipsallegrexel-sony-psp -relocation-model=static \
; RUN:   -filetype=obj < %s | llvm-readobj -r - | FileCheck %s --check-prefix=OBJ
; RUN: llc -mtriple=mipsel-elf -relocation-model=static < %s | \
; RUN:   FileCheck %s --check-prefix=ELF

; The PSP moves a program when it loads it, and the linker keeps no relocations
; for .eh_frame: its addresses must be relative, even for static code.

; CHECK: .cfi_personality 155, DW.ref.__gxx_personality_v0
; CHECK: .cfi_lsda 27, {{.*}}exception0
; ELF: .cfi_personality 128, DW.ref.__gxx_personality_v0
; ELF: .cfi_lsda 0, {{.*}}exception0

; OBJ: Section {{.*}} .rel.eh_frame {
; OBJ-NOT: R_MIPS_32
; OBJ: R_MIPS_PC32 DW.ref.__gxx_personality_v0
; OBJ-NOT: R_MIPS_32
; OBJ: }

define void @f() personality ptr @__gxx_personality_v0 {
entry:
  invoke void @g() to label %cont unwind label %lpad
lpad:
  %p = landingpad { ptr, i32 } catch ptr null
  ret void
cont:
  ret void
}

declare void @g()
declare i32 @__gxx_personality_v0(...)
