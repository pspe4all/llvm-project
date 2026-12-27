//===--- Mips.h - Declare Mips target feature support -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares Mips TargetInfo objects.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_LIB_BASIC_TARGETS_MIPS_H
#define LLVM_CLANG_LIB_BASIC_TARGETS_MIPS_H

#include "OSTargets.h"
#include "clang/Basic/TargetInfo.h"
#include "clang/Basic/TargetOptions.h"
#include "llvm/Support/Compiler.h"
#include "llvm/TargetParser/Triple.h"

namespace clang {
namespace targets {

class LLVM_LIBRARY_VISIBILITY MipsTargetInfo : public TargetInfo {
  std::string CPU;
  bool IsMips16;
  bool IsMicromips;
  bool IsNan2008;
  bool IsAbs2008;
  bool IsSingleFloat;
  bool IsNoABICalls;
  bool CanUseBSDABICalls;
  enum MipsFloatABI { HardFloat, SoftFloat } FloatABI;
  enum DspRevEnum { NoDSP, DSP1, DSP2 } DspRev;
  bool HasMSA;
  bool HasVFPU = false;
  bool DisableMadd4;
  bool NoOddSpreg;
  // ISA level and revision from the target features. The level is 1 to 5
  // for MIPS I to MIPS V, 32 or 64 for MIPS32 and MIPS64. The revision is 1
  // to 6 for MIPS32 and MIPS64 and 0 for the older ISAs.
  unsigned ISALevel = 0;
  unsigned ISARev = 0;
  // MIPS I and the R5900 have no ll and sc, so the llsc feature is not on by
  // default for them. The R5900 has no lld and scd either.
  bool HasLLSC = true;
  bool HasLLDSCD = true;

protected:
  enum FPModeEnum { FPXX, FP32, FP64 } FPMode;
  std::string ABI;

public:
  MipsTargetInfo(const llvm::Triple &Triple, const TargetOptions &)
      : TargetInfo(Triple), IsMips16(false), IsMicromips(false),
        IsNan2008(false), IsAbs2008(false), IsSingleFloat(false),
        IsNoABICalls(false), CanUseBSDABICalls(false), FloatABI(HardFloat),
        DspRev(NoDSP), HasMSA(false), DisableMadd4(false), FPMode(FPXX) {
    TheCXXABI.set(TargetCXXABI::GenericMIPS);

    if (isAllegrexTriple(Triple)) {
      setABI("eabi");
      WIntType = UnsignedInt;
    } else if (Triple.isMIPS32())
      setABI("o32");
    else if (Triple.isABIN32())
      setABI("n32");
    else
      setABI("n64");

    if (isAllegrexTriple(Triple))
      CPU = "allegrex";
    else
      CPU = ABI == "o32" ? "mips32r2" : "mips64r2";

    CanUseBSDABICalls = Triple.isOSFreeBSD() ||
                        Triple.isOSOpenBSD();
    HasStrictFP = true;
  }

  static bool isAllegrexTriple(const llvm::Triple &Triple) {
    return Triple.getArchName().starts_with("mipsallegrex");
  }

  // GCC for the PSP, whose C library is newlib, makes the types of 32 bits with
  // long: it shows in the names of the functions of C++.
  IntType getIntTypeByWidth(unsigned BitWidth, bool IsSigned) const override {
    if (BitWidth == 32 && isAllegrexTriple(getTriple()))
      return IsSigned ? SignedLong : UnsignedLong;
    return TargetInfo::getIntTypeByWidth(BitWidth, IsSigned);
  }
  IntType getLeastIntTypeByWidth(unsigned BitWidth,
                                 bool IsSigned) const override {
    if (BitWidth == 32 && isAllegrexTriple(getTriple()))
      return IsSigned ? SignedLong : UnsignedLong;
    return TargetInfo::getLeastIntTypeByWidth(BitWidth, IsSigned);
  }

  bool isIEEE754_2008Default() const { return ISARev == 6; }

  enum FPModeEnum getDefaultFPMode() const {
    if ((ISALevel == 32 && ISARev == 6) || ABI == "n32" || ABI == "n64" ||
        ABI == "64")
      return FP64;
    else if (ISALevel == 1 || CPU == "allegrex")
      return FP32;
    else
      return FPXX;
  }

