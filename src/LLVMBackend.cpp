#include "LLVMBackend.hpp"

#include <memory>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>

namespace {

constexpr char targetTriple[] = "x86_64-pc-linux-gnu";

struct ModuleState {
    std::unique_ptr<llvm::LLVMContext> context;
    std::unique_ptr<llvm::Module> module;
};

llvm::Type* llvmType(llvm::LLVMContext& context, Type type) {
    switch (type) {
        case Type::Int: return llvm::Type::getInt32Ty(context);
        case Type::Float: return llvm::Type::getDoubleTy(context);
        case Type::Bool: return llvm::Type::getInt1Ty(context);
        case Type::Void: return llvm::Type::getVoidTy(context);
        case Type::Unknown: break;
    }
    throw std::runtime_error("LLVM backend error: cannot lower unknown type");
}

llvm::Value* requireValue(
    const std::unordered_map<std::string, llvm::Value*>& values,
    const std::string& name
) {
    const auto value = values.find(name);
    if (value == values.end()) {
        throw std::runtime_error(
            "LLVM backend error: unknown IR value '" + name + "'"
        );
    }
    return value->second;
}

llvm::AllocaInst* requireStorage(
    const std::unordered_map<std::string, llvm::AllocaInst*>& storage,
    const std::string& name
) {
    const auto address = storage.find(name);
    if (address == storage.end()) {
        throw std::runtime_error(
            "LLVM backend error: unknown local or parameter '" + name + "'"
        );
    }
    return address->second;
}

llvm::Value* requireType(
    llvm::Value* value,
    llvm::Type* expected,
    const std::string& role
) {
    if (value->getType() != expected) {
        throw std::runtime_error(
            "LLVM backend error: " + role + " has an incompatible type"
        );
    }
    return value;
}

void validateInstructionShape(const IRInstruction& instruction) {
    const auto requireCount = [&](std::size_t expected) {
        if (instruction.args.size() != expected) {
            throw std::runtime_error(
                "LLVM backend error: instruction '" +
                std::string(toString(instruction.op)) + "' expects " +
                std::to_string(expected) + " argument(s), got " +
                std::to_string(instruction.args.size())
            );
        }
    };
    const auto requireDestination = [&] {
        if (instruction.dst.empty()) {
            throw std::runtime_error(
                "LLVM backend error: instruction '" +
                std::string(toString(instruction.op)) +
                "' requires a destination"
            );
        }
    };

    switch (instruction.op) {
        case IROp::ConstInt:
        case IROp::ConstBool:
        case IROp::ConstFloat:
            requireDestination();
            requireCount(0);
            return;
        case IROp::Load:
            requireDestination();
            requireCount(1);
            return;
        case IROp::Store:
            requireCount(2);
            return;
        case IROp::Add:
        case IROp::Subtract:
        case IROp::Multiply:
        case IROp::Divide:
        case IROp::Less:
        case IROp::LessEqual:
        case IROp::Greater:
        case IROp::GreaterEqual:
        case IROp::Equal:
        case IROp::NotEqual:
        case IROp::Xor:
            requireDestination();
            requireCount(2);
            return;
        case IROp::Negate:
        case IROp::Not:
            requireDestination();
            requireCount(1);
            return;
        case IROp::Call:
            if (instruction.callee.empty()) {
                throw std::runtime_error("LLVM backend error: call requires a callee");
            }
            if (instruction.type == Type::Void) {
                if (!instruction.dst.empty()) {
                    throw std::runtime_error("LLVM backend error: void call cannot define a result");
                }
            } else {
                requireDestination();
            }
            return;
        case IROp::Jump:
            requireCount(0);
            if (instruction.target.empty()) {
                throw std::runtime_error("LLVM backend error: jump requires a target");
            }
            return;
        case IROp::Branch:
            requireCount(1);
            if (instruction.trueTarget.empty() || instruction.falseTarget.empty()) {
                throw std::runtime_error("LLVM backend error: branch requires two targets");
            }
            return;
        case IROp::Return:
            if (instruction.args.size() > 1) {
                throw std::runtime_error("LLVM backend error: return expects zero or one argument");
            }
            return;
    }
    throw std::runtime_error("LLVM backend error: unknown IR operation");
}

ModuleState buildModule(const IRProgram& program) {
    ModuleState state{
        std::make_unique<llvm::LLVMContext>(),
        nullptr
    };
    auto& context = *state.context;
    state.module = std::make_unique<llvm::Module>("creo", context);
    state.module->setTargetTriple(llvm::Triple(targetTriple));

    std::unordered_map<std::string, llvm::Function*> functions;
    bool hasMain = false;
    for (const IRFunction& function : program.functions) {
        if (functions.contains(function.name) || function.name == "out") {
            throw std::runtime_error(
                "LLVM backend error: duplicate or reserved function '" +
                function.name + "'"
            );
        }
        if (function.returnType == Type::Unknown) {
            throw std::runtime_error(
                "LLVM backend error: function '" + function.name +
                "' has an unknown return type"
            );
        }
        if (function.name == "main") {
            hasMain = true;
            if (function.returnType != Type::Int || !function.parameters.empty()) {
                throw std::runtime_error(
                    "LLVM backend error: main must have signature int main()"
                );
            }
        }
        std::vector<llvm::Type*> parameterTypes;
        parameterTypes.reserve(function.parameters.size());
        for (const IRParameter& parameter : function.parameters) {
            if (parameter.type == Type::Void || parameter.type == Type::Unknown) {
                throw std::runtime_error(
                    "LLVM backend error: parameter '" + parameter.name +
                    "' has an invalid type"
                );
            }
            parameterTypes.push_back(llvmType(context, parameter.type));
        }
        llvm::FunctionType* signature = llvm::FunctionType::get(
            llvmType(context, function.returnType),
            parameterTypes,
            false
        );
        auto* llvmFunction = llvm::Function::Create(
            signature,
            llvm::Function::ExternalLinkage,
            function.name,
            state.module.get()
        );
        functions.emplace(function.name, llvmFunction);
    }
    if (!hasMain) {
        throw std::runtime_error("LLVM backend error: IR program has no main function");
    }

    auto* outType = llvm::FunctionType::get(
        llvm::Type::getVoidTy(context),
        {llvm::Type::getInt32Ty(context)},
        false
    );
    auto* outFunction = llvm::Function::Create(
        outType,
        llvm::Function::ExternalLinkage,
        "out",
        state.module.get()
    );
    functions.emplace("out", outFunction);

    auto* printfType = llvm::FunctionType::get(
        llvm::Type::getInt32Ty(context),
        {llvm::PointerType::getUnqual(context)},
        true
    );
    auto* printfFunction = llvm::Function::Create(
        printfType,
        llvm::Function::ExternalLinkage,
        "printf",
        state.module.get()
    );
    {
        auto* entry = llvm::BasicBlock::Create(context, "entry", outFunction);
        llvm::IRBuilder<> builder(entry);
        llvm::GlobalVariable* formatString = builder.CreateGlobalString(
            "%d\n",
            ".creo_out_format"
        );
        llvm::Value* format = builder.CreateInBoundsGEP(
            formatString->getValueType(),
            formatString,
            {builder.getInt32(0), builder.getInt32(0)},
            "format"
        );
        llvm::Value* value = outFunction->getArg(0);
        builder.CreateCall(printfType, printfFunction, {format, value});
        builder.CreateRetVoid();
    }

    for (const IRFunction& function : program.functions) {
        llvm::Function* llvmFunction = functions.at(function.name);
        std::unordered_map<std::string, llvm::AllocaInst*> storage;
        std::unordered_map<std::string, llvm::Value*> values;
        std::unordered_map<std::string, llvm::BasicBlock*> blocks;

        for (const IRBlock& block : function.blocks) {
            if (blocks.contains(block.name)) {
                throw std::runtime_error(
                    "LLVM backend error: duplicate block '" + block.name + "'"
                );
            }
            blocks.emplace(
                block.name,
                llvm::BasicBlock::Create(context, block.name, llvmFunction)
            );
        }
        if (function.blocks.empty()) {
            throw std::runtime_error(
                "LLVM backend error: function '" + function.name + "' has no blocks"
            );
        }

        llvm::IRBuilder<> prologue(blocks.at(function.blocks.front().name));
        for (const IRLocal& local : function.locals) {
            if (local.type == Type::Void || local.type == Type::Unknown) {
                throw std::runtime_error(
                    "LLVM backend error: local '" + local.name +
                    "' has an invalid type"
                );
            }
            if (storage.contains(local.name)) {
                throw std::runtime_error(
                    "LLVM backend error: duplicate storage name '" + local.name + "'"
                );
            }
            storage.emplace(
                local.name,
                prologue.CreateAlloca(llvmType(context, local.type), nullptr, local.name)
            );
        }
        auto argument = llvmFunction->arg_begin();
        for (const IRParameter& parameter : function.parameters) {
            if (storage.contains(parameter.name)) {
                throw std::runtime_error(
                    "LLVM backend error: duplicate storage name '" + parameter.name + "'"
                );
            }
            auto* address = prologue.CreateAlloca(
                llvmType(context, parameter.type),
                nullptr,
                parameter.name
            );
            argument->setName(parameter.name);
            storage.emplace(parameter.name, address);
            prologue.CreateStore(&*argument, address);
            ++argument;
        }

        for (const IRBlock& block : function.blocks) {
            llvm::IRBuilder<> builder(blocks.at(block.name));
            for (const IRInstruction& instruction : block.instructions) {
                validateInstructionShape(instruction);
                switch (instruction.op) {
                    case IROp::ConstInt:
                        if (instruction.type != Type::Int) {
                            throw std::runtime_error("LLVM backend error: integer constant has a non-integer type");
                        }
                        values[instruction.dst] = llvm::ConstantInt::get(
                            llvm::Type::getInt32Ty(context),
                            static_cast<std::uint32_t>(instruction.intValue),
                            true
                        );
                        break;
                    case IROp::ConstFloat:
                        if (instruction.type != Type::Float) {
                            throw std::runtime_error("LLVM backend error: floating constant has a non-float type");
                        }
                        values[instruction.dst] = llvm::ConstantFP::get(
                            llvm::Type::getDoubleTy(context), instruction.floatValue);
                        break;
                    case IROp::ConstBool:
                        if (instruction.type != Type::Bool) {
                            throw std::runtime_error("LLVM backend error: boolean constant has a non-boolean type");
                        }
                        values[instruction.dst] = llvm::ConstantInt::get(
                            llvm::Type::getInt1Ty(context),
                            instruction.boolValue ? 1 : 0
                        );
                        break;
                    case IROp::Load: {
                        auto* address = requireStorage(storage, instruction.args.at(0));
                        if (address->getAllocatedType() != llvmType(context, instruction.type)) {
                            throw std::runtime_error("LLVM backend error: load type does not match storage type");
                        }
                        values[instruction.dst] = builder.CreateLoad(
                            address->getAllocatedType(),
                            address,
                            instruction.dst
                        );
                        break;
                    }
                    case IROp::Store:
                    {
                        llvm::AllocaInst* address = requireStorage(storage, instruction.args.at(1));
                        llvm::Value* value = requireType(
                            requireValue(values, instruction.args.at(0)),
                            address->getAllocatedType(),
                            "stored value"
                        );
                        builder.CreateStore(value, address);
                        break;
                    }
                    case IROp::Add:
                    case IROp::Subtract:
                    case IROp::Multiply:
                    case IROp::Divide: {
                        llvm::Value* lhs = requireValue(values, instruction.args.at(0));
                        llvm::Value* rhs = requireValue(values, instruction.args.at(1));
                        if (instruction.type != Type::Int && instruction.type != Type::Float)
                            throw std::runtime_error("LLVM backend error: arithmetic operand or result types are invalid");
                        lhs = requireType(lhs, llvmType(context, instruction.type), "arithmetic operand");
                        rhs = requireType(rhs, llvmType(context, instruction.type), "arithmetic operand");
                        llvm::Value* result = nullptr;
                        if (instruction.type == Type::Float) {
                            if (instruction.op == IROp::Add) result = builder.CreateFAdd(lhs, rhs, instruction.dst);
                            else if (instruction.op == IROp::Subtract) result = builder.CreateFSub(lhs, rhs, instruction.dst);
                            else if (instruction.op == IROp::Multiply) result = builder.CreateFMul(lhs, rhs, instruction.dst);
                            else result = builder.CreateFDiv(lhs, rhs, instruction.dst);
                        } else if (instruction.op == IROp::Add) {
                            result = builder.CreateAdd(lhs, rhs, instruction.dst);
                        } else if (instruction.op == IROp::Subtract) {
                            result = builder.CreateSub(lhs, rhs, instruction.dst);
                        } else if (instruction.op == IROp::Multiply) {
                            result = builder.CreateMul(lhs, rhs, instruction.dst);
                        } else {
                            result = builder.CreateSDiv(lhs, rhs, instruction.dst);
                        }
                        values[instruction.dst] = result;
                        break;
                    }
                    case IROp::Less:
                    case IROp::LessEqual:
                    case IROp::Greater:
                    case IROp::GreaterEqual:
                    case IROp::Equal:
                    case IROp::NotEqual: {
                        llvm::Value* lhs = requireValue(values, instruction.args.at(0));
                        llvm::Value* rhs = requireValue(values, instruction.args.at(1));
                        if (lhs->getType() != rhs->getType() ||
                            (!lhs->getType()->isIntegerTy() && !lhs->getType()->isDoubleTy()) ||
                            instruction.type != Type::Bool) {
                            throw std::runtime_error("LLVM backend error: comparison operand or result types are invalid");
                        }
                        llvm::CmpInst::Predicate predicate = llvm::CmpInst::ICMP_EQ;
                        switch (instruction.op) {
                            case IROp::Less: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_OLT : llvm::CmpInst::ICMP_SLT; break;
                            case IROp::LessEqual: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_OLE : llvm::CmpInst::ICMP_SLE; break;
                            case IROp::Greater: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_OGT : llvm::CmpInst::ICMP_SGT; break;
                            case IROp::GreaterEqual: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_OGE : llvm::CmpInst::ICMP_SGE; break;
                            case IROp::Equal: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_OEQ : llvm::CmpInst::ICMP_EQ; break;
                            case IROp::NotEqual: predicate = lhs->getType()->isDoubleTy() ? llvm::CmpInst::FCMP_UNE : llvm::CmpInst::ICMP_NE; break;
                            default: break;
                        }
                        values[instruction.dst] = lhs->getType()->isDoubleTy()
                            ? static_cast<llvm::Value*>(builder.CreateFCmp(predicate, lhs, rhs, instruction.dst))
                            : static_cast<llvm::Value*>(builder.CreateICmp(predicate, lhs, rhs, instruction.dst));
                        break;
                    }
                    case IROp::Negate:
                        if (instruction.type != Type::Int && instruction.type != Type::Float) {
                            throw std::runtime_error("LLVM backend error: negation requires numeric type");
                        }
                        values[instruction.dst] = instruction.type == Type::Float
                            ? static_cast<llvm::Value*>(builder.CreateFNeg(requireType(requireValue(values, instruction.args.at(0)), llvm::Type::getDoubleTy(context), "negation operand"), instruction.dst))
                            : static_cast<llvm::Value*>(builder.CreateNeg(requireType(requireValue(values, instruction.args.at(0)), llvm::Type::getInt32Ty(context), "negation operand"), instruction.dst));
                        break;
                    case IROp::Not:
                        if (instruction.type != Type::Bool) {
                            throw std::runtime_error("LLVM backend error: logical not requires bool type");
                        }
                        values[instruction.dst] = builder.CreateNot(
                            requireType(requireValue(values, instruction.args.at(0)), llvm::Type::getInt1Ty(context), "logical not operand"),
                            instruction.dst
                        );
                        break;
                    case IROp::Xor:
                        if (instruction.type != Type::Bool) {
                            throw std::runtime_error("LLVM backend error: xor requires bool type");
                        }
                        values[instruction.dst] = builder.CreateXor(
                            requireType(requireValue(values, instruction.args.at(0)), llvm::Type::getInt1Ty(context), "xor operand"),
                            requireType(requireValue(values, instruction.args.at(1)), llvm::Type::getInt1Ty(context), "xor operand"),
                            instruction.dst);
                        break;
                    case IROp::Call: {
                        const auto callee = functions.find(instruction.callee);
                        if (callee == functions.end()) {
                            throw std::runtime_error(
                                "LLVM backend error: unknown function '" + instruction.callee + "'"
                            );
                        }
                        std::vector<llvm::Value*> arguments;
                        arguments.reserve(instruction.args.size());
                        for (const std::string& name : instruction.args) {
                            arguments.push_back(requireValue(values, name));
                        }
                        if (arguments.size() != callee->second->arg_size()) {
                            throw std::runtime_error(
                                "LLVM backend error: wrong argument count for function '" + instruction.callee + "'"
                            );
                        }
                        auto expectedArgument = callee->second->arg_begin();
                        for (llvm::Value* value : arguments) {
                            requireType(value, expectedArgument->getType(), "function argument");
                            ++expectedArgument;
                        }
                        if (llvmType(context, instruction.type) != callee->second->getReturnType()) {
                            throw std::runtime_error(
                                "LLVM backend error: call result type does not match function '" + instruction.callee + "'"
                            );
                        }
                        llvm::CallInst* call = builder.CreateCall(
                            callee->second,
                            arguments,
                            instruction.type == Type::Void ? "" : instruction.dst
                        );
                        if (instruction.type != Type::Void) {
                            values[instruction.dst] = call;
                        }
                        break;
                    }
                    case IROp::Jump: {
                        const auto target = blocks.find(instruction.target);
                        if (target == blocks.end()) {
                            throw std::runtime_error(
                                "LLVM backend error: unknown block '" + instruction.target + "'"
                            );
                        }
                        builder.CreateBr(target->second);
                        break;
                    }
                    case IROp::Branch: {
                        const auto trueBlock = blocks.find(instruction.trueTarget);
                        const auto falseBlock = blocks.find(instruction.falseTarget);
                        if (trueBlock == blocks.end() || falseBlock == blocks.end()) {
                            throw std::runtime_error(
                                "LLVM backend error: branch references an unknown block"
                            );
                        }
                        builder.CreateCondBr(
                            requireType(
                                requireValue(values, instruction.args.at(0)),
                                llvm::Type::getInt1Ty(context),
                                "branch condition"
                            ),
                            trueBlock->second,
                            falseBlock->second
                        );
                        break;
                    }
                    case IROp::Return:
                        if (instruction.args.empty()) {
                            if (llvmFunction->getReturnType() != llvm::Type::getVoidTy(context)) {
                                throw std::runtime_error("LLVM backend error: non-void function has a valueless return");
                            }
                            builder.CreateRetVoid();
                        } else {
                            llvm::Value* value = requireType(
                                requireValue(values, instruction.args[0]),
                                llvmFunction->getReturnType(),
                                "return value"
                            );
                            builder.CreateRet(value);
                        }
                        break;
                }
            }
        }
    }

    std::string diagnostics;
    llvm::raw_string_ostream diagnosticStream(diagnostics);
    if (llvm::verifyModule(*state.module, &diagnosticStream)) {
        diagnosticStream.flush();
        throw std::runtime_error(
            "LLVM backend error: invalid generated module:\n" + diagnostics
        );
    }
    return state;
}

void initializeX86Target() {
    static const bool initialized = [] {
        return !llvm::InitializeNativeTarget() &&
            !llvm::InitializeNativeTargetAsmPrinter();
    }();
    if (!initialized) {
        throw std::runtime_error("LLVM backend error: failed to initialize x86-64 target");
    }
}

} // namespace

