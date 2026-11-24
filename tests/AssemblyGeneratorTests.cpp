#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "AssemblyGenerator.hpp"
#include "IR.hpp"

namespace {

void require(
    bool condition,
    const std::string& message
) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void requireContains(
    const std::string& text,
    const std::string& expected
) {
    require(
        text.find(expected) != std::string::npos,
        "missing assembly fragment: " + expected
    );
}

void requireNotContains(
    const std::string& text,
    const std::string& unexpected
) {
    require(
        text.find(unexpected) == std::string::npos,
        "unexpected assembly fragment: " + unexpected
    );
}

std::string generateAssembly(
    const IRProgram& program
) {
    std::ostringstream output;

    AssemblyGenerator generator;
    generator.generate(program, output);

    return output.str();
}

void expectGenerationFailure(
    const IRProgram& program,
    const std::string& expectedMessage
) {
    std::ostringstream output;
    AssemblyGenerator generator;
    bool rejected = false;

    try {
        generator.generate(program, output);
    } catch (const std::runtime_error& error) {
        rejected =
            std::string(error.what()).find(expectedMessage)
            != std::string::npos;
    }

    require(
        rejected,
        "expected assembly error containing '" + expectedMessage + "'"
    );
    require(
        output.str().empty(),
        "invalid IR should be rejected before assembly output"
    );
}

IRProgram makeMainProgram(
    std::vector<IRInstruction> instructions,
    std::vector<IRLocal> locals = {}
) {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.locals = std::move(locals);
    main.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = std::move(instructions)
    });

    IRProgram program;
    program.functions.push_back(std::move(main));

    return program;
}

void testEntryPointAndReturn() {
    const IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t0",
            .intValue = 42
        },
        IRInstruction{
            .op = IROp::Return,
            .args = {"%t0"}
        }
    });

    const std::string assembly =
        generateAssembly(program);

    requireContains(assembly, "global _start");
    requireContains(assembly, "call creo_main");
    requireContains(assembly, "creo_main:");
    requireContains(assembly, "push rbp");
    requireContains(assembly, "mov rbp, rsp");
    requireContains(assembly, "pop rbp");
    requireContains(assembly, "ret");
    requireContains(
        assembly,
        "mov dword [rbp - 4], 42"
    );
    requireContains(
        assembly,
        "jmp .L_main_return"
    );
}

void testStackAlignmentAndMemoryOperations() {
    const IRProgram program = makeMainProgram(
        {
            IRInstruction{
                .op = IROp::ConstInt,
                .type = Type::Int,
                .dst = "%t0",
                .intValue = 7
            },
            IRInstruction{
                .op = IROp::Store,
                .args = {"%t0", "x"}
            },
            IRInstruction{
                .op = IROp::Load,
                .type = Type::Int,
                .dst = "%t1",
                .args = {"x"}
            },
            IRInstruction{
                .op = IROp::Return,
                .args = {"%t1"}
            }
        },
        {
            IRLocal{
                .name = "x",
                .type = Type::Int
            }
        }
    );

    const std::string assembly =
        generateAssembly(program);

    requireContains(assembly, "sub rsp, 16");
    requireContains(
        assembly,
        "mov dword [rbp - 4], eax"
    );
    requireContains(
        assembly,
        "mov eax, dword [rbp - 4]"
    );
}

void testArithmeticOperations() {
    const IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t0",
            .intValue = 20
        },
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t1",
            .intValue = 6
        },
        IRInstruction{
            .op = IROp::Subtract,
            .type = Type::Int,
            .dst = "%t2",
            .args = {"%t0", "%t1"}
        },
        IRInstruction{
            .op = IROp::Multiply,
            .type = Type::Int,
            .dst = "%t3",
            .args = {"%t2", "%t1"}
        },
        IRInstruction{
            .op = IROp::Divide,
            .type = Type::Int,
            .dst = "%t4",
            .args = {"%t3", "%t1"}
        },
        IRInstruction{
            .op = IROp::Return,
            .args = {"%t4"}
        }
    });

    const std::string assembly =
        generateAssembly(program);

    requireContains(assembly, "sub eax,");
    requireContains(assembly, "imul eax,");
    requireContains(assembly, "cdq");
    requireContains(assembly, "idiv dword");
}

