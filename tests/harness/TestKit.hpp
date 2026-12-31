#pragma once
#include <chrono>
#include <iostream>
#include <vector>
#include <string>
#include <functional>

namespace TestKit {
    struct TestCase {
        std::string name;
        std::function<void()> func;
        double elapsed = 0.0;
        bool passed = false;
    };
    inline std::vector<TestCase>& test_cases() {
        static std::vector<TestCase> vec;
        return vec;
    }
    inline void register_test(const std::string& name, std::function<void()> func) {
        test_cases().push_back({name, func});
    }
    inline void run_all(bool fail_fast = false) {
        std::cout << "Running " << test_cases().size() << " tests" << std::endl;
        for (auto& tc : test_cases()) {
            std::cout << "Test: " << tc.name << " ... ";
            auto start = std::chrono::high_resolution_clock::now();
            try {
                tc.func();
                tc.passed = true;
            } catch (const std::exception& e) {
                tc.passed = false;
                std::cerr << "Exception: " << e.what() << std::endl;
            } catch (...) {
                tc.passed = false;
                std::cerr << "Unknown exception" << std::endl;
            }
            auto end = std::chrono::high_resolution_clock::now();
            tc.elapsed = std::chrono::duration<double>(end - start).count();
            if (tc.passed) {
                std::cout << "PASSED (" << tc.elapsed << "s)" << std::endl;
            } else {
                std::cout << "FAILED (" << tc.elapsed << "s)" << std::endl;
                if (fail_fast) {
                    std::cerr << "Fail-fast enabled, exiting." << std::endl;
                    std::exit(1);
                }
            }
        }
        std::cout << "Test run complete." << std::endl;
    }
}