std::string LLVMBackend::generateIR(const IRProgram& program) const {
    ModuleState state = buildModule(program);
    std::string ir;
    llvm::raw_string_ostream output(ir);
    state.module->print(output, nullptr);
    output.flush();
    return ir;
}

void LLVMBackend::emitObject(
    const IRProgram& program,
    const std::string& path
) const {
    initializeX86Target();
    ModuleState state = buildModule(program);
    llvm::Triple triple(targetTriple);
    std::string error;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (target == nullptr) {
        throw std::runtime_error("LLVM backend error: " + error);
    }

    llvm::TargetOptions options;
    std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
        triple,
        "generic",
        "",
        options,
        llvm::Reloc::PIC_,
        llvm::CodeModel::Small,
        llvm::CodeGenOptLevel::Default
    ));
    if (!machine) {
        throw std::runtime_error("LLVM backend error: could not create x86-64 target machine");
    }
    state.module->setDataLayout(machine->createDataLayout());

    std::error_code fileError;
    llvm::raw_fd_ostream objectFile(path, fileError, llvm::sys::fs::OF_None);
    if (fileError) {
        throw std::runtime_error(
            "LLVM backend error: could not open object file '" + path + "': " +
            fileError.message()
        );
    }

    llvm::legacy::PassManager passes;
    if (machine->addPassesToEmitFile(
            passes,
            objectFile,
            nullptr,
            llvm::CodeGenFileType::ObjectFile
        )) {
        throw std::runtime_error("LLVM backend error: target cannot emit object files");
    }
    passes.run(*state.module);
    objectFile.flush();
    if (objectFile.has_error()) {
        throw std::runtime_error(
            "LLVM backend error: failed while writing object file '" + path + "'"
        );
    }
}
