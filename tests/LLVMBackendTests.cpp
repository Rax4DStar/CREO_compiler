#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "IR.hpp"
#include "LLVMBackend.hpp"

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void requireContains(const std::string& text, const std::string& value) {
    require(
        text.find(value) != std::string::npos,
        "LLVM IR does not contain expected text: " + value
    );
}

void expectFailure(const IRProgram& program, const std::string& message) {
    bool rejected = false;
    try {
        static_cast<void>(LLVMBackend{}.generateIR(program));
    } catch (const std::exception& error) {
        rejected = std::string(error.what()).find(message) != std::string::npos;
    }
    require(rejected, "expected LLVM backend error containing: " + message);
}

IRProgram makeProgram(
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

void testArithmeticAndComparisonsLowerToLLVM() {
    const IRProgram program = makeProgram({
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%a_initial", .intValue = 17},
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%b_initial", .intValue = 5},
        IRInstruction{.op = IROp::Store, .args = {"%a_initial", "a"}},
        IRInstruction{.op = IROp::Store, .args = {"%b_initial", "b"}},
        IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%a", .args = {"a"}},
        IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%b", .args = {"b"}},
        IRInstruction{.op = IROp::Add, .type = Type::Int, .dst = "%sum", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::Subtract, .type = Type::Int, .dst = "%sub", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::Multiply, .type = Type::Int, .dst = "%mul", .args = {"%sum", "%sub"}},
        IRInstruction{.op = IROp::Divide, .type = Type::Int, .dst = "%div", .args = {"%mul", "%b"}},
        IRInstruction{.op = IROp::Less, .type = Type::Bool, .dst = "%lt", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::LessEqual, .type = Type::Bool, .dst = "%le", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::Greater, .type = Type::Bool, .dst = "%gt", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::GreaterEqual, .type = Type::Bool, .dst = "%ge", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::Equal, .type = Type::Bool, .dst = "%eq", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::NotEqual, .type = Type::Bool, .dst = "%ne", .args = {"%a", "%b"}},
        IRInstruction{.op = IROp::Return, .args = {"%div"}}
    }, {{"a", Type::Int}, {"b", Type::Int}});

    const std::string ir = LLVMBackend{}.generateIR(program);
    requireContains(ir, "define i32 @main()");
    requireContains(ir, "add i32");
    requireContains(ir, "sub i32");
    requireContains(ir, "mul i32");
    requireContains(ir, "sdiv i32");
    requireContains(ir, "icmp slt i32");
    requireContains(ir, "icmp sle i32");
    requireContains(ir, "icmp sgt i32");
    requireContains(ir, "icmp sge i32");
    requireContains(ir, "icmp eq i32");
    requireContains(ir, "icmp ne i32");
}

void testStorageBooleansCallsAndOutputLowerToLLVM() {
    IRFunction helper;
    helper.name = "increment";
    helper.parameters = {{"value", Type::Int}};
    helper.returnType = Type::Int;
    helper.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {
            IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%loaded", .args = {"value"}},
            IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%one", .intValue = 1},
            IRInstruction{.op = IROp::Add, .type = Type::Int, .dst = "%next", .args = {"%loaded", "%one"}},
            IRInstruction{.op = IROp::Return, .args = {"%next"}}
        }
    });
    IRProgram program = makeProgram({
        IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%flag_initial", .boolValue = true},
        IRInstruction{.op = IROp::Store, .args = {"%flag_initial", "flag"}},
        IRInstruction{.op = IROp::Load, .type = Type::Bool, .dst = "%flag", .args = {"flag"}},
        IRInstruction{.op = IROp::Not, .type = Type::Bool, .dst = "%not_flag", .args = {"%flag"}},
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%start", .intValue = 41},
        IRInstruction{.op = IROp::Call, .type = Type::Int, .dst = "%result", .args = {"%start"}, .callee = "increment"},
        IRInstruction{.op = IROp::Call, .type = Type::Void, .args = {"%result"}, .callee = "out"},
        IRInstruction{.op = IROp::Return, .args = {"%result"}}
    });
    program.functions[0].locals.push_back({"flag", Type::Bool});
    program.functions.push_back(std::move(helper));

    const std::string ir = LLVMBackend{}.generateIR(program);
    requireContains(ir, "alloca i32");
    requireContains(ir, "alloca i1");
    requireContains(ir, "xor i1");
    requireContains(ir, "call i32 @increment(i32");
    requireContains(ir, "call void @out(i32");
    requireContains(ir, "call i32 (ptr, ...) @printf");
}

