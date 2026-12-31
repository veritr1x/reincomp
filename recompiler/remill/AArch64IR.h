// Extra instruction forms for the pinned AArch64 decoder. All opcode fields,
// register numbers, lane layouts and addressing modes are resolved at lift time.
// Only ordinary SSA operations and Remill memory accesses reach the player.
#pragma once

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/Support/Endian.h>
#include <llvm/Support/Format.h>
#include <remill/BC/IntrinsicTable.h>
#include <remill/BC/Util.h>
#include <cstdint>

namespace reincomp {

class AArch64IR {
  using V = llvm::Value;
  using T = llvm::Type;
  using B = llvm::IRBuilder<>;
  B &b;
  V *state;
  const remill::IntrinsicTable &mem;
  const uint32_t w;
  const bool q, u;
  const unsigned size, m, n, d, width;

  unsigned bits(unsigned shift, unsigned count) const {
    return (w >> shift) & ((1u << count) - 1);
  }

  // State offsets are checked against Remill by static_assert in runtime.cpp.
  V *at(unsigned offset) { return b.CreateConstGEP1_64(b.getInt8Ty(), state, offset); }
  V *x(unsigned reg) { return at(544 + 16 * reg); }  // X31 is SP for addressing
  V *v(unsigned reg) { return at(16 + 16 * reg); }
  T *vec(unsigned lane, unsigned total) {
    return llvm::FixedVectorType::get(b.getIntNTy(lane), total / lane);
  }
  V *read(unsigned reg, unsigned lane, unsigned total = 128) {
    return b.CreateLoad(vec(lane, total), v(reg));
  }
  V *half(unsigned reg, unsigned lane) {
    return b.CreateLoad(vec(lane, 64), at(16 + 16 * reg + (q ? 8 : 0)));
  }
  void write(unsigned reg, V *value) {
    // Every scalar and 64-bit SIMD result zeros the rest of the register.
    const auto bits = value->getType()->getPrimitiveSizeInBits().getFixedValue();
    if (bits < 128)
      value = b.CreateZExt(b.CreateBitCast(value, b.getIntNTy(bits)), b.getInt128Ty());
    b.CreateStore(value, v(reg));
  }
  void narrow(V *value) {
    if (q) b.CreateStore(value, at(16 + 16 * d + 8));  // ...2 preserves the low half
    else write(d, value);
  }
  void writeX(V *value, bool wide) {
    if (d == 31) return;  // XZR
    auto *ext = b.CreateSExtOrTrunc(value, b.getIntNTy(wide ? 64 : 32));
    b.CreateStore(b.CreateZExtOrBitCast(ext, b.getInt64Ty()), x(d));
  }
  V *extend(V *value, T *type) {
    return u ? b.CreateZExt(value, type) : b.CreateSExt(value, type);
  }
  static llvm::Constant *num(V *like, uint64_t value) {
    return llvm::ConstantInt::get(like->getType(), value);
  }
  static V *zero(V *like) { return llvm::Constant::getNullValue(like->getType()); }

  // MOVI, MVNI, ORR, BIC and FMOV. Expand the immediate once in the compiler.
  bool modifiedImmediate() {
    const unsigned mode = bits(12, 4);
    const uint64_t imm = (bits(16, 3) << 5) | bits(5, 5);
    uint64_t value;
    if (mode < 8) value = (imm << (8 * (mode >> 1))) * 0x100000001ull;
    else if (mode < 12) value = (imm << (8 * ((mode >> 1) & 1))) * 0x1000100010001ull;
    else if (mode < 14) value = (mode == 12 ? (imm << 8) | 255 : (imm << 16) | 65535) * 0x100000001ull;
    else if (mode == 14) {
      value = 0;
      if (!u) value = imm * 0x101010101010101ull;
      else for (unsigned i = 0; i < 8; ++i) if (imm & (1u << i)) value |= 255ull << (8 * i);
    } else {
      if (u && !q) return false;
      const auto sign = imm >> 7, low = imm & 63;
      if (u) value = (sign << 63) | ((imm & 64 ? 0x3fc0ull : 0x4000ull) | low) << 48;
      else value = ((sign << 31) | ((imm & 64 ? 0x7c0ull : 0x800ull) | low) << 19) * 0x100000001ull;
    }
    if (u && mode < 14) value = ~value;
    V *result = llvm::ConstantInt::get(vec(64, width), value);
    if (mode < 12 && (mode & 1)) {
      auto *old = read(d, 64, width);
      result = u ? b.CreateAnd(old, result) : b.CreateOr(old, result);
    }
    write(d, result);
    return true;
  }

