#include "AssemblyGenerator.hpp"

#include <stdexcept>
#include <utility>
#include <array>

namespace {
constexpr std::array<const char*, 6> argumentRegisters{
    "edi", "esi", "edx", "ecx", "r8d", "r9d"
};
}

void AssemblyGenerator::generate(
    const IRProgram& program,
    std::ostream& output
) {
    validateProgram(program);
    emitProgram(program, output);

    if (!output) {
        throw std::runtime_error(
            "Assembly error: failed while writing output"
        );
    }
}
void AssemblyGenerator::validateProgram(
    const IRProgram& program
) const {
    bool hasMain = false;
    std::unordered_map<std::string, std::size_t> functionArities;

    for (const IRFunction& function : program.functions) {
        if (!functionArities.emplace(
                function.name,
                function.parameters.size()
            ).second) {
            throw std::runtime_error(
                "Assembly error: duplicate function '" + function.name + "'"
            );
        }
        if (function.name == "main") {
            hasMain = true;
        }

        validateFunction(function);
    }
    if (!hasMain) {
        throw std::runtime_error(
            "Assembly error: IR program has no main function"
        );
    }
    for (const IRFunction& function : program.functions) {
        for (const IRBlock& block : function.blocks) {
            for (const IRInstruction& instruction : block.instructions) {
                if (instruction.op == IROp::Call &&
                    instruction.callee != "out" &&
                    !functionArities.contains(instruction.callee)) {
                    throw std::runtime_error(
                        "Assembly error: unknown function '" + instruction.callee + "'"
                    );
                }
                if (instruction.op == IROp::Call) {
                    const std::size_t expected = instruction.callee == "out"
                        ? 1
                        : functionArities.at(instruction.callee);
                    if (instruction.args.size() != expected) {
                        throw std::runtime_error(
                            "Assembly error: call to '" + instruction.callee +
                            "' expects " + std::to_string(expected) +
                            " argument(s), got " +
                            std::to_string(instruction.args.size())
                        );
                    }
                }
            }
        }
    }
}
void AssemblyGenerator::validateFunction(
    const IRFunction& function
) const {
    std::unordered_map<std::string, bool> blockNames;
    for (const IRBlock& block : function.blocks) {
        if (!blockNames.emplace(block.name, true).second) {
            throw std::runtime_error(
                "Assembly error: duplicate block label '" + block.name + "'"
            );
        }
        for (const IRInstruction& instruction : block.instructions) {
            validateInstruction(instruction);
        }
    }
    for (const IRBlock& block : function.blocks) {
        for (const IRInstruction& instruction : block.instructions) {
            if (instruction.op == IROp::Jump &&
                !blockNames.contains(instruction.target)) {
                throw std::runtime_error(
                    "Assembly error: unknown block target '" + instruction.target + "'"
                );
            }
            if (instruction.op == IROp::Branch &&
                (!blockNames.contains(instruction.trueTarget) ||
                 !blockNames.contains(instruction.falseTarget))) {
                throw std::runtime_error("Assembly error: branch references an unknown block target");
            }
        }
    }
}
void AssemblyGenerator::validateInstruction(
    const IRInstruction& instruction
) {
    if (!isSupported(instruction.op)) {
        throw std::runtime_error(
            "Assembly error: instruction '" +
            std::string(toString(instruction.op)) +
            "' is not supported by this backend"
        );
    }

    switch (instruction.op) {
        case IROp::ConstInt:
        case IROp::ConstBool:
            requireDestination(instruction);
            requireArgumentCount(instruction, 0);
            return;

        case IROp::Load:
            requireDestination(instruction);
            requireArgumentCount(instruction, 1);
            return;

        case IROp::Store:
            requireArgumentCount(instruction, 2);
            return;

        case IROp::Add:
        case IROp::Subtract:
        case IROp::Multiply:
        case IROp::Divide:
            requireDestination(instruction);
            requireArgumentCount(instruction, 2);
            return;

        case IROp::Less:
        case IROp::LessEqual:
        case IROp::Greater:
        case IROp::GreaterEqual:
        case IROp::Equal:
        case IROp::NotEqual:
            requireDestination(instruction);
            requireArgumentCount(instruction, 2);
            return;

        case IROp::Negate:
        case IROp::Not:
            requireDestination(instruction);
            requireArgumentCount(instruction, 1);
            return;

        case IROp::Return:
            if (instruction.args.size() > 1) {
                throw std::runtime_error(
                    "Assembly error: return expects zero or one argument"
                );
            }
            return;

        case IROp::Call:
            if (instruction.callee.empty()) {
                throw std::runtime_error("Assembly error: call requires a callee");
            }
            if (instruction.type != Type::Void) requireDestination(instruction);
            return;

        case IROp::Jump:
            if (instruction.target.empty()) throw std::runtime_error("Assembly error: jump requires a target");
            return;

        case IROp::Branch:
            requireArgumentCount(instruction, 1);
            if (instruction.trueTarget.empty() || instruction.falseTarget.empty()) {
                throw std::runtime_error("Assembly error: branch requires true and false targets");
            }
            return;

        default:
            break;
    }
    throw std::runtime_error(
        "Assembly internal error: unvalidated instruction"
    );
}
void AssemblyGenerator::requireDestination(
    const IRInstruction& instruction
) {
    if (instruction.dst.empty()) {
        throw std::runtime_error(
            "Assembly error: instruction '" +
            std::string(toString(instruction.op)) +
            "' requires a destination"
        );
    }
}