void testControlFlowLowersToLLVMBranches() {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{
            .name = "entry",
            .instructions = {
                IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%condition", .boolValue = true},
                IRInstruction{.op = IROp::Branch, .args = {"%condition"}, .trueTarget = "yes", .falseTarget = "no"}
            }
        },
        IRBlock{
            .name = "yes",
            .instructions = {
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%yes", .intValue = 1},
                IRInstruction{.op = IROp::Return, .args = {"%yes"}}
            }
        },
        IRBlock{
            .name = "no",
            .instructions = {
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%no", .intValue = 0},
                IRInstruction{.op = IROp::Return, .args = {"%no"}}
            }
        }
    };
    IRProgram program;
    program.functions.push_back(std::move(main));

    const std::string ir = LLVMBackend{}.generateIR(program);
    requireContains(ir, "br i1");
    requireContains(ir, "label %yes");
    requireContains(ir, "label %no");
}

void testUnknownBranchTargetsAreRejected() {
    const IRProgram program = makeProgram({
        IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%condition", .boolValue = true},
        IRInstruction{.op = IROp::Branch, .args = {"%condition"}, .trueTarget = "missing", .falseTarget = "missing"}
    });
    bool rejected = false;
    try {
        static_cast<void>(LLVMBackend{}.generateIR(program));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, "invalid branch targets should be rejected");
}

void testLLVMVerifierRejectsUnterminatedBlocks() {
    bool rejected = false;
    try {
        static_cast<void>(LLVMBackend{}.generateIR(makeProgram({})));
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("invalid generated module") != std::string::npos;
    }
    require(rejected, "LLVM verifier should reject blocks without terminators");
}