  bool threeSame() {
    const unsigned op = bits(11, 5);
    if (op == 30 && u) {  // FMAXP / FMINP
      const unsigned lane = (size & 1) ? 64 : 32;
      if (lane == 64 && !q) return false;
      auto *a = read(n, lane, width);
      auto *c = read(m, lane, width);
      auto *even = pair(a, c, width / lane, 0);
      auto *odd = pair(a, c, width / lane, 1);
      write(d, minmax(even, odd, size >= 2, false));
      return true;
    }
    const unsigned lane = 8u << size;
    if (lane == 64 && !q) return false;
    auto *a = read(n, lane, width);
    auto *c = read(m, lane, width);
    V *out;
    switch (op) {
      case 1:  // UQADD / SQADD
        out = b.CreateBinaryIntrinsic(u ? llvm::Intrinsic::uadd_sat : llvm::Intrinsic::sadd_sat, a, c);
        break;
      case 6: case 7: {  // CMGT / CMHI / CMGE / CMHS
        auto *pred = op == 6 ? (u ? b.CreateICmpUGT(a, c) : b.CreateICmpSGT(a, c))
                             : (u ? b.CreateICmpUGE(a, c) : b.CreateICmpSGE(a, c));
        out = b.CreateSExt(pred, a->getType());
        break;
      }
      case 8: {  // SSHL / USHL. Only the low signed byte sets the direction.
        auto *shift = b.CreateSExtOrTrunc(b.CreateTruncOrBitCast(c, vec(8, width / lane * 8)), c->getType());
        auto *amount = b.CreateNeg(shift);
        // LLVM shifts by the lane width are poison. Discard oversized
        // logical results and clamp arithmetic right shifts to the sign bit.
        auto *left = b.CreateSelect(b.CreateICmpULT(shift, num(a, lane)), b.CreateShl(a, shift), zero(a));
        auto *right = u ? b.CreateSelect(b.CreateICmpULT(amount, num(a, lane)), b.CreateLShr(a, amount), zero(a))
                        : b.CreateAShr(a, b.CreateBinaryIntrinsic(llvm::Intrinsic::umin, amount, num(a, lane - 1)));
        out = b.CreateSelect(b.CreateICmpSLT(shift, zero(a)), right, left);
        break;
      }
      case 16: out = u ? b.CreateSub(a, c) : b.CreateAdd(a, c); break;
      case 23: {  // ADDP
        if (u) return false;
        auto *even = pair(a, c, width / lane, 0);
        auto *odd = pair(a, c, width / lane, 1);
        out = b.CreateAdd(even, odd);
        break;
      }
      default: return false;
    }
    write(d, out);
    return true;
  }

  V *pair(V *a, V *c, unsigned lanes, unsigned parity) {
    llvm::SmallVector<int, 16> mask;
    for (unsigned i = 0; i < lanes; ++i) mask.push_back(2 * i + parity);
    return b.CreateShuffleVector(a, c, mask);
  }

