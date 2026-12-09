// Phase Two, first ticket (signed off 2026-12-08): prove HavelEngine
// works from an arbitrary embedding host - no HavelLangStubs, no C API,
// no compositor. Links libhavel_core.a + libhavel_runtime.a +
// libhavel_compiler.a directly.
//
// Embedding recipe follows havel's own non-havel embed (src/havel-dap):
// register the source compiler hook, then initializeMinimal + execute.
//
// Expected output: "embed test PASS"
// Passes when the binary exits 0.
#include "havel-lang/runtime/HavelEngine.hpp"
#include "havel-lang/compiler/core/SourceModuleCompilerHook.hpp"
#include "havel-lang/core/Value.hpp"

#include <iostream>
#include <string>

int main() {
    try {
        havel::compiler::registerSourceModuleCompilerHook();

        havel::HavelEngine engine;
        engine.initializeMinimal();

        // Bare expression: execute() returns the last expression value
        // (print(...) is a statement whose value is discarded).
        havel::core::Value result = engine.execute("1 + 1");

        if (!result.isNumber() || result.toString() != "2") {
            std::cerr << "embed test FAIL: expected number 2, got \""
                      << result.toString() << "\"" << std::endl;
            return 1;
        }
        std::cout << "embed test PASS" << std::endl;
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "embed test FAIL: exception: " << e.what() << std::endl;
        return 1;
    }
}
