// RUN: %clang -### -c %s --target=mipsallegrexel-sony-psp -O2 -funroll-loops 2>&1 | FileCheck %s
// RUN: %clang -### -c %s --target=mipsallegrexel-sony-psp -O2 2>&1 | FileCheck %s --check-prefix=NO
// RUN: %clang -### -c %s --target=mipsallegrexel-sony-psp -O2 -funroll-loops -fno-unroll-loops 2>&1 | FileCheck %s --check-prefix=NO
// RUN: %clang -### -c %s --target=mipsel-linux-gnu -O2 -funroll-loops 2>&1 | FileCheck %s --check-prefix=NO

// CHECK: "-mllvm" "-unroll-runtime" "-mllvm" "-unroll-allow-partial"
// NO-NOT: "-unroll-runtime"