  bool threeDifferent() {
    if (size == 3) return false;
    const unsigned op = bits(12, 4), lane = 8u << size;
    if (op == 4) {  // ADDHN / RADDHN
      auto *a = read(n, 2 * lane);
      auto *sum = b.CreateAdd(a, read(m, 2 * lane));
      if (u) sum = b.CreateAdd(sum, num(sum, 1ull << (lane - 1)));
      narrow(b.CreateTrunc(b.CreateLShr(sum, lane), vec(lane, 64)));
      return true;
    }
    auto *wide = vec(2 * lane, 128);
    auto *a = op == 1 ? read(n, 2 * lane) : extend(half(n, lane), wide);
    auto *c = extend(half(m, lane), wide);
    V *out;
    switch (op) {
      case 0: case 1: out = b.CreateAdd(a, c); break;  // ADDL / ADDW
      case 8: case 12:  // MLAL / MULL
        out = b.CreateMul(a, c);
        if (op == 8) out = b.CreateAdd(out, read(d, 2 * lane));
        break;
      default: return false;
    }
    write(d, out);
    return true;
  }

  bool shiftImmediate() {
    const unsigned imm = bits(16, 7), op = bits(11, 5);
    const unsigned lane = imm >= 64 ? 64 : imm >= 32 ? 32 : imm >= 16 ? 16 : 8;
    const unsigned right = 2 * lane - imm, left = imm - lane;
    if (op == 16 && !u && lane < 64) {  // SHRN
      narrow(b.CreateTrunc(b.CreateLShr(read(n, 2 * lane), right), vec(lane, 64)));
      return true;
    }
    if (op == 20 && lane < 64) {  // SSHLL / USHLL
      write(d, b.CreateShl(extend(half(n, lane), vec(2 * lane, 128)), left));
      return true;
    }
    if (lane == 64 && !q) return false;
    if (op == 31 && lane >= 32) {  // FCVTZS / FCVTZU with fractional bits
      auto *a = read(n, lane, width);
      write(d, convert(a, a->getType(), u, 3, right));
      return true;
    }
    auto *a = read(n, lane, width);
    V *out;
    if (op == 0 || op == 2) {  // SSHR / USHR / SSRA / USRA
      out = u ? (right == lane ? zero(a) : b.CreateLShr(a, right))
              : b.CreateAShr(a, right == lane ? lane - 1 : right);
      if (op == 2) out = b.CreateAdd(read(d, lane, width), out);
    } else if (op == 8 && u) {  // SRI
      out = read(d, lane, width);
      if (right != lane) {
        auto *keep = b.CreateAnd(out, num(a, ~((1ull << (lane - right)) - 1)));
        out = b.CreateOr(keep, b.CreateLShr(a, right));
      }
    } else if (op == 10) {  // SHL / SLI
      out = b.CreateShl(a, left);
      if (u) {
        auto *keep = b.CreateAnd(read(d, lane, width), num(a, (1ull << left) - 1));
        out = b.CreateOr(keep, out);
      }
    } else return false;
    write(d, out);
    return true;
  }

  T *shape(V *value, T *element) {
    auto *type = llvm::dyn_cast<llvm::FixedVectorType>(value->getType());
    return type ? llvm::FixedVectorType::get(element, type->getNumElements()) : element;
  }
  V *floating(V *raw) {
    auto *element = raw->getType()->getScalarSizeInBits() == 32 ? b.getFloatTy() : b.getDoubleTy();
    return b.CreateBitCast(raw, shape(raw, element));
  }