void testIntegerBoundariesAndBooleanBranchValues() {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{
            .name = "entry",
            .instructions = {
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%min", .intValue = std::numeric_limits<int>::min()},
                IRInstruction{.op = IROp::Call, .type = Type::Void, .args = {"%min"}, .callee = "out"},
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%max", .intValue = std::numeric_limits<int>::max()},
                IRInstruction{.op = IROp::Call, .type = Type::Void, .args = {"%max"}, .callee = "out"},
                IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%false", .boolValue = false},
                IRInstruction{.op = IROp::Branch, .args = {"%false"}, .trueTarget = "true_path", .falseTarget = "false_path"}
            }
        },
        IRBlock{
            .name = "true_path",
            .instructions = {
                IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%true", .boolValue = true},
                IRInstruction{.op = IROp::Branch, .args = {"%true"}, .trueTarget = "one", .falseTarget = "two"}
            }
        },
        IRBlock{.name = "false_path", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%zero", .intValue = 0}, IRInstruction{.op = IROp::Return, .args = {"%zero"}}}},
        IRBlock{.name = "one", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%one", .intValue = 1}, IRInstruction{.op = IROp::Return, .args = {"%one"}}}},
        IRBlock{.name = "two", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%two", .intValue = 2}, IRInstruction{.op = IROp::Return, .args = {"%two"}}}}
    };
    IRProgram program;
    program.functions.push_back(std::move(main));

    const std::string ir = LLVMBackend{}.generateIR(program);
    requireContains(ir, "i32 -2147483648");
    requireContains(ir, "i32 2147483647");
    requireContains(ir, "br i1 false");
    requireContains(ir, "br i1 true");
}

void testLoopBackEdgeAndMultipleBlocks() {
    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{
            .name = "entry",
            .instructions = {
                IRInstruction{.op = IROp::Jump, .target = "loop"}
            }
        },
        IRBlock{
            .name = "loop",
            .instructions = {
                IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%again", .boolValue = false},
                IRInstruction{.op = IROp::Branch, .args = {"%again"}, .trueTarget = "loop", .falseTarget = "exit"}
            }
        },
        IRBlock{
            .name = "exit",
            .instructions = {
                IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%zero", .intValue = 0},
                IRInstruction{.op = IROp::Return, .args = {"%zero"}}
            }
        }
    };
    IRProgram program;
    program.functions.push_back(std::move(main));

    const std::string ir = LLVMBackend{}.generateIR(program);
    requireContains(ir, "br label %loop");
    requireContains(ir, "label %exit");
}

void testNoMainAndInvalidFunctionTypesAreRejected() {
    IRFunction helper;
    helper.name = "helper";
    helper.returnType = Type::Void;
    helper.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {IRInstruction{.op = IROp::Return}}
    });
    IRProgram noMain;
    noMain.functions.push_back(helper);
    expectFailure(noMain, "no main function");

    IRFunction invalidMain;
    invalidMain.name = "main";
    invalidMain.returnType = Type::Int;
    invalidMain.locals = {{"bad", Type::Void}};
    invalidMain.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%zero", .intValue = 0}, IRInstruction{.op = IROp::Return, .args = {"%zero"}}}
    });
    IRProgram invalidLocal;
    invalidLocal.functions.push_back(std::move(invalidMain));
    expectFailure(invalidLocal, "invalid type");

    IRProgram duplicateLocals = makeProgram(
        {IRInstruction{.op = IROp::Return, .args = {"%zero"}}},
        {{"value", Type::Int}, {"value", Type::Bool}}
    );
    expectFailure(duplicateLocals, "duplicate storage name 'value'");
}

void testMalformedReferencesAndCallSignaturesAreRejected() {
    expectFailure(
        makeProgram({IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%value", .args = {"missing"}}}),
        "unknown local or parameter 'missing'"
    );
    expectFailure(
        makeProgram({IRInstruction{.op = IROp::Store, .args = {"%missing", "local"}}}, {{"local", Type::Int}}),
        "unknown IR value '%missing'"
    );
    expectFailure(
        makeProgram({IRInstruction{.op = IROp::Call, .type = Type::Int, .dst = "%value", .callee = "missing"}, IRInstruction{.op = IROp::Return, .args = {"%value"}}}),
        "unknown function 'missing'"
    );

    IRFunction takesInt;
    takesInt.name = "takes_int";
    takesInt.parameters = {{"value", Type::Int}};
    takesInt.returnType = Type::Int;
    takesInt.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {
            IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%value", .args = {"value"}},
            IRInstruction{.op = IROp::Return, .args = {"%value"}}
        }
    });
    IRProgram wrongArity = makeProgram({
        IRInstruction{.op = IROp::Call, .type = Type::Int, .dst = "%result", .callee = "takes_int"},
        IRInstruction{.op = IROp::Return, .args = {"%result"}}
    });
    wrongArity.functions.push_back(std::move(takesInt));
    expectFailure(wrongArity, "wrong argument count");

    IRProgram badBranchCondition = makeProgram({
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%condition", .intValue = 1},
        IRInstruction{.op = IROp::Branch, .args = {"%condition"}, .trueTarget = "entry", .falseTarget = "entry"}
    });
    expectFailure(badBranchCondition, "branch condition has an incompatible type");

    expectFailure(
        makeProgram({IRInstruction{.op = IROp::Load, .type = Type::Int, .dst = "%value", .args = {"local", "extra"}}}, {{"local", Type::Int}}),
        "expects 1 argument(s), got 2"
    );

    IRFunction takesBool;
    takesBool.name = "takes_bool";
    takesBool.parameters = {{"value", Type::Bool}};
    takesBool.returnType = Type::Int;
    takesBool.blocks.push_back(IRBlock{
        .name = "entry",
        .instructions = {
            IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%zero", .intValue = 0},
            IRInstruction{.op = IROp::Return, .args = {"%zero"}}
        }
    });
    IRProgram wrongType = makeProgram({
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%value", .intValue = 1},
        IRInstruction{.op = IROp::Call, .type = Type::Int, .dst = "%result", .args = {"%value"}, .callee = "takes_bool"},
        IRInstruction{.op = IROp::Return, .args = {"%result"}}
    });
    wrongType.functions.push_back(std::move(takesBool));
    expectFailure(wrongType, "function argument has an incompatible type");

    expectFailure(
        makeProgram({
            IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%value", .boolValue = true},
            IRInstruction{.op = IROp::Store, .args = {"%value", "local"}},
            IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%result", .intValue = 0},
            IRInstruction{.op = IROp::Return, .args = {"%result"}}
        }, {{"local", Type::Int}}),
        "stored value has an incompatible type"
    );

    expectFailure(
        makeProgram({
            IRInstruction{.op = IROp::ConstBool, .type = Type::Bool, .dst = "%value", .boolValue = true},
            IRInstruction{.op = IROp::Add, .type = Type::Int, .dst = "%result", .args = {"%value", "%value"}}
        }),
        "arithmetic operand has an incompatible type"
    );
}

