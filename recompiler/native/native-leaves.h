// Recover a native signature from the actual State accesses of a small
// straight-line leaf. Keep the public entry as an ABI adapter. Once inlined
// into a caller, its loads and stores can be forwarded across the original
// call boundary. There are no polls, hooks or other calls inside the body.
#pragma once
#include "registers.h"
#include <llvm/IR/IRBuilder.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <llvm/Transforms/Utils/ValueMapper.h>

namespace native_leaves {

struct Field {
  llvm::Value *value;
  unsigned offset;
  llvm::Align alignment;
};

struct Signature {
  llvm::SmallVector<Field, 8> inputs, outputs;
  llvm::SmallVector<llvm::Instruction *, 32> body;
  bool usesPC = false;
  bool normalReturn = false;
};

// Inlined hooks and safepoints split a fast path from a path that can
// inspect State. LLVM cannot delete a register store if even one successor
// observes it. Delay it until that successor if the other edge overwrites
// every byte. Never move writes past a call, an unknown alias, a volatile
// access or a synchronization point.
inline unsigned deferWritebacks(llvm::Function &function) {
  using namespace llvm;
  if (!registers::stateIsPlain(function)) return 0;
  const auto &layout = function.getParent()->getDataLayout();
  struct Access { int64_t at; uint64_t size; };
  auto access = [&](Instruction &inst, Access &range) {
    range = {};
    auto *load = dyn_cast<LoadInst>(&inst);
    auto *store = dyn_cast<StoreInst>(&inst);
    if (!load && !store) return !isa<CallBase>(inst) && !inst.mayHaveSideEffects() && !inst.mayReadFromMemory();
    if (!(load ? load->isSimple() : store->isSimple())) return false;
    Value *ptr = load ? load->getPointerOperand() : store->getPointerOperand();
    if (ptr->getType()->getPointerAddressSpace()) return false;
    const auto kind = registers::memoryOf(function, ptr, range.at);
    if (kind == registers::Memory::Private) return true;
    if (kind != registers::Memory::State || range.at < 0 || range.at >= registers::kStateBytes) return false;
    auto size = layout.getTypeStoreSize(load ? load->getType() : store->getValueOperand()->getType());
    if (size.isScalable()) return false;
    range.size = size.getFixedValue();
    return range.at + range.size <= registers::kStateBytes;
  };
  auto overwritten = [&](BasicBlock *block, const Access &reg) {
    unsigned budget = 48;
    for (auto &inst : *block) {
      Access other;
      if (!budget-- || !access(inst, other)) return false;
      if (!other.size || other.at >= reg.at + reg.size || reg.at >= other.at + other.size) continue;
      return isa<StoreInst>(inst) && other.at <= reg.at && other.at + other.size >= reg.at + reg.size;
    }
    return false;
  };
  SmallPtrSet<StoreInst *, 16> moved;
  for (auto &block : function) {
    auto *branch = dyn_cast<BranchInst>(block.getTerminator());
    if (!branch || !branch->isConditional()) continue;
    auto *a = branch->getSuccessor(0), *b = branch->getSuccessor(1);
    if (a == b || a == &block || b == &block || !a->getSinglePredecessor() || !b->getSinglePredecessor()) continue;
    registers::Bytes seen;
    unsigned budget = 48;
    for (auto *at = branch->getPrevNode(); at && budget--; ) {
      Access reg;
      auto &inst = *at;
      at = at->getPrevNode();
      if (!access(inst, reg)) break;
      if (!reg.size) continue;
      bool untouched = true;
      for (unsigned byte = reg.at; byte < reg.at + reg.size; ++byte) {
        untouched &= !seen[byte];
        seen.set(byte);
      }
      auto *store = dyn_cast<StoreInst>(&inst);
      if (!untouched || !store || moved.contains(store)) continue;
      BasicBlock *use = overwritten(a, reg) ? b : overwritten(b, reg) ? a : nullptr;
      if (!use) continue;
      moved.insert(store);
      store->moveBefore(&*use->getFirstInsertionPt());
    }
  }
  return moved.size();
}

// The lifter can access one register at several widths. Let SROA and
// EarlyCSE forward what they can, then decline any remaining read of a
// byte already written. This keeps input loads independent of writeback.
inline bool analyze(llvm::Function &function, Signature &abi) {
  using namespace llvm;
  if (function.size() != 1 || function.getInstructionCount() > 96) return false;
  auto &block = function.getEntryBlock();
  auto *ret = dyn_cast<ReturnInst>(block.getTerminator());
  if (!ret || ret->getReturnValue() != function.getArg(2) || !function.getArg(2)->hasOneUse()) return false;
  const auto &layout = function.getParent()->getDataLayout();
  SmallPtrSet<Value *, 32> addresses{function.getArg(0)};
  registers::Bytes written;
  abi.usesPC = !function.getArg(1)->use_empty();
  for (auto &inst : block) {
    if (&inst == ret) break;
    if (auto *gep = dyn_cast<GetElementPtrInst>(&inst); gep && addresses.contains(gep->getPointerOperand())) {
      if (!gep->hasAllConstantIndices()) return false;
      addresses.insert(gep);
      continue;
    }
    auto *load = dyn_cast<LoadInst>(&inst);
    auto *store = dyn_cast<StoreInst>(&inst);
    if (store && addresses.contains(store->getValueOperand())) return false;
    if (load || store) {
      auto *ptr = load ? load->getPointerOperand() : store->getPointerOperand();
      if (addresses.contains(ptr)) {
        if (!(load ? load->isSimple() : store->isSimple())) return false;
        int64_t at = 0;
        if (registers::memoryOf(function, ptr, at) != registers::Memory::State ||
            at < 0 || at >= registers::kStateBytes) return false;
        auto *value = load ? static_cast<Value *>(load) : store->getValueOperand();
        auto *type = value->getType();
        if (!(type->isIntOrIntVectorTy() || type->isFPOrFPVectorTy()) || isa<ScalableVectorType>(type))
          return false;
        const auto n = layout.getTypeStoreSize(type).getFixedValue();
        if (!n || n > 16 || at + n > registers::kStateBytes) return false;
        for (unsigned i = at; i < at + n; ++i) {
          if (load && written[i]) return false;
          if (store) written.set(i);
        }
        if (load) abi.inputs.push_back({load, unsigned(at), load->getAlign()});
        else abi.outputs.push_back({value, unsigned(at), store->getAlign()});
        continue;
      }
      // The guest address space and the private State never alias.
      int64_t offset;
      if (registers::memoryOf(function, ptr, offset) != registers::Memory::Guest) return false;
    }
    for (auto &op : inst.operands()) if (addresses.contains(op.get())) return false;
    if (auto *call = dyn_cast<CallBase>(&inst)) {
      auto *callee = call->getCalledFunction();
      if (!callee || !callee->isIntrinsic() || call->mayHaveSideEffects() || call->isConvergent()) return false;
    } else if (!load && !store && (inst.mayHaveSideEffects() || isa<AllocaInst, PHINode>(inst))) {
      return false;
    }
    abi.body.push_back(&inst);
  }
  // A predicted call can omit its frame only for a normal RET through the
  // original link register, with the original stack pointer.
  constexpr unsigned lr = registers::kX0 + 30 * 16, sp = lr + 16, pc = sp + 16;
  for (const auto &out : abi.outputs) {
    const auto end = out.offset + layout.getTypeStoreSize(out.value->getType()).getFixedValue();
    if ((out.offset < sp + 8 && end > sp) || (out.offset < lr + 8 && end > lr)) return false;
    if (out.offset < pc + 8 && end > pc) {
      abi.normalReturn = out.offset == pc && out.value->getType()->isIntegerTy(64) &&
          any_of(abi.inputs, [&](const Field &in) { return in.offset == lr && in.value == out.value; });
    }
  }
  return abi.inputs.size() <= 8 && abi.outputs.size() <= 6 && abi.body.size() <= 48;
}

// Move only the arithmetic and guest-memory instructions. Passing through
// x30 to PC or storing a constant does not need a native return register.
inline void lower(llvm::Function &entry, llvm::Function &source, const Signature &abi) {
  using namespace llvm;
  SmallVector<Type *, 8> parameters, results;
  SmallVector<Value *, 4> computed;
  if (abi.usesPC) parameters.push_back(entry.getArg(1)->getType());
  for (const auto &field : abi.inputs) parameters.push_back(field.value->getType());
  for (const auto &field : abi.outputs) {
    if (!is_contained(abi.body, field.value) || is_contained(computed, field.value)) continue;
    results.push_back(field.value->getType());
    computed.push_back(field.value);
  }
  auto &context = entry.getContext();
  Type *result = Type::getVoidTy(context);
  if (results.size() == 1) result = results.front();
  else if (!results.empty()) result = StructType::get(context, results);
  auto *native = Function::Create(FunctionType::get(result, parameters, false),
                                  GlobalValue::InternalLinkage, "native_" + entry.getName(), entry.getParent());
  native->setCallingConv(CallingConv::Fast);
  native->addFnAttr(Attribute::AlwaysInline);
  auto *block = BasicBlock::Create(context, "body", native);
  IRBuilder<> builder(block);
  ValueToValueMapTy mapping;
  unsigned index = 0;
  if (abi.usesPC) mapping[source.getArg(1)] = native->getArg(index++);
  for (const auto &field : abi.inputs) mapping[field.value] = native->getArg(index++);
  for (auto *inst : abi.body) {
    auto *copy = inst->clone();
    RemapInstruction(copy, mapping, RF_NoModuleLevelChanges);
    builder.Insert(copy);
    mapping[inst] = copy;
  }
  if (computed.empty()) builder.CreateRetVoid();
  else if (computed.size() == 1) builder.CreateRet(mapping[computed.front()]);
  else {
    Value *aggregate = PoisonValue::get(result);
    for (unsigned i = 0; i < computed.size(); ++i)
      aggregate = builder.CreateInsertValue(aggregate, mapping[computed[i]], i);
    builder.CreateRet(aggregate);
  }

  entry.deleteBody();
  entry.addFnAttr(Attribute::AlwaysInline);
  builder.SetInsertPoint(BasicBlock::Create(context, "adapter", &entry));
  auto address = [&](unsigned offset) {
    return builder.CreateConstGEP1_64(builder.getInt8Ty(), entry.getArg(0), offset);
  };
  SmallVector<Value *, 8> args;
  if (abi.usesPC) {
    args.push_back(entry.getArg(1));
    mapping[source.getArg(1)] = args.back();
  }
  for (const auto &field : abi.inputs) {
    auto *read = builder.CreateAlignedLoad(field.value->getType(), address(field.offset), field.alignment);
    args.push_back(read);
    mapping[field.value] = read;
  }
  auto *call = builder.CreateCall(native, args);
  call->setCallingConv(CallingConv::Fast);
  for (unsigned i = 0; i < computed.size(); ++i)
    mapping[computed[i]] = computed.size() == 1 ? call : builder.CreateExtractValue(call, i);
  for (const auto &field : abi.outputs) {
    Value *value = field.value;
    if (!isa<Constant>(value)) value = mapping.lookup(value);
    builder.CreateAlignedStore(value, address(field.offset), field.alignment);
  }
  builder.CreateRet(entry.getArg(2));
}

// Work on a disposable copy. A rejected leaf keeps its exact original IR.
inline bool convert(llvm::Function &entry, llvm::FunctionAnalysisManager &analyses, bool &normal) {
  using namespace llvm;
  if (entry.getInstructionCount() > 768 || entry.isInterposable() || entry.hasFnAttribute(Attribute::NoInline))
    return false;
  ValueToValueMapTy copies;
  auto *copy = CloneFunction(&entry, copies);
  SmallVector<CallInst *, 16> helpers;
  for (auto &block : *copy) for (auto &inst : block) {
    auto *call = dyn_cast<CallInst>(&inst);
    if (call && call->getCalledFunction() && call->getCalledFunction()->hasFnAttribute(Attribute::AlwaysInline))
      helpers.push_back(call);
  }
  for (auto *call : helpers) {
    InlineFunctionInfo info;
    InlineFunction(*call, info);
  }
  FunctionPassManager simplify;
  simplify.addPass(SROAPass(SROAOptions::ModifyCFG));
  simplify.addPass(EarlyCSEPass(true));
  simplify.addPass(InstCombinePass());
  simplify.addPass(SimplifyCFGPass());
  simplify.run(*copy, analyses);
  Signature abi;
  const bool ok = analyze(*copy, abi);
  if (ok) {
    lower(entry, *copy, abi);
    normal = abi.normalReturn;
  }
  analyses.clear(*copy, copy->getName());
  copy->eraseFromParent();
  return ok;
}

} // namespace native_leaves