  // Avoid half-precision library calls on baseline x86-64. Exponent zero
  // represents an exact integer multiple of 2^-24, including signed zero.
  V *halfToSingle(V *raw) {
    auto *a = b.CreateZExt(raw, vec(32, 128));
    auto *sign = b.CreateShl(b.CreateAnd(a, num(a, 0x8000)), 16);
    auto *abs = b.CreateAnd(a, num(a, 0x7fff));
    auto *normal = b.CreateAdd(b.CreateShl(abs, 13), num(a, 112 << 23));
    auto *frac = b.CreateAnd(a, num(a, 1023));
    auto *f = b.CreateUIToFP(frac, shape(a, b.getFloatTy()));
    auto *sub = b.CreateBitCast(b.CreateFMul(f, llvm::ConstantFP::get(f->getType(), 0x1p-24)), a->getType());
    auto *special = b.CreateOr(b.CreateShl(frac, 13), num(a, 0x7f800000));
    special = b.CreateSelect(b.CreateICmpNE(frac, zero(a)), b.CreateOr(special, num(a, 0x400000)), special);
    auto *result = b.CreateSelect(b.CreateICmpULT(abs, num(a, 1024)), sub, normal);
    result = b.CreateSelect(b.CreateICmpUGE(abs, num(a, 0x7c00)), special, result);
    return b.CreateOr(sign, result);
  }

  V *singleToHalf(V *a) {
    auto *sign = b.CreateAnd(b.CreateLShr(a, 16), num(a, 0x8000));
    auto *abs = b.CreateAnd(a, num(a, 0x7fffffff));
    auto *exp = b.CreateLShr(abs, 23);
    auto *frac = b.CreateAnd(a, num(a, 0x7fffff));
    auto *small = b.CreateICmpULT(exp, num(a, 113));
    auto *sig = b.CreateSelect(small, b.CreateOr(frac, num(a, 0x800000)),
                               b.CreateSub(abs, num(a, 112 << 23)));
    auto *shift = b.CreateSelect(small, b.CreateSub(num(a, 126), exp), num(a, 13));
    // Round to nearest even by adding half a unit minus one plus the
    // retained low bit. Carries also handle both exponent transitions.
    auto *odd = b.CreateAnd(b.CreateLShr(sig, shift), num(a, 1));
    auto *bias = b.CreateShl(num(a, 1), b.CreateSub(shift, num(a, 1)));
    auto *rounded = b.CreateAdd(sig, b.CreateAdd(b.CreateSub(bias, num(a, 1)), odd));
    auto *result = b.CreateSelect(b.CreateICmpULT(exp, num(a, 102)), zero(a), b.CreateLShr(rounded, shift));
    result = b.CreateSelect(b.CreateICmpUGE(exp, num(a, 143)), num(a, 0x7c00), result);
    auto *nan = b.CreateOr(b.CreateLShr(frac, 13), num(a, 0x7e00));
    result = b.CreateSelect(b.CreateICmpUGT(abs, num(a, 0x7f800000)), nan, result);
    return b.CreateTrunc(b.CreateOr(sign, result), vec(16, 64));
  }