void testDuplicateFunctionsAndBlocksAreRejected() {
    IRProgram duplicateFunctions = makeProgram({IRInstruction{.op = IROp::Return}});
    duplicateFunctions.functions.push_back(duplicateFunctions.functions.front());
    expectFailure(duplicateFunctions, "duplicate or reserved function 'main'");

    IRFunction main;
    main.name = "main";
    main.returnType = Type::Int;
    main.blocks = {
        IRBlock{.name = "entry", .instructions = {IRInstruction{.op = IROp::Return, .args = {"%value"}}}},
        IRBlock{.name = "entry", .instructions = {IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%value", .intValue = 0}}}
    };
    IRProgram duplicateBlocks;
    duplicateBlocks.functions.push_back(std::move(main));
    expectFailure(duplicateBlocks, "duplicate block 'entry'");
}

void testBackendCanBeReusedAndObjectOpenErrorsAreReported() {
    const IRProgram program = makeProgram({
        IRInstruction{.op = IROp::ConstInt, .type = Type::Int, .dst = "%value", .intValue = 5},
        IRInstruction{.op = IROp::Return, .args = {"%value"}}
    });
    LLVMBackend backend;
    const std::string first = backend.generateIR(program);
    const std::string second = backend.generateIR(program);
    require(first == second, "reusing a backend instance should produce stable IR");

    bool rejected = false;
    try {
        backend.emitObject(program, "/dev/null/creo-invalid-output.o");
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("could not open object file") != std::string::npos;
    }
    require(rejected, "object output failures should be reported");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"arithmetic and comparisons", testArithmeticAndComparisonsLowerToLLVM},
        {"storage, booleans, calls, and output", testStorageBooleansCallsAndOutputLowerToLLVM},
        {"control flow", testControlFlowLowersToLLVMBranches},
        {"unknown branch targets", testUnknownBranchTargetsAreRejected},
        {"LLVM verifier", testLLVMVerifierRejectsUnterminatedBlocks},
        {"integer and boolean edges", testIntegerBoundariesAndBooleanBranchValues},
        {"loop back edge", testLoopBackEdgeAndMultipleBlocks},
        {"main and function type validation", testNoMainAndInvalidFunctionTypesAreRejected},
        {"invalid references and calls", testMalformedReferencesAndCallSignaturesAreRejected},
        {"duplicate functions and blocks", testDuplicateFunctionsAndBlocksAreRejected},
        {"backend reuse and object errors", testBackendCanBeReusedAndObjectOpenErrorsAreReported}
    };
    int passed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
            ++passed;
        } catch (const std::exception& error) {
            std::cerr << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << passed << '/' << tests.size() << " tests passed\n";
    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