void AssemblyGenerator::requireArgumentCount(
    const IRInstruction& instruction,
    std::size_t expected
) {
    if (instruction.args.size() != expected) {
        throw std::runtime_error(
            "Assembly error: instruction '" +
            std::string(toString(instruction.op)) +
            "' expects " + std::to_string(expected) +
            " argument(s), got " +
            std::to_string(instruction.args.size())
        );
    }
}
bool AssemblyGenerator::isSupported(
    IROp operation
) noexcept {
    switch (operation) {
        case IROp::ConstInt:
        case IROp::ConstBool:
        case IROp::Load:
        case IROp::Store:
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
        case IROp::Negate:
        case IROp::Not:
        case IROp::Call:
        case IROp::Jump:
        case IROp::Branch:
        case IROp::Return:
            return true;

        default:
            return false;
    }
}
void AssemblyGenerator::emitProgram(
    const IRProgram& program,
    std::ostream& output
) {
    output << "global _start\n\n";
    output << "section .text\n\n";

    output << "_start:\n";
    output << "    call " << functionLabel("main") << '\n';
    output << "    mov edi, eax\n";
    output << "    mov eax, 60\n";
    output << "    syscall\n\n";

    for (const IRFunction& function : program.functions) {
        emitFunction(function, output);
    }
    output << "creo_out:\n"
           << "    push rbp\n"
           << "    mov rbp, rsp\n"
           << "    push rbx\n"
           << "    sub rsp, 40\n"
           << "    lea rsi, [rbp - 17]\n"
           << "    mov eax, edi\n"
           << "    xor r8d, r8d\n"
           << "    test eax, eax\n"
           << "    jns .out_magnitude_ready\n"
           << "    mov r8d, 1\n"
           << "    neg eax\n"
           << ".out_magnitude_ready:\n"
           << "    mov ebx, 10\n"
           << "    xor ecx, ecx\n"
           << ".out_digit_loop:\n"
           << "    xor edx, edx\n"
           << "    div ebx\n"
           << "    add dl, '0'\n"
           << "    mov [rsi], dl\n"
           << "    dec rsi\n"
           << "    inc ecx\n"
           << "    test eax, eax\n"
           << "    jnz .out_digit_loop\n"
           << "    test r8d, r8d\n"
           << "    jz .out_write\n"
           << "    mov byte [rsi], '-'\n"
           << "    dec rsi\n"
           << "    inc ecx\n"
           << ".out_write:\n"
           << "    inc rsi\n"
           << "    lea rdi, [rsi + rcx]\n"
           << "    mov byte [rdi], 10\n"
           << "    inc ecx\n"
           << "    mov edx, ecx\n"
           << "    mov eax, 1\n"
           << "    mov edi, 1\n"
           << "    syscall\n"
           << "    lea rsp, [rbp - 8]\n"
           << "    pop rbx\n"
           << "    pop rbp\n"
           << "    ret\n\n";
}
std::string AssemblyGenerator::functionLabel(
    const std::string& name
) {
    return "creo_" + name;
}
std::string AssemblyGenerator::blockLabel(
    const std::string& functionName,
    const std::string& blockName
) {
    return ".L_" + functionName + "_" + blockName;
}
void AssemblyGenerator::emitFunction(
    const IRFunction& function,
    std::ostream& output
) {
    allocateStackSlots(function);

    output << functionLabel(function.name) << ":\n";
    output << "    push rbp\n";
    output << "    mov rbp, rsp\n";

    const int frameSize = stackSize();
    if (frameSize > 0) {
        output << "    sub rsp, " << frameSize << '\n';
    }

    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
        if (index < argumentRegisters.size()) {
            output << "    mov eax, " << argumentRegisters[index] << '\n';
        } else {
            const std::size_t stackOffset = 16 + (index - argumentRegisters.size()) * 8;
            output << "    mov eax, dword [rbp + " << stackOffset << "]\n";
        }
        output << "    mov " << stackOperand(function.parameters[index].name)
               << ", eax\n";
    }

    output << '\n';
    for (const IRBlock& block : function.blocks) {
        output << blockLabel(function.name, block.name) << ":\n";
        for (const IRInstruction& instruction : block.instructions) {
            emitInstruction(instruction, output);
        }
        output << '\n';
    }

    output << _context.returnLabel << ":\n";
    output << "    mov rsp, rbp\n";
    output << "    pop rbp\n";
    output << "    ret\n\n";
}
void AssemblyGenerator::allocateStackSlots(
    const IRFunction& function
) {
    _context = FunctionContext{};
    _context.returnLabel =
        ".L_" + function.name + "_return";
    _context.functionName = function.name;

    for (const IRLocal& local : function.locals) {
        allocateSlot(local.name);
    }
    for (const IRParameter& parameter : function.parameters) {
        allocateSlot(parameter.name);
    }

    for (const IRBlock& block : function.blocks) {
        for (const IRInstruction& instruction : block.instructions) {
            if (!instruction.dst.empty()) {
                allocateSlot(instruction.dst);
            }
        }
    }
}
void AssemblyGenerator::allocateSlot(
    const std::string& name
) {
    if (_context.stackSlots.contains(name)) {
        return;
    }

    _context.nextOffset += 4;
    _context.stackSlots.emplace(
        name,
        _context.nextOffset
    );
}
int AssemblyGenerator::slotOffset(
    const std::string& name
) const {
    const auto found = _context.stackSlots.find(name);

    if (found == _context.stackSlots.end()) {
        throw std::runtime_error(
            "Assembly error: no stack slot for IR value '" +
            name + "'"
        );
    }
    return found->second;
}
int AssemblyGenerator::stackSize() const noexcept {
    constexpr int alignment = 16;
    const int size = _context.nextOffset;

    return (
        (size + alignment - 1) / alignment
    ) * alignment;
}
std::string AssemblyGenerator::stackOperand(
    const std::string& name
) const {
    return
        "dword [rbp - " +
        std::to_string(slotOffset(name)) +
        "]";
}
void AssemblyGenerator::emitInstruction(
    const IRInstruction& instruction,
    std::ostream& output
) {
    switch (instruction.op) {
        case IROp::ConstInt:
        case IROp::ConstBool:
            emitConstant(instruction, output);
            return;

        case IROp::Load:
            emitLoad(instruction, output);
            return;

        case IROp::Store:
            emitStore(instruction, output);
            return;

        case IROp::Add:
        case IROp::Subtract:
        case IROp::Multiply:
        case IROp::Divide:
            emitBinary(instruction, output);
            return;

        case IROp::Less:
        case IROp::LessEqual:
        case IROp::Greater:
        case IROp::GreaterEqual:
        case IROp::Equal:
        case IROp::NotEqual:
            emitComparison(instruction, output);
            return;

        case IROp::Negate:
        case IROp::Not:
            emitUnary(instruction, output);
            return;

        case IROp::Return:
            emitReturn(instruction, output);
            return;

        case IROp::Call:
            emitCall(instruction, output);
            return;

        case IROp::Jump:
            output << "    jmp "
                   << blockLabel(_context.functionName, instruction.target)
                   << '\n';
            return;

        case IROp::Branch:
            output << "    cmp dword " << stackOperand(instruction.args[0])
                   << ", 0\n";
            output << "    jne "
                   << blockLabel(_context.functionName, instruction.trueTarget)
                   << '\n';
            output << "    jmp "
                   << blockLabel(_context.functionName, instruction.falseTarget)
                   << '\n';
            return;

        default:
            throw std::runtime_error(
                "Assembly internal error: unsupported "
                "instruction reached emission"
            );
    }
}