  // Round a binary32/64 magnitude without changing the host rounding mode
  // or importing libm functions into a deferred DLL. Modes follow FPRounding
  // (nearest-even, up, down, zero, nearest-away). X/I use default FPCR.
  V *roundBits(V *a, unsigned mode) {
    const unsigned lane = a->getType()->getScalarSizeInBits();
    const unsigned frac = lane == 32 ? 23 : 52, bias = lane == 32 ? 127 : 1023;
    const uint64_t high = 1ull << (lane - 1), one = uint64_t(bias) << frac;
    const uint64_t half = one - (1ull << frac), inf = (2ull * bias + 1) << frac;
    auto *sign = b.CreateAnd(a, num(a, high));
    auto *abs = b.CreateAnd(a, num(a, high - 1));
    auto *exp = b.CreateLShr(abs, frac);
    auto *shift = b.CreateSub(num(a, bias + frac), exp);
    auto *unit = b.CreateShl(num(a, 1), shift);
    auto *mask = b.CreateSub(unit, num(a, 1));
    auto *tail = b.CreateAnd(abs, mask);
    auto *whole = b.CreateSub(abs, tail);
    V *small = zero(a);
    if (mode == 1 || mode == 2) {
      auto *away = b.CreateICmpEQ(sign, num(a, mode == 1 ? 0 : high));
      auto *inc = b.CreateAnd(away, b.CreateICmpNE(tail, zero(a)));
      whole = b.CreateSelect(inc, b.CreateAdd(whole, unit), whole);
      small = b.CreateSelect(b.CreateAnd(away, b.CreateICmpNE(abs, zero(a))), num(a, one), zero(a));
    } else if (mode != 3) {
      auto *mid = b.CreateLShr(unit, 1);
      auto *inc = b.CreateICmpUGE(tail, mid);
      auto *up = b.CreateICmpUGE(abs, num(a, half));
      if (mode == 0) {
        auto *even = b.CreateICmpEQ(b.CreateAnd(abs, unit), zero(a));
        inc = b.CreateAnd(inc, b.CreateNot(b.CreateAnd(even, b.CreateICmpEQ(tail, mid))));
        up = b.CreateICmpUGT(abs, num(a, half));
      }
      whole = b.CreateSelect(inc, b.CreateAdd(whole, unit), whole);
      small = b.CreateSelect(up, num(a, one), zero(a));
    }
    // Oversized shifts above are confined to unselected lanes.
    auto *large = b.CreateSelect(b.CreateICmpUGT(abs, num(a, inf)),
                                 b.CreateOr(abs, num(a, 1ull << (frac - 1))), abs);
    auto *result = b.CreateSelect(b.CreateICmpUGE(exp, num(a, bias + frac)), large, whole);
    return b.CreateOr(sign, b.CreateSelect(b.CreateICmpULT(exp, num(a, bias)), small, result));
  }

  V *convert(V *raw, T *dest, bool uns, unsigned mode, unsigned scale = 0) {
    auto *f = floating(mode == 3 ? raw : roundBits(raw, mode));
    if (scale) f = b.CreateFMul(f, llvm::ConstantFP::get(f->getType(), double(1ull << (scale - 1)) * 2));
    // The saturating intrinsics define NaN -> 0 and both overflow bounds.
    return b.CreateIntrinsic(uns ? llvm::Intrinsic::fptoui_sat : llvm::Intrinsic::fptosi_sat,
                             {dest, f->getType()}, {f});
  }

  V *minmax(V *a, V *c, bool minimum, bool numeric) {
    const bool single = a->getType()->getScalarSizeInBits() == 32;
    auto *quiet = num(a, single ? 0x400000 : 0x8000000000000ull);
    auto *x = floating(a);
    auto *y = floating(c);
    auto *an = b.CreateFCmpUNO(x, x);
    auto *cn = b.CreateFCmpUNO(y, y);
    auto *before = minimum ? b.CreateFCmpOLT(x, y) : b.CreateFCmpOGT(x, y);
    auto *same = minimum ? b.CreateOr(a, c) : b.CreateAnd(a, c);  // opposite zeros
    auto *out = b.CreateSelect(b.CreateFCmpOEQ(x, y), same, b.CreateSelect(before, a, c));
    // A lone quiet NaN loses to a number for FMINNM and FMAXNM. Signalling
    // NaNs take precedence, then operand order determines the payload.
    if (numeric) {
      out = b.CreateSelect(cn, a, out);
      out = b.CreateSelect(an, b.CreateSelect(cn, a, c), out);
    } else {
      out = b.CreateSelect(cn, c, out);
      out = b.CreateSelect(an, a, out);
    }
    auto propagate = [&](V *value, V *nan) {
      auto *signalling = b.CreateAnd(nan, b.CreateICmpEQ(b.CreateAnd(value, quiet), zero(value)));
      out = b.CreateSelect(signalling, b.CreateOr(value, quiet), out);
    };
    propagate(c, cn);
    propagate(a, an);
    return out;
  }