  bool isNan2008() const override { return IsNan2008; }

  bool processorSupportsGPR64() const {
    return ISALevel == 64 || (ISALevel >= 3 && ISALevel <= 5);
  }

  StringRef getABI() const override { return ABI; }

  bool setABI(const std::string &Name) override {
    if (Name == "o32") {
      setO32ABITypes();
      ABI = Name;
      return true;
    }

    if (Name == "eabi") {
      setO32ABITypes();
      // The stack is only aligned on 16 bytes; a 4x4 matrix is not worth more.
      MaxVectorAlign = 128;
      DefaultAlignForAttributeAligned = 64;
      ABI = Name;
      return true;
    }
    if (Name == "n32") {
      setN32ABITypes();
      ABI = Name;
      return true;
    }
    if (Name == "n64") {
      setN64ABITypes();
      ABI = Name;
      return true;
    }
    return false;
  }

  void setO32ABITypes() {
    Int64Type = SignedLongLong;
    IntMaxType = Int64Type;
    LongDoubleFormat = &llvm::APFloat::IEEEdouble();
    LongDoubleWidth = LongDoubleAlign = 64;
    LongWidth = LongAlign = 32;
    MaxAtomicPromoteWidth = MaxAtomicInlineWidth = 32;
    PointerWidth = PointerAlign = 32;
    PtrDiffType = IntPtrType = SignedInt;
    SizeType = UnsignedInt;
    SuitableAlign = 64;
  }

  void setN32N64ABITypes() {
    LongDoubleWidth = LongDoubleAlign = 128;
    LongDoubleFormat = &llvm::APFloat::IEEEquad();
    if (getTriple().isOSFreeBSD()) {
      LongDoubleWidth = LongDoubleAlign = 64;
      LongDoubleFormat = &llvm::APFloat::IEEEdouble();
    }
    MaxAtomicPromoteWidth = MaxAtomicInlineWidth = 64;
    SuitableAlign = 128;
  }

  void setN64ABITypes() {
    setN32N64ABITypes();
    if (getTriple().isOSOpenBSD()) {
      Int64Type = SignedLongLong;
    } else {
      Int64Type = SignedLong;
    }
    IntMaxType = Int64Type;
    LongWidth = LongAlign = 64;
    PointerWidth = PointerAlign = 64;
    PtrDiffType = IntPtrType = SignedLong;
    SizeType = UnsignedLong;
  }

  void setN32ABITypes() {
    setN32N64ABITypes();
    Int64Type = SignedLongLong;
    IntMaxType = Int64Type;
    LongWidth = LongAlign = 32;
    PointerWidth = PointerAlign = 32;
    PtrDiffType = IntPtrType = SignedInt;
    SizeType = UnsignedInt;
  }

  bool isValidCPUName(StringRef Name) const override;
  void fillValidCPUList(SmallVectorImpl<StringRef> &Values) const override;

  bool setCPU(StringRef Name) override {
    CPU = Name;
    return isValidCPUName(Name);
  }

  const std::string &getCPU() const { return CPU; }
  bool
  initFeatureMap(llvm::StringMap<bool> &Features, DiagnosticsEngine &Diags,
                 StringRef CPU,
                 const std::vector<std::string> &FeaturesVec) const override {
    if (CPU.empty())
      CPU = getCPU();
    if (CPU == "octeon")
      Features["mips64r2"] = Features["cnmips"] = true;
    else if (CPU == "octeon+")
      Features["mips64r2"] = Features["cnmips"] = Features["cnmipsp"] = true;
    else if (CPU == "allegrex")
      Features["allegrex"] = Features["single-float"] = true;
    else if (StringRef ISA = getISAForCPU(CPU); ISA != CPU) {
      Features[ISA] = true;
      setASEsForCPU(CPU, Features);
    } else
      Features[CPU] = true;
    // MIPS I and the R5900 have no ll and sc.
    if (getISAForCPU(CPU) != "mips1" && CPU != "r5900")
      Features["llsc"] = true;
    return TargetInfo::initFeatureMap(Features, Diags, CPU, FeaturesVec);
  }

  void setISAFromFeatures(const std::vector<std::string> &Features);

  // The ISA a CPU name without a backend feature of its own stands for, or
  // the CPU name itself.
  static StringRef getISAForCPU(StringRef CPU);

