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

ModuleState buildModule(const IRProgram& program) {
    ModuleState state{
        std::make_unique<llvm::LLVMContext>(),
        nullptr
    };
    auto& context = *state.context;
    state.module = std::make_unique<llvm::Module>("creo", context);
    state.module->setTargetTriple(llvm::Triple(targetTriple));

    std::unordered_map<std::string, llvm::Function*> functions;
    for (const IRFunction& function : program.functions) {
        if (functions.contains(function.name) || function.name == "out") {
            throw std::runtime_error(
                "LLVM backend error: duplicate or reserved function '" +
                function.name + "'"
            );
        }
        std::vector<llvm::Type*> parameterTypes;
        parameterTypes.reserve(function.parameters.size());
        for (const IRParameter& parameter : function.parameters) {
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
                switch (instruction.op) {
                    case IROp::ConstInt:
                        values[instruction.dst] = llvm::ConstantInt::get(
                            llvm::Type::getInt32Ty(context),
                            static_cast<std::uint32_t>(instruction.intValue),
                            true
                        );
                        break;
                    case IROp::ConstBool:
                        values[instruction.dst] = llvm::ConstantInt::get(
                            llvm::Type::getInt1Ty(context),
                            instruction.boolValue ? 1 : 0
                        );
                        break;
                    case IROp::Load: {
                        auto* address = requireStorage(storage, instruction.args.at(0));
                        values[instruction.dst] = builder.CreateLoad(
                            address->getAllocatedType(),
                            address,
                            instruction.dst
                        );
                        break;
                    }
                    case IROp::Store:
                        builder.CreateStore(
                            requireValue(values, instruction.args.at(0)),
                            requireStorage(storage, instruction.args.at(1))
                        );
                        break;
                    case IROp::Add:
                        values[instruction.dst] = builder.CreateAdd(
                            requireValue(values, instruction.args.at(0)),
                            requireValue(values, instruction.args.at(1)),
                            instruction.dst
                        );
                        break;
                    case IROp::Subtract:
                        values[instruction.dst] = builder.CreateSub(
                            requireValue(values, instruction.args.at(0)),
                            requireValue(values, instruction.args.at(1)),
                            instruction.dst
                        );
                        break;
                    case IROp::Multiply:
                        values[instruction.dst] = builder.CreateMul(
                            requireValue(values, instruction.args.at(0)),
                            requireValue(values, instruction.args.at(1)),
                            instruction.dst
                        );
                        break;
                    case IROp::Divide:
                        values[instruction.dst] = builder.CreateSDiv(
                            requireValue(values, instruction.args.at(0)),
                            requireValue(values, instruction.args.at(1)),
                            instruction.dst
                        );
                        break;
                    case IROp::Less:
                    case IROp::LessEqual:
                    case IROp::Greater:
                    case IROp::GreaterEqual:
                    case IROp::Equal:
                    case IROp::NotEqual: {
                        llvm::CmpInst::Predicate predicate = llvm::CmpInst::ICMP_EQ;
                        switch (instruction.op) {
                            case IROp::Less: predicate = llvm::CmpInst::ICMP_SLT; break;
                            case IROp::LessEqual: predicate = llvm::CmpInst::ICMP_SLE; break;
                            case IROp::Greater: predicate = llvm::CmpInst::ICMP_SGT; break;
                            case IROp::GreaterEqual: predicate = llvm::CmpInst::ICMP_SGE; break;
                            case IROp::Equal: predicate = llvm::CmpInst::ICMP_EQ; break;
                            case IROp::NotEqual: predicate = llvm::CmpInst::ICMP_NE; break;
                            default: break;
                        }
                        values[instruction.dst] = builder.CreateICmp(
                            predicate,
                            requireValue(values, instruction.args.at(0)),
                            requireValue(values, instruction.args.at(1)),
                            instruction.dst
                        );
                        break;
                    }
                    case IROp::Negate:
                        values[instruction.dst] = builder.CreateNeg(
                            requireValue(values, instruction.args.at(0)),
                            instruction.dst
                        );
                        break;
                    case IROp::Not:
                        values[instruction.dst] = builder.CreateNot(
                            requireValue(values, instruction.args.at(0)),
                            instruction.dst
                        );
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
                            requireValue(values, instruction.args.at(0)),
                            trueBlock->second,
                            falseBlock->second
                        );
                        break;
                    }
                    case IROp::Return:
                        if (instruction.args.empty()) {
                            builder.CreateRetVoid();
                        } else {
                            builder.CreateRet(requireValue(values, instruction.args[0]));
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