  bool twoReg() {
    const unsigned op = bits(12, 5), lane = 8u << size;
    if (op == 5 && !u && !size) {  // CNT
      write(d, b.CreateUnaryIntrinsic(llvm::Intrinsic::ctpop, read(n, 8, width)));
    } else if (op == 11 && (q || size != 3)) {  // NEG / ABS, wrapping
      auto *a = read(n, lane, width);
      auto *neg = b.CreateNeg(a);
      write(d, u ? neg : b.CreateSelect(b.CreateICmpSLT(a, zero(a)), neg, a));
    } else if ((op == 18 || op == 20) && size < 3) {  // XTN / SQXTUN / SQXTN / UQXTN
      auto *a = read(n, lane * 2);
      if (op == 20 && u) {
        a = b.CreateBinaryIntrinsic(llvm::Intrinsic::umin, a, num(a, (1ull << lane) - 1));
      } else if (op == 20 || u) {
        const int64_t limit = 1ll << (lane - !u);
        a = b.CreateBinaryIntrinsic(llvm::Intrinsic::smax, a, num(a, u ? 0 : -limit));
        a = b.CreateBinaryIntrinsic(llvm::Intrinsic::smin, a, num(a, limit - 1));
      }
      narrow(b.CreateTrunc(a, vec(lane, 64)));
    } else if (op == 19 && u && size < 3) {  // SHLL
      write(d, b.CreateShl(extend(half(n, lane), vec(2 * lane, 128)), lane));
    } else if (op == 22 && !u && size < 2) {  // FCVTN
      if (!size) narrow(singleToHalf(read(n, 32)));
      else {
        auto *a = floating(read(n, 64));
        narrow(b.CreateFPTrunc(a, shape(a, b.getFloatTy())));
      }
    } else if (op == 23 && !u && size < 2) {  // FCVTL
      if (!size) write(d, halfToSingle(half(n, 16)));
      else {
        auto *a = floating(half(n, 32));
        write(d, b.CreateFPExt(a, shape(a, b.getDoubleTy())));
      }
    } else {
      if ((size & 1) && !q) return false;
      auto *a = read(n, (size & 1) ? 64 : 32, width);
      if (op == 24 || op == 25) {  // FRINT*
        constexpr int modes[] = {0, 2, 1, 3, 4, 0, -1, 0};
        const int mode = modes[(u << 2) | (size & 2) | (op & 1)];
        if (mode < 0) return false;
        write(d, roundBits(a, mode));
      } else if (op == 26 || op == 27 || (op == 28 && size < 2)) {
        const unsigned mode = op == 28 ? 4 : (op - 26) * 2 + (size >> 1);
        write(d, convert(a, a->getType(), u, mode));
      } else return false;
    }
    return true;
  }

  bool across() {
    if (size == 3 || (size == 2 && !q)) return false;
    const unsigned op = bits(12, 5), lane = 8u << size;
    auto *a = read(n, lane, width);
    if (op == 3) a = extend(a, vec(2 * lane, 2 * width));  // SADDLV / UADDLV
    else if (op != 27 || u) return false;  // ADDV
    write(d, b.CreateAddReduce(a));
    return true;
  }

  V *scalar(unsigned reg) {
    return b.CreateLoad(b.getIntNTy(size ? 64 : 32), v(reg));
  }

  bool fpToInt() {
    const bool wide = bits(31, 1), fixed = !bits(21, 1);
    const unsigned op = bits(16, 3), rounding = bits(19, 2);
    const unsigned scale = fixed ? 64 - bits(10, 6) : 0;
    if (size > 1 || (!wide && scale > 32)) return false;
    if (fixed && (op > 1 || rounding != 3)) return false;
    if (op > 1 && !((op == 4 || op == 5) && rounding == 0)) return false;
    auto *type = b.getIntNTy(wide ? 64 : 32);
    writeX(convert(scalar(n), type, op & 1, op >= 4 ? 4 : rounding, scale), wide);
    return true;
  }

  bool fpRound() {
    constexpr int modes[] = {0, 1, 2, 3, 4, -1, 0, 0};
    const int mode = modes[bits(15, 3)];
    if (size > 1 || bits(18, 3) != 1 || mode < 0) return false;
    write(d, roundBits(scalar(n), mode));
    return true;
  }