  // Enable the ASEs that GCC enables for a CPU name, such as DSP for 24kef.
  static void setASEsForCPU(StringRef CPU, llvm::StringMap<bool> &Features);

  void getTargetDefines(const LangOptions &Opts,
                        MacroBuilder &Builder) const override;

  llvm::SmallVector<Builtin::InfosShard> getTargetBuiltins() const override;

  bool hasFeature(StringRef Feature) const override;

  BuiltinVaListKind getBuiltinVaListKind() const override {
    return TargetInfo::VoidPtrBuiltinVaList;
  }

  ArrayRef<const char *> getGCCRegNames() const override {
    static const char *const GCCRegNames[] = {
        // CPU register names
        // Must match second column of GCCRegAliases
        "$0", "$1", "$2", "$3", "$4", "$5", "$6", "$7", "$8", "$9", "$10",
        "$11", "$12", "$13", "$14", "$15", "$16", "$17", "$18", "$19", "$20",
        "$21", "$22", "$23", "$24", "$25", "$26", "$27", "$28", "$29", "$30",
        "$31",
        // Floating point register names
        "$f0", "$f1", "$f2", "$f3", "$f4", "$f5", "$f6", "$f7", "$f8", "$f9",
        "$f10", "$f11", "$f12", "$f13", "$f14", "$f15", "$f16", "$f17", "$f18",
        "$f19", "$f20", "$f21", "$f22", "$f23", "$f24", "$f25", "$f26", "$f27",
        "$f28", "$f29", "$f30", "$f31",
        // Hi/lo and condition register names
        "hi", "lo", "", "$fcc0", "$fcc1", "$fcc2", "$fcc3", "$fcc4", "$fcc5",
        "$fcc6", "$fcc7", "$ac1hi", "$ac1lo", "$ac2hi", "$ac2lo", "$ac3hi",
        "$ac3lo",
        // MSA register names
        "$w0", "$w1", "$w2", "$w3", "$w4", "$w5", "$w6", "$w7", "$w8", "$w9",
        "$w10", "$w11", "$w12", "$w13", "$w14", "$w15", "$w16", "$w17", "$w18",
        "$w19", "$w20", "$w21", "$w22", "$w23", "$w24", "$w25", "$w26", "$w27",
        "$w28", "$w29", "$w30", "$w31",
        // MSA control register names
        "$msair", "$msacsr", "$msaaccess", "$msasave", "$msamodify",
        "$msarequest", "$msamap", "$msaunmap",
        // VFPU register names
        "S000", "S001", "S002", "S003", "S010", "S011", "S012", "S013", "S020",
        "S021", "S022", "S023", "S030", "S031", "S032", "S033", "S100", "S101",
        "S102", "S103", "S110", "S111", "S112", "S113", "S120", "S121", "S122",
        "S123", "S130", "S131", "S132", "S133", "S200", "S201", "S202", "S203",
        "S210", "S211", "S212", "S213", "S220", "S221", "S222", "S223", "S230",
        "S231", "S232", "S233", "S300", "S301", "S302", "S303", "S310", "S311",
        "S312", "S313", "S320", "S321", "S322", "S323", "S330", "S331", "S332",
        "S333", "S400", "S401", "S402", "S403", "S410", "S411", "S412", "S413",
        "S420", "S421", "S422", "S423", "S430", "S431", "S432", "S433", "S500",
        "S501", "S502", "S503", "S510", "S511", "S512", "S513", "S520", "S521",
        "S522", "S523", "S530", "S531", "S532", "S533", "S600", "S601", "S602",
        "S603", "S610", "S611", "S612", "S613", "S620", "S621", "S622", "S623",
        "S630", "S631", "S632", "S633", "S700", "S701", "S702", "S703", "S710",
        "S711", "S712", "S713", "S720", "S721", "S722", "S723", "S730", "S731",
        "S732", "S733", "C000", "C010", "C020", "C030", "C100", "C110", "C120",
        "C130", "C200", "C210", "C220", "C230", "C300", "C310", "C320", "C330",
        "C400", "C410", "C420", "C430", "C500", "C510", "C520", "C530", "C600",
        "C610", "C620", "C630", "C700", "C710", "C720", "C730", "R000", "R001",
        "R002", "R003", "R100", "R101", "R102", "R103", "R200", "R201", "R202",
        "R203", "R300", "R301", "R302", "R303", "R400", "R401", "R402", "R403",
        "R500", "R501", "R502", "R503", "R600", "R601", "R602", "R603", "R700",
        "R701", "R702", "R703", "M000", "M100", "M200", "M300", "M400", "M500",
        "M600", "M700"
    };
    return llvm::ArrayRef(GCCRegNames);
  }