void AssemblyGenerator::emitConstant(
    const IRInstruction& instruction,
    std::ostream& output
) {
    const int value =
        instruction.op == IROp::ConstBool
            ? (instruction.boolValue ? 1 : 0)
            : instruction.intValue;

    output
        << "    mov "
        << stackOperand(instruction.dst)
        << ", "
        << value
        << '\n';
}
void AssemblyGenerator::emitLoad(
    const IRInstruction& instruction,
    std::ostream& output
) {
    output
        << "    mov eax, "
        << stackOperand(instruction.args[0])
        << '\n'
        << "    mov "
        << stackOperand(instruction.dst)
        << ", eax\n";
}
void AssemblyGenerator::emitStore(
    const IRInstruction& instruction,
    std::ostream& output
) {
    output
        << "    mov eax, "
        << stackOperand(instruction.args[0])
        << '\n'
        << "    mov "
        << stackOperand(instruction.args[1])
        << ", eax\n";
}
void AssemblyGenerator::emitBinary(
    const IRInstruction& instruction,
    std::ostream& output
) {
    output
        << "    mov eax, "
        << stackOperand(instruction.args[0])
        << '\n';

    const std::string right =
        stackOperand(instruction.args[1]);

    switch (instruction.op) {
        case IROp::Add:
            output
                << "    add eax, "
                << right
                << '\n';
            break;

        case IROp::Subtract:
            output
                << "    sub eax, "
                << right
                << '\n';
            break;

        case IROp::Multiply:
            output
                << "    imul eax, "
                << right
                << '\n';
            break;

        case IROp::Divide:
            output << "    cdq\n";
            output
                << "    idiv "
                << right
                << '\n';
            break;

        default:
            throw std::runtime_error(
                "Assembly internal error: invalid "
                "binary instruction"
            );
    }

    output
        << "    mov "
        << stackOperand(instruction.dst)
        << ", eax\n";
}