  bool fpCompare() {
    if (size > 1) return false;
    const unsigned cond = bits(12, 4);
    auto flag = [&](unsigned i) {
      auto *f = b.CreateLoad(b.getInt8Ty(), at(0x471 + 2 * i));
      return b.CreateIsNotNull(f);
    };
    V *take;
    switch (cond >> 1) {
      case 0: take = flag(1); break;
      case 1: take = flag(2); break;
      case 2: take = flag(0); break;
      case 3: take = flag(3); break;
      case 4: take = b.CreateAnd(flag(2), b.CreateNot(flag(1))); break;
      case 5: case 6:
        take = b.CreateICmpEQ(flag(0), flag(3));
        if (cond >= 12) take = b.CreateAnd(take, b.CreateNot(flag(1)));
        break;
      default: take = b.getTrue();
    }
    if ((cond & 1) && cond != 15) take = b.CreateNot(take);
    auto *a = floating(scalar(n));
    auto *c = floating(scalar(m));
    // FCCMP/FCCMPE produce 1000, 0110, 0010, 0011 for LT, EQ, GT, unordered.
    auto *less = b.CreateFCmpOLT(a, c);
    V *flags[] = {less, b.CreateFCmpOEQ(a, c), b.CreateNot(less), b.CreateFCmpUNO(a, c)};
    for (unsigned i = 0; i < 4; ++i) {
      auto *bit = b.CreateSelect(take, flags[i], b.getInt1(bits(3 - i, 1)));
      b.CreateStore(b.CreateZExt(bit, b.getInt8Ty()), at(0x471 + 2 * i));
    }
    return true;
  }

  // MRS/MSR NZCV. The architectural register exposes bits 31..28, while
  // lifted conditional instructions access four independent flag bytes.
  bool nzcv() {
    const bool readFlags = bits(21, 1);
    V *value = b.getInt64(0);
    if (!readFlags && d != 31) value = b.CreateLoad(b.getInt64Ty(), x(d));
    for (unsigned i = 0; i < 4; ++i) {
      auto *addr = at(0x471 + 2 * i);
      if (readFlags) {
        auto *set = b.CreateIsNotNull(b.CreateLoad(b.getInt8Ty(), addr));
        value = b.CreateOr(value, b.CreateShl(b.CreateZExt(set, b.getInt64Ty()), 31 - i));
      } else {
        auto *bit = b.CreateTrunc(b.CreateLShr(value, 31 - i), b.getInt1Ty());
        b.CreateStore(b.CreateZExt(bit, b.getInt8Ty()), addr);
      }
    }
    if (readFlags) writeX(value, true);
    return true;
  }

  // Use the same memory token and intrinsics as the ordinary decoder.
  // This keeps stores visible to the exclusive monitor and poll pass.
  llvm::Function *reader(unsigned index) {
    llvm::Function *loads[] = {mem.read_memory_8, mem.read_memory_16, mem.read_memory_32, mem.read_memory_64};
    return loads[index];
  }
  bool unscaled() {
    const unsigned index = bits(30, 2);
    if (size < 2 || index == 3 || (index == 2 && size == 3)) return false;
    const int offset = int(bits(12, 9) ^ 256) - 256;
    auto *base = b.CreateLoad(b.getInt64Ty(), x(n));
    auto *addr = b.CreateAdd(base, b.getInt64(offset));
    auto *token = remill::LoadMemoryPointer(b, mem);
    writeX(b.CreateCall(reader(index), {token, addr}), size == 2);
    return true;
  }