  bool validateAsmConstraint(const char *&Name,
                             TargetInfo::ConstraintInfo &Info) const override {
    switch (*Name) {
    default:
      return false;
    case 'r': // CPU registers.
    case 'd': // Equivalent to "r" unless generating MIPS16 code.
    case 'y': // Equivalent to "r", backward compatibility only.
    case 'c': // $25 for indirect jumps
    case 'l': // lo register
    case 'x': // hilo register pair
      Info.setAllowsRegister();
      return true;
    case 'C': // Registers of the VFPU
      if (!HasVFPU)
        return false;
      Info.setAllowsRegister();
      return true;
    case 'Y':
      // Yc and Yr: a column and a row of the VFPU
      if (HasVFPU && (Name[1] == 'c' || Name[1] == 'r')) {
        Info.setAllowsRegister();
        Name++;
        return true;
      }
      return false;
    case 'f': // floating-point registers.
      Info.setAllowsRegister();
      return FloatABI != SoftFloat;
    case 'I': // Signed 16-bit constant
    case 'J': // Integer 0
    case 'K': // Unsigned 16-bit constant
    case 'L': // Signed 32-bit constant, lower 16-bit zeros (for lui)
    case 'M': // Constants not loadable via lui, addiu, or ori
    case 'N': // Constant -1 to -65535
    case 'O': // A signed 15-bit constant
    case 'P': // A constant between 1 go 65535
      return true;
    case 'R': // An address that can be used in a non-macro load or store
      Info.setAllowsMemory();
      return true;
    case 'Z':
      if (Name[1] == 'C') { // An address usable by ll, and sc.
        Info.setAllowsMemory();
        Name++; // Skip over 'Z'.
        return true;
      }
      return false;
    }
  }

  std::string convertConstraint(const char *&Constraint) const override {
    std::string R;
    switch (*Constraint) {
    case 'Z': // Two-character constraint; add "^" hint for later parsing.
      if (Constraint[1] == 'C') {
        R = std::string("^") + std::string(Constraint, 2);
        Constraint++;
        return R;
      }
      break;
    case 'Y': // Yc and Yr
      if (Constraint[1] == 'c' || Constraint[1] == 'r') {
        R = std::string("^") + std::string(Constraint, 2);
        Constraint++;
        return R;
      }
      break;
    }
    return TargetInfo::convertConstraint(Constraint);
  }

  std::string_view getClobbers() const override {
    // In GCC, $1 is not widely used in generated code (it's used only in a few
    // specific situations), so there is no real need for users to add it to
    // the clobbers list if they want to use it in their inline assembly code.
    //
    // In LLVM, $1 is treated as a normal GPR and is always allocatable during
    // code generation, so using it in inline assembly without adding it to the
    // clobbers list can cause conflicts between the inline assembly code and
    // the surrounding generated code.
    //
    // Another problem is that LLVM is allowed to choose $1 for inline assembly
    // operands, which will conflict with the ".set at" assembler option (which
    // we use only for inline assembly, in order to maintain compatibility with
    // GCC) and will also conflict with the user's usage of $1.
    //
    // The easiest way to avoid these conflicts and keep $1 as an allocatable
    // register for generated code is to automatically clobber $1 for all inline
    // assembly code.
    //
    // FIXME: We should automatically clobber $1 only for inline assembly code
    // which actually uses it. This would allow LLVM to use $1 for inline
    // assembly operands if the user's assembly code doesn't use it.
    return "~{$1}";
  }