void testUnaryOperations() {
    const IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t0",
            .intValue = 5
        },
        IRInstruction{
            .op = IROp::Negate,
            .type = Type::Int,
            .dst = "%t1",
            .args = {"%t0"}
        },
        IRInstruction{
            .op = IROp::ConstBool,
            .type = Type::Bool,
            .dst = "%t2",
            .boolValue = false
        },
        IRInstruction{
            .op = IROp::Not,
            .type = Type::Bool,
            .dst = "%t3",
            .args = {"%t2"}
        },
        IRInstruction{
            .op = IROp::Return,
            .args = {"%t1"}
        }
    });

    const std::string assembly =
        generateAssembly(program);

    requireContains(assembly, "neg eax");
    requireContains(assembly, "cmp eax, 0");
    requireContains(assembly, "sete al");
    requireContains(assembly, "movzx eax, al");
}

void testUnsupportedOperationIsRejectedBeforeOutput() {
    const std::vector<IROp> unsupportedOperations{
        IROp::Call,
        IROp::Jump,
        IROp::Branch,
        IROp::Less,
        IROp::LessEqual,
        IROp::Greater,
        IROp::GreaterEqual,
        IROp::Equal,
        IROp::NotEqual
    };

    for (const IROp operation : unsupportedOperations) {
        const IRProgram program = makeMainProgram({
            IRInstruction{.op = operation},
            IRInstruction{.op = IROp::Return}
        });
        expectGenerationFailure(program, "not supported");
    }
}

void testParametersAreRejected() {
    IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::Return
        }
    });

    program.functions[0].parameters.push_back(
        IRParameter{
            .name = "value",
            .type = Type::Int
        }
    );

    expectGenerationFailure(program, "parameters are not supported");
}

void testMissingMainIsRejectedBeforeOutput() {
    IRFunction helper;
    helper.name = "helper";
    helper.returnType = Type::Int;
    helper.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {IRInstruction{.op = IROp::Return}}
    });

    IRProgram program;
    program.functions.push_back(std::move(helper));

    expectGenerationFailure(program, "no main function");
}

void testMalformedInstructionShapesAreRejected() {
    const std::vector<std::pair<IRInstruction, std::string>> invalidInstructions{
        {
            IRInstruction{
                .op = IROp::ConstInt,
                .intValue = 12
            },
            "requires a destination"
        },
        {
            IRInstruction{
                .op = IROp::Load,
                .dst = "%t0"
            },
            "expects 1 argument(s), got 0"
        },
        {
            IRInstruction{
                .op = IROp::Store,
                .args = {"%t0"}
            },
            "expects 2 argument(s), got 1"
        },
        {
            IRInstruction{
                .op = IROp::Add,
                .dst = "%t1",
                .args = {"%t0"}
            },
            "expects 2 argument(s), got 1"
        },
        {
            IRInstruction{
                .op = IROp::Not,
                .dst = "%t1"
            },
            "expects 1 argument(s), got 0"
        },
        {
            IRInstruction{
                .op = IROp::Return,
                .args = {"%t0", "%t1"}
            },
            "return expects zero or one argument"
        }
    };

    for (const auto& [instruction, expectedMessage] : invalidInstructions) {
        expectGenerationFailure(
            makeMainProgram({instruction}),
            expectedMessage
        );
    }
}

void testZeroSizedFrameDoesNotAdjustStack() {
    const std::string assembly = generateAssembly(
        makeMainProgram({IRInstruction{.op = IROp::Return}})
    );

    requireNotContains(assembly, "sub rsp,");
    requireContains(assembly, "creo_main:");
    requireContains(assembly, "    ret\n");
}

void testLargeFrameRoundsUpToSixteenByteAlignment() {
    std::vector<IRInstruction> instructions;
    std::vector<IRLocal> locals;

    for (int index = 0; index < 5; ++index) {
        const std::string localName = "local" + std::to_string(index);
        const std::string temporaryName = "%t" + std::to_string(index);
        locals.push_back(IRLocal{localName, Type::Int});
        instructions.push_back(IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = temporaryName,
            .intValue = index
        });
        instructions.push_back(IRInstruction{
            .op = IROp::Store,
            .args = {temporaryName, localName}
        });
    }
    instructions.push_back(IRInstruction{.op = IROp::Return});

    const std::string assembly = generateAssembly(
        makeMainProgram(std::move(instructions), std::move(locals))
    );

    requireContains(assembly, "sub rsp, 48");
    requireContains(assembly, "mov dword [rbp - 20], eax");
}

