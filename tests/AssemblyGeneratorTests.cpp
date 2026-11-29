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
    const IRProgram program = makeMainProgram({
        IRInstruction{.op = static_cast<IROp>(999)},
        IRInstruction{.op = IROp::Return}
    });
    expectGenerationFailure(program, "not supported");
}

void testComparisonsAndConditionalBranches() {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{
            .name = "entry",
            .instructions = {
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%left", .intValue = 4},
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%right", .intValue = 9},
                IRInstruction{.op = IROp::Less, .type = Type::Bool, .dst = "%lt", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::LessEqual, .type = Type::Bool, .dst = "%le", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::Greater, .type = Type::Bool, .dst = "%gt", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::GreaterEqual, .type = Type::Bool, .dst = "%ge", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::Equal, .type = Type::Bool, .dst = "%eq", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::NotEqual, .type = Type::Bool, .dst = "%ne", .args = {"%left", "%right"}},
                IRInstruction{.op = IROp::Branch, .args = {"%lt"}, .trueTarget = "yes", .falseTarget = "no"}
            }
        },
        IRBlock{.name = "yes", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%yes", .intValue = 1}, IRInstruction{.op = IROp::Return, .args = {"%yes"}}}},
        IRBlock{.name = "no", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%no", .intValue = 0}, IRInstruction{.op = IROp::Return, .args = {"%no"}}}}
    };
    IRProgram program;
    program.functions.push_back(std::move(main));

    const std::string assembly = generateAssembly(program);
    for (const std::string fragment : {"setl al", "setle al", "setg al", "setge al", "sete al", "setne al"}) {
        requireContains(assembly, fragment);
    }
    requireContains(assembly, "jne .L_main_yes");
    requireContains(assembly, "jmp .L_main_no");
}

void testJumpAndLoopBackEdge() {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{.name = "entry", .instructions = {IRInstruction{.op = IROp::Jump, .target = "loop"}}},
        IRBlock{.name = "loop", .instructions = {IRInstruction{.op = IROp::Jump, .target = "exit"}}},
        IRBlock{.name = "exit", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%result", .intValue = 0}, IRInstruction{.op = IROp::Return, .args = {"%result"}}}}
    };
    IRProgram program;
    program.functions.push_back(std::move(main));
    const std::string assembly = generateAssembly(program);
    requireContains(assembly, "jmp .L_main_loop");
    requireContains(assembly, "jmp .L_main_exit");
}

void testCallArityAndInvalidTargetsAreRejected() {
    IRFunction helper;
    helper.name = "helper";
    helper.parameters = {{"value", Type::Int}};
    helper.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {IRInstruction{.op = IROp::Return}}
    });
    IRProgram wrongArity = makeMainProgram({
        IRInstruction{.op = IROp::Call, .type = Type::Void, .callee = "helper"},
        IRInstruction{.op = IROp::Return}
    });
    wrongArity.functions.push_back(helper);
    expectGenerationFailure(wrongArity, "expects 1 argument(s), got 0");

    expectGenerationFailure(
        makeMainProgram({
            IRInstruction{.op = IROp::Jump, .target = "missing"}
        }),
        "unknown block target 'missing'"
    );
}

void testParametersAndFunctionCalls() {
    IRFunction add;
    add.name = "add";
    add.returnType = Type::Int;
    add.parameters = {{"left", Type::Int}, {"right", Type::Int}};
    add.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {
            IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%left", .args = {"left"}},
            IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%right", .args = {"right"}},
            IRInstruction{.op = IROp::Add, .type = Type::Int, .dst = "%sum", .args = {"%left", "%right"}},
            IRInstruction{.op = IROp::Return, .args = {"%sum"}}
        }
    });
    IRProgram program = makeMainProgram({
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%a", .intValue = 20},
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%b", .intValue = 22},
        IRInstruction{.op = IROp::Call, .type = Type::Int, .dst = "%result", .args = {"%a", "%b"}, .callee = "add"},
        IRInstruction{.op = IROp::Call, .type = Type::Void, .args = {"%result"}, .callee = "out"},
        IRInstruction{.op = IROp::Return, .args = {"%result"}}
    });
    program.functions.push_back(std::move(add));

    const std::string assembly = generateAssembly(program);
    requireContains(assembly, "mov eax, edi");
    requireContains(assembly, "mov dword [rbp - 4], eax");
    requireContains(assembly, "mov edi, dword [rbp - 4]");
    requireContains(assembly, "mov esi, dword [rbp - 8]");
    requireContains(assembly, "call creo_add");
    requireContains(assembly, "call creo_out");
    requireContains(assembly, "creo_out:");
    requireContains(assembly, "mov dword [rbp - 12], eax");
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

    const std::size_t mainStart = assembly.find("creo_main:");
    const std::size_t runtimeStart = assembly.find("creo_out:");
    require(mainStart != std::string::npos, "main function label is missing");
    const std::string mainAssembly = assembly.substr(
        mainStart,
        runtimeStart - mainStart
    );
    requireNotContains(mainAssembly, "sub rsp,");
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
            "parameters and function calls",
            testParametersAndFunctionCalls
        },
        {
            "comparisons and conditional branches",
            testComparisonsAndConditionalBranches
        },
        {
            "jumps and loop back edges",
            testJumpAndLoopBackEdge
        },
        {
            "call arity and invalid targets",
            testCallArityAndInvalidTargetsAreRejected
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