  bool structures() {
    const bool load = bits(22, 1), post = bits(23, 1);
    const unsigned index = bits(10, 2), lane = 8u << index;
    unsigned count = 1, fields = 1;
    switch (bits(12, 4)) {
      case 0: fields = 4; break;
      case 2: count = 4; break;
      case 4: fields = 3; break;
      case 6: count = 3; break;
      case 7: break;
      case 8: fields = 2; break;
      case 10: count = 2; break;
      default: return false;
    }
    if ((!q && index == 3 && fields != 1) || (!post && m)) return false;
    llvm::Function *stores[] = {mem.write_memory_8, mem.write_memory_16, mem.write_memory_32, mem.write_memory_64};
    auto *base = b.CreateLoad(b.getInt64Ty(), x(n));
    auto *token = remill::LoadMemoryPointer(b, mem);
    V *regs[4];
    for (unsigned i = 0; i < count * fields; ++i)
      regs[i] = load ? llvm::PoisonValue::get(vec(lane, width)) : read((d + i) % 32, lane, width);
    unsigned offset = 0;
    for (unsigned r = 0; r < count; ++r)
      for (unsigned i = 0; i < width / lane; ++i)
        for (unsigned f = 0; f < fields; ++f) {
          auto *addr = b.CreateAdd(base, b.getInt64(offset));
          auto &reg = regs[r + f];
          if (load) {
            auto *element = b.CreateCall(reader(index), {token, addr});
            reg = b.CreateInsertElement(reg, element, i);
          } else {
            auto *element = b.CreateExtractElement(reg, i);
            token = b.CreateCall(stores[index], {token, addr, element});
          }
          offset += lane / 8;
        }
    if (load) {
      for (unsigned i = 0; i < count * fields; ++i) write((d + i) % 32, regs[i]);
    } else b.CreateStore(token, remill::LoadMemoryPointerRef(b.GetInsertBlock()));
    if (post) {
      V *delta = b.getInt64(offset);
      if (m != 31) delta = b.CreateLoad(b.getInt64Ty(), x(m));
      b.CreateStore(b.CreateAdd(base, delta), x(n));
    }
    return true;
  }

 public:
  AArch64IR(B &ir, V *state, const remill::IntrinsicTable &mem, uint32_t word)
      : b(ir), state(state), mem(mem), w(word), q(bits(30, 1)), u(bits(29, 1)),
        size(bits(22, 2)), m(bits(16, 5)), n(bits(5, 5)), d(bits(0, 5)), width(q ? 128 : 64) {}

  bool emit() {
    if ((w & 0xffdfffe0u) == 0xd51b4200u) return nzcv();
    if ((w & 0x9ff80c00u) == 0x0f000400u) return modifiedImmediate();
    if ((w & 0x9f800400u) == 0x0f000400u && bits(19, 4)) return shiftImmediate();
    if ((w & 0x9f200400u) == 0x0e200400u) return threeSame();
    if ((w & 0x9f3e0c00u) == 0x0e200800u) return twoReg();
    if ((w & 0x9f3e0c00u) == 0x0e300800u) return across();
    if ((w & 0x9f200c00u) == 0x0e200000u) return threeDifferent();
    if ((w & 0xfffffc00u) == 0x5ef1b800u) {  // ADDP Dd, Vn.2D
      write(d, b.CreateAddReduce(read(n, 64)));
      return true;
    }
    if ((w & 0xbf200000u) == 0x0c000000u) return structures();
    if ((w & 0x7f20fc00u) == 0x1e200000u || (w & 0x7f200000u) == 0x1e000000u) return fpToInt();
    if ((w & 0xff207c00u) == 0x1e204000u) return fpRound();
    if ((w & 0xff200c00u) == 0x1e200400u) return fpCompare();
    if ((w & 0xff200c00u) == 0x1e200800u && size < 2 && bits(14, 2) == 1) {
      auto *a = scalar(n);
      auto *c = scalar(m);
      write(d, minmax(a, c, bits(12, 1), bits(13, 1)));
      return true;
    }
    if ((w & 0x3f200c00u) == 0x38000000u) return unscaled();
    return false;
  }
};

}  // namespace reincomp