void testIntegerBoundaryConstantsAreEmittedExactly() {
    const IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t0",
            .intValue = std::numeric_limits<int>::min()
        },
        IRInstruction{
            .op = IROp::ConstInt,
            .type = Type::Int,
            .dst = "%t1",
            .intValue = std::numeric_limits<int>::max()
        },
        IRInstruction{
            .op = IROp::Return,
            .args = {"%t0"}
        }
    });

    const std::string assembly = generateAssembly(program);
    requireContains(assembly, "mov dword [rbp - 4], -2147483648");
    requireContains(assembly, "mov dword [rbp - 8], 2147483647");
}

void testBooleanConstantsEmitZeroAndOne() {
    const IRProgram program = makeMainProgram({
        IRInstruction{
            .op = IROp::ConstBool,
            .type = Type::Bool,
            .dst = "%false",
            .boolValue = false
        },
        IRInstruction{
            .op = IROp::ConstBool,
            .type = Type::Bool,
            .dst = "%true",
            .boolValue = true
        },
        IRInstruction{
            .op = IROp::Return,
            .args = {"%true"}
        }
    });

    const std::string assembly = generateAssembly(program);
    requireContains(assembly, "mov dword [rbp - 4], 0");
    requireContains(assembly, "mov dword [rbp - 8], 1");
}

void testMultipleFunctionsReceiveDistinctLabels() {
    IRFunction helper;
    helper.name = "helper";
    helper.returnType = Type::Int;
    helper.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {
            IRInstruction{
                .op = IROp::ConstInt,
                .type = Type::Int,
                .dst = "%helper",
                .intValue = 7
            },
            IRInstruction{
                .op = IROp::Return,
                .args = {"%helper"}
            }
        }
    });

    IRProgram program = makeMainProgram({
        IRInstruction{.op = IROp::Return}
    });
    program.functions.push_back(std::move(helper));

    const std::string assembly = generateAssembly(program);
    requireContains(assembly, "creo_main:");
    requireContains(assembly, "creo_helper:");
    requireContains(assembly, ".L_main_entry:");
    requireContains(assembly, ".L_helper_entry:");
}

void testOutputStreamFailureIsReported() {
    const IRProgram program = makeMainProgram({
        IRInstruction{.op = IROp::Return}
    });
    std::ostringstream output;
    output.setstate(std::ios::badbit);

    bool reported = false;
    try {
        AssemblyGenerator generator;
        generator.generate(program, output);
    } catch (const std::runtime_error& error) {
        reported =
            std::string(error.what()).find("failed while writing output")
            != std::string::npos;
    }

    require(reported, "failed output stream should report an assembly error");
}

}

int main() {
    const std::vector<
        std::pair<std::string, std::function<void()>>
    > tests = {
        {
            "entry point and return",
            testEntryPointAndReturn
        },
        {
            "stack alignment and memory operations",
            testStackAlignmentAndMemoryOperations
        },
        {
            "arithmetic operations",
            testArithmeticOperations
        },
        {
            "unary operations",
            testUnaryOperations
        },
        {
            "unsupported operations",
            testUnsupportedOperationIsRejectedBeforeOutput
        },
        {
            "function parameters",
            testParametersAreRejected
        },
        {
            "missing main",
            testMissingMainIsRejectedBeforeOutput
        },
        {
            "malformed instruction shapes",
            testMalformedInstructionShapesAreRejected
        },
        {
            "zero sized stack frame",
            testZeroSizedFrameDoesNotAdjustStack
        },
        {
            "large stack frame alignment",
            testLargeFrameRoundsUpToSixteenByteAlignment
        },
        {
            "integer boundary constants",
            testIntegerBoundaryConstantsAreEmittedExactly
        },
        {
            "boolean constants",
            testBooleanConstantsEmitZeroAndOne
        },
        {
            "multiple function labels",
            testMultipleFunctionsReceiveDistinctLabels
        },
        {
            "output stream failure",
            testOutputStreamFailureIsReported
        }
    };

    int passed = 0;

    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
            ++passed;
        }
        catch (const std::exception& error) {
            std::cerr
                << "[FAIL] "
                << name
                << ": "
                << error.what()
                << '\n';
        }
    }

    std::cout
        << passed
        << '/'
        << tests.size()
        << " tests passed\n";

    return passed == static_cast<int>(tests.size())
        ? 0
        : 1;
}