  bool handleTargetFeatures(std::vector<std::string> &Features,
                            DiagnosticsEngine &Diags) override {
    // The defaults below depend on the ISA, so set it first.
    setISAFromFeatures(Features);
    IsMips16 = false;
    IsMicromips = false;
    IsNan2008 = isIEEE754_2008Default();
    IsAbs2008 = isIEEE754_2008Default();
    IsSingleFloat = false;
    FloatABI = HardFloat;
    DspRev = NoDSP;
    HasVFPU = false;
    NoOddSpreg = false;
    FPMode = getDefaultFPMode();
    bool OddSpregGiven = false;
    bool StrictAlign = false;
    bool FpGiven = false;
    bool IsR5900 = false;
    bool UseLLSC = false;

    for (const auto &Feature : Features) {
      if (Feature == "+single-float")
        IsSingleFloat = true;
      else if (Feature == "+soft-float")
        FloatABI = SoftFloat;
      else if (Feature == "+mips16")
        IsMips16 = true;
      else if (Feature == "+micromips")
        IsMicromips = true;
      else if (Feature == "+strict-align")
        StrictAlign = true;
      else if (Feature == "+dsp")
        DspRev = std::max(DspRev, DSP1);
      else if (Feature == "+dspr2")
        DspRev = std::max(DspRev, DSP2);
      else if (Feature == "+vfpu" || Feature == "+vfpu-float")
        HasVFPU = true;
      else if (Feature == "+msa")
        HasMSA = true;
      else if (Feature == "+nomadd4")
        DisableMadd4 = true;
      else if (Feature == "+fp64") {
        FPMode = FP64;
        FpGiven = true;
      } else if (Feature == "-fp64") {
        FPMode = FP32;
        FpGiven = true;
      } else if (Feature == "+fpxx") {
        FPMode = FPXX;
        FpGiven = true;
      } else if (Feature == "+nan2008")
        IsNan2008 = true;
      else if (Feature == "-nan2008")
        IsNan2008 = false;
      else if (Feature == "+abs2008")
        IsAbs2008 = true;
      else if (Feature == "-abs2008")
        IsAbs2008 = false;
      else if (Feature == "+noabicalls")
        IsNoABICalls = true;
      else if (Feature == "+r5900")
        IsR5900 = true;
      else if (Feature == "+llsc")
        UseLLSC = true;
      else if (Feature == "+nooddspreg") {
        NoOddSpreg = true;
        OddSpregGiven = false;
      } else if (Feature == "-nooddspreg") {
        NoOddSpreg = false;
        OddSpregGiven = true;
      }
    }

    if (FPMode == FPXX && !OddSpregGiven)
      NoOddSpreg = true;

    HasUnalignedAccess = ISARev >= 6 && !StrictAlign;

    if (HasMSA && !FpGiven) {
      FPMode = FP64;
      Features.push_back("+fp64");
    }

    // Before MIPS32, single-precision arithmetic can't use the odd FPRs when
    // the FPRs are 32 bits wide. The R5900 has 32 single-precision FPRs. Like
    // GCC, -modd-spreg still allows them. Pass nooddspreg on so that the
    // backend agrees.
    if (ABI == "o32" && ISALevel < 32 && FPMode != FP64 && !IsR5900 &&
        !OddSpregGiven && !NoOddSpreg) {
      NoOddSpreg = true;
      Features.push_back("+nooddspreg");
    }

    // Without ll and sc, the backend uses libcalls for atomic operations.
    HasLLSC = UseLLSC;
    HasLLDSCD = HasLLSC && !IsR5900;
    if (!HasLLSC)
      MaxAtomicInlineWidth = 0;
    else if (!HasLLDSCD && MaxAtomicInlineWidth > 32)
      MaxAtomicInlineWidth = 32;

    resetDataLayout();

    return true;
  }

  int getEHDataRegisterNumber(unsigned RegNo) const override {
    // Like GCC, $4 - $7, or only $4 and $5 in MIPS16 code.
    if (RegNo < (IsMips16 ? 2 : 4))
      return RegNo + 4;
    return -1;
  }

  bool isCLZForZeroUndef() const override { return false; }

