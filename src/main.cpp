#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "IR.hpp"
#include "IRGenerator.hpp"
#include "IRPrinter.hpp"
#include "LLVMBackend.hpp"
#include "Lexer.hpp"
#include "Parser.hpp"
#include "SemanticAnalyser.hpp"
#include "Token.hpp"

/**
 * Usage:
 * ./creo_compiler <source_file.creo> <output_file.o|output_file.ll>
 */
int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::cerr
            << "Usage: " << argv[0]
            << " <source_file.creo> <output_file.o|output_file.ll>\n";

        return 1;
    }

    std::ifstream inputFile(
        argv[1],
        std::ios::binary
    );

    if (!inputFile) {
        std::cerr
            << "Error: could not open source file '"
            << argv[1]
            << "'\n";

        return 1;
    }

    std::ostringstream sourceBuffer;
    sourceBuffer << inputFile.rdbuf();

    if (inputFile.bad()) {
        std::cerr
            << "Error: failed while reading source file '"
            << argv[1]
            << "'\n";

        return 1;
    }

    try {
        Lexer lexer(sourceBuffer.str());
        std::vector<Token> tokens = lexer.tokenise();

        Parser parser(std::move(tokens));
        std::unique_ptr<ProgramNode> ast =
            parser.parseProgram();

        SemanticAnalyser analyser;
        analyser.analyze(*ast);

        IRGenerator irGenerator;
        IRProgram ir = irGenerator.generate(*ast);

        std::cout
            << "--- Intermediate Representation ---\n";
        dumpIR(std::cout, ir);
        std::cout
            << "-----------------------------------\n";

        LLVMBackend backend;
        if (std::filesystem::path(argv[2]).extension() == ".ll") {
            std::ofstream irFile(
                argv[2],
                std::ios::binary | std::ios::trunc
            );
            if (!irFile) {
                throw std::runtime_error(
                    "could not open LLVM IR output file '" +
                    std::string(argv[2]) + "'"
                );
            }
            irFile << backend.generateIR(ir);
            if (!irFile) {
                throw std::runtime_error(
                    "failed while writing LLVM IR output file '" +
                    std::string(argv[2]) + "'"
                );
            }
            std::cout << "LLVM IR written to " << argv[2] << '\n';
        } else {
            backend.emitObject(ir, argv[2]);
            std::cout << "Object file written to " << argv[2] << '\n';
        }
    }
    catch (const std::exception& error) {
        std::cerr
            << "Compilation error: "
            << error.what()
            << '\n';

        return 1;
    }

    return 0;
}
