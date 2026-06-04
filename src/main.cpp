// main.cpp - entry point for the cxx-ruby interpreter.
#include "interpreter.hpp"
#include "lexer.hpp"
#include "parser.hpp"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace rb;

static int run_source(const std::string& src, const std::string& /*name*/) {
    try {
        Lexer lexer(src);
        auto tokens = lexer.tokenize();
        Parser parser(std::move(tokens));
        auto program = parser.parse_program();
        Interpreter interp;
        interp.run(program);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}

static void repl() {
    Interpreter interp;
    std::string line;
    std::cout << "cxx-ruby REPL (Ctrl-D to exit)\n";
    while (true) {
        std::cout << ">> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (line.empty()) continue;
        try {
            Lexer lexer(line);
            Parser parser(lexer.tokenize());
            auto program = parser.parse_program();
            // Note: the REPL evaluates with a fresh interpreter state each time
            // would lose bindings, so we reuse one interpreter instance.
            interp.run(program);
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
        }
    }
}

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);

    if (argc >= 2) {
        std::string arg = argv[1];
        if (arg == "-e" && argc >= 3) {
            return run_source(argv[2], "-e");
        }
        std::ifstream in(arg);
        if (!in) {
            std::cerr << "cxx-ruby: cannot open file: " << arg << "\n";
            return 1;
        }
        std::stringstream ss;
        ss << in.rdbuf();
        return run_source(ss.str(), arg);
    }

    repl();
    return 0;
}
