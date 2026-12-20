cmake_minimum_required(VERSION 3.26)

project(creo LANGUAGES CXX)

find_package(zstd CONFIG REQUIRED)
find_package(LLVM REQUIRED CONFIG)
message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

file(GLOB SOURCES "src/*.cpp")
list(REMOVE_ITEM SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

add_library(creo_frontend ${SOURCES})

target_include_directories(creo_frontend
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(creo_frontend SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_options(creo_frontend PRIVATE ${LLVM_DEFINITIONS_LIST})
llvm_map_components_to_libnames(CREO_LLVM_LIBS core support native nativecodegen)
target_link_libraries(creo_frontend PUBLIC ${CREO_LLVM_LIBS})

add_executable(creo_compiler src/main.cpp)

target_link_libraries(creo_compiler
    PRIVATE
        creo_frontend
)

option(BUILD_TESTING "Build the creo tests" ON)

if(BUILD_TESTING)
    enable_testing()

    add_executable(parser_tests tests/ParserTests.cpp)

    add_executable(semantic_tests
        tests/SemanticAnalyserTests.cpp
    )

    add_executable(ir_generator_tests
        tests/IRGeneratorTests.cpp
    )

    add_executable(llvm_backend_tests
        tests/LLVMBackendTests.cpp
    )

    target_include_directories(parser_tests PRIVATE include)
    target_link_libraries(parser_tests PRIVATE creo_frontend)
    target_link_libraries(semantic_tests PRIVATE creo_frontend)
    target_link_libraries(ir_generator_tests PRIVATE creo_frontend)
    target_link_libraries(llvm_backend_tests PRIVATE creo_frontend)

    add_test(
        NAME parser_tests
        COMMAND parser_tests
    )

    add_test(
        NAME semantic_tests
        COMMAND semantic_tests
    )

    add_test(
        NAME ir_generator_tests
        COMMAND ir_generator_tests
    )

    add_test(
        NAME llvm_backend_tests
        COMMAND llvm_backend_tests
    )

    set(CREO_NATIVE_LINKER ${CMAKE_CXX_COMPILER})

    add_test(
        NAME backend_llvm_object_smoke
        COMMAND
            bash
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_backend_smoke_test.sh
            $<TARGET_FILE:creo_compiler>
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-4.creo
            ${CMAKE_CURRENT_BINARY_DIR}/backend-smoke
            ${CREO_NATIVE_LINKER}
            42
    )

    add_test(
        NAME backend_llvm_control_flow_and_calls
        COMMAND
            bash
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_backend_smoke_test.sh
            $<TARGET_FILE:creo_compiler>
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-2.creo
            ${CMAKE_CURRENT_BINARY_DIR}/backend-control-flow
            ${CREO_NATIVE_LINKER}
            0
            "55"
    )

    add_test(
        NAME backend_llvm_stack_arguments
        COMMAND
            bash
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_backend_smoke_test.sh
            $<TARGET_FILE:creo_compiler>
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-calls.creo
            ${CMAKE_CURRENT_BINARY_DIR}/backend-stack-arguments
            ${CREO_NATIVE_LINKER}
            28
            "28\n-7\n0"
    )

    add_test(
        NAME backend_llvm_logic_and_for_loop_control
        COMMAND
            bash
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_backend_smoke_test.sh
            $<TARGET_FILE:creo_compiler>
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-logic-loops.creo
            ${CMAKE_CURRENT_BINARY_DIR}/backend-logic-loops
            ${CREO_NATIVE_LINKER}
            9
    )

    add_test(
        NAME backend_llvm_floating_point
        COMMAND
            bash
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_backend_smoke_test.sh
            $<TARGET_FILE:creo_compiler>
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-floats.creo
            ${CMAKE_CURRENT_BINARY_DIR}/backend-floats
            ${CREO_NATIVE_LINKER}
            0
            "1\n2"
    )
endif()