  ArrayRef<TargetInfo::GCCRegAlias> getGCCRegAliases() const override {
    static const TargetInfo::GCCRegAlias O32RegAliases[] = {
        {{"at"}, "$1"},  {{"v0"}, "$2"},         {{"v1"}, "$3"},
        {{"a0"}, "$4"},  {{"a1"}, "$5"},         {{"a2"}, "$6"},
        {{"a3"}, "$7"},  {{"t0"}, "$8"},         {{"t1"}, "$9"},
        {{"t2"}, "$10"}, {{"t3"}, "$11"},        {{"t4"}, "$12"},
        {{"t5"}, "$13"}, {{"t6"}, "$14"},        {{"t7"}, "$15"},
        {{"s0"}, "$16"}, {{"s1"}, "$17"},        {{"s2"}, "$18"},
        {{"s3"}, "$19"}, {{"s4"}, "$20"},        {{"s5"}, "$21"},
        {{"s6"}, "$22"}, {{"s7"}, "$23"},        {{"t8"}, "$24"},
        {{"t9"}, "$25"}, {{"k0"}, "$26"},        {{"k1"}, "$27"},
        {{"gp"}, "$28"}, {{"sp", "$sp"}, "$29"}, {{"fp", "$fp"}, "$30"},
        {{"ra"}, "$31"}
    };
    static const TargetInfo::GCCRegAlias NewABIRegAliases[] = {
        {{"at"}, "$1"},  {{"v0"}, "$2"},         {{"v1"}, "$3"},
        {{"a0"}, "$4"},  {{"a1"}, "$5"},         {{"a2"}, "$6"},
        {{"a3"}, "$7"},  {{"a4"}, "$8"},         {{"a5"}, "$9"},
        {{"a6"}, "$10"}, {{"a7"}, "$11"},        {{"t0"}, "$12"},
        {{"t1"}, "$13"}, {{"t2"}, "$14"},        {{"t3"}, "$15"},
        {{"s0"}, "$16"}, {{"s1"}, "$17"},        {{"s2"}, "$18"},
        {{"s3"}, "$19"}, {{"s4"}, "$20"},        {{"s5"}, "$21"},
        {{"s6"}, "$22"}, {{"s7"}, "$23"},        {{"t8"}, "$24"},
        {{"t9"}, "$25"}, {{"k0"}, "$26"},        {{"k1"}, "$27"},
        {{"gp"}, "$28"}, {{"sp", "$sp"}, "$29"}, {{"fp", "$fp"}, "$30"},
        {{"ra"}, "$31"}
    };
    if (ABI == "o32" || ABI == "eabi")
      return llvm::ArrayRef(O32RegAliases);
    return llvm::ArrayRef(NewABIRegAliases);
  }

  bool hasInt128Type() const override {
    return (ABI == "n32" || ABI == "n64") || getTargetOpts().ForceEnableInt128;
  }

  unsigned getUnwindWordWidth() const override;

  bool validateTarget(DiagnosticsEngine &Diags) const override;
  bool hasBitIntType() const override { return true; }

  std::pair<unsigned, unsigned> hardwareInterferenceSizes() const override {
    return std::make_pair(32, 32);
  }
};

class LLVM_LIBRARY_VISIBILITY WindowsMipsTargetInfo
    : public WindowsTargetInfo<MipsTargetInfo> {
  const llvm::Triple Triple;

public:
  WindowsMipsTargetInfo(const llvm::Triple &Triple, const TargetOptions &Opts);

  void getVisualStudioDefines(const LangOptions &Opts,
                              MacroBuilder &Builder) const;

  BuiltinVaListKind getBuiltinVaListKind() const override;

  CallingConvCheckResult checkCallingConvention(CallingConv CC) const override;
};

// Windows MIPS, MS (C++) ABI
class LLVM_LIBRARY_VISIBILITY MicrosoftMipsTargetInfo
    : public WindowsMipsTargetInfo {
public:
  MicrosoftMipsTargetInfo(const llvm::Triple &Triple,
                          const TargetOptions &Opts);

  void getTargetDefines(const LangOptions &Opts,
                        MacroBuilder &Builder) const override;
};

// MIPS MinGW target
class LLVM_LIBRARY_VISIBILITY MinGWMipsTargetInfo
    : public WindowsMipsTargetInfo {
public:
  MinGWMipsTargetInfo(const llvm::Triple &Triple, const TargetOptions &Opts);

  void getTargetDefines(const LangOptions &Opts,
                        MacroBuilder &Builder) const override;
};
} // namespace targets
} // namespace clang

#endif // LLVM_CLANG_LIB_BASIC_TARGETS_MIPS_H
