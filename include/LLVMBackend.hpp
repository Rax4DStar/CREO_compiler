#pragma once

#include <string>

#include "IR.hpp"

class LLVMBackend {
public:
    [[nodiscard]] std::string generateIR(const IRProgram& program) const;
    void emitObject(const IRProgram& program, const std::string& path) const;
};
