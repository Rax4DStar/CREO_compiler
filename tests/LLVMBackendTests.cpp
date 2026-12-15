#include <functional>
#include <iostream>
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

void testInvalidIRIsRejectedByVerifier() {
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

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"arithmetic and comparisons", testArithmeticAndComparisonsLowerToLLVM},
        {"storage, booleans, calls, and output", testStorageBooleansCallsAndOutputLowerToLLVM},
        {"control flow", testControlFlowLowersToLLVMBranches},
        {"invalid IR validation", testInvalidIRIsRejectedByVerifier}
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