void AssemblyGenerator::emitComparison(
    const IRInstruction& instruction,
    std::ostream& output
) {
    output << "    mov eax, " << stackOperand(instruction.args[0]) << '\n';
    output << "    cmp eax, " << stackOperand(instruction.args[1]) << '\n';
    const char* condition = "sete";
    switch (instruction.op) {
        case IROp::Less: condition = "setl"; break;
        case IROp::LessEqual: condition = "setle"; break;
        case IROp::Greater: condition = "setg"; break;
        case IROp::GreaterEqual: condition = "setge"; break;
        case IROp::Equal: condition = "sete"; break;
        case IROp::NotEqual: condition = "setne"; break;
        default: throw std::runtime_error("Assembly internal error: invalid comparison");
    }
    output << "    " << condition << " al\n";
    output << "    movzx eax, al\n";
    output << "    mov " << stackOperand(instruction.dst) << ", eax\n";
}

void AssemblyGenerator::emitCall(
    const IRInstruction& instruction,
    std::ostream& output
) {
    const std::size_t stackArgumentCount =
        instruction.args.size() > argumentRegisters.size()
            ? instruction.args.size() - argumentRegisters.size()
            : 0;
    const std::size_t padding = stackArgumentCount % 2 == 0 ? 0 : 8;
    if (padding != 0) {
        output << "    sub rsp, 8\n";
    }
    for (std::size_t index = instruction.args.size();
         index > argumentRegisters.size();
         --index) {
        output << "    mov eax, " << stackOperand(instruction.args[index - 1]) << '\n';
        output << "    push rax\n";
    }
    for (std::size_t index = 0;
         index < instruction.args.size() && index < argumentRegisters.size();
         ++index) {
        output << "    mov " << argumentRegisters[index] << ", "
               << stackOperand(instruction.args[index]) << '\n';
    }
    output << "    call " << functionLabel(instruction.callee) << '\n';
    if (stackArgumentCount * 8 + padding != 0) {
        output << "    add rsp, " << stackArgumentCount * 8 + padding << '\n';
    }
    if (instruction.type != Type::Void) {
        output << "    mov " << stackOperand(instruction.dst) << ", eax\n";
    }
}

void AssemblyGenerator::emitUnary(
    const IRInstruction& instruction,
    std::ostream& output
) {
    output
        << "    mov eax, "
        << stackOperand(instruction.args[0])
        << '\n';

    switch (instruction.op) {
        case IROp::Negate:
            output << "    neg eax\n";
            break;

        case IROp::Not:
            output << "    cmp eax, 0\n";
            output << "    sete al\n";
            output << "    movzx eax, al\n";
            break;

        default:
            throw std::runtime_error(
                "Assembly internal error: invalid "
                "unary instruction"
            );
    }

    output
        << "    mov "
        << stackOperand(instruction.dst)
        << ", eax\n";
}
void AssemblyGenerator::emitReturn(
    const IRInstruction& instruction,
    std::ostream& output
) {
    if (!instruction.args.empty()) {
        output
            << "    mov eax, "
            << stackOperand(instruction.args[0])
            << '\n';
    }

    output
        << "    jmp "
        << _context.returnLabel
        << '\n';
}
