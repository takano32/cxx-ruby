// parser.hpp - Recursive-descent / Pratt parser producing the AST.
#pragma once

#include "ast.hpp"
#include "lexer.hpp"

#include <string>
#include <vector>

namespace rb {

class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : toks_(std::move(tokens)) {}
    NodePtr parse_program();

private:
    std::vector<Token> toks_;
    std::size_t pos_ = 0;

    const Token& cur() const { return toks_[pos_]; }
    const Token& peek(int off = 0) const {
        std::size_t i = pos_ + off;
        return i < toks_.size() ? toks_[i] : toks_.back();
    }
    const Token& advance() { return toks_[pos_++]; }
    bool is(Tok t) const { return cur().type == t; }
    bool is_op(const char* s) const { return cur().type == Tok::Op && cur().text == s; }
    bool is_kw(const char* s) const { return cur().type == Tok::Keyword && cur().text == s; }
    bool accept_op(const char* s) { if (is_op(s)) { advance(); return true; } return false; }
    bool accept_kw(const char* s) { if (is_kw(s)) { advance(); return true; } return false; }
    void expect_op(const char* s);
    void expect_kw(const char* s);
    [[noreturn]] void error(const std::string& msg);

    void skip_newlines();
    void skip_terminators();   // newlines and semicolons
    bool at_block_end() const; // end / else / elsif / when / rescue / ensure / eof

    // Grammar
    NodePtr parse_body(const std::vector<std::string>& terminators);
    NodePtr parse_stmt();
    NodePtr parse_expr_stmt();
    NodePtr parse_expression();
    NodePtr parse_assignment();
    NodePtr parse_ternary();
    NodePtr parse_range();
    NodePtr parse_or();
    NodePtr parse_and();
    NodePtr parse_not();
    NodePtr parse_defined();
    NodePtr parse_equality();
    NodePtr parse_comparison();
    NodePtr parse_bitor();
    NodePtr parse_bitand();
    NodePtr parse_shift();
    NodePtr parse_additive();
    NodePtr parse_multiplicative();
    NodePtr parse_unary();
    NodePtr parse_power();
    NodePtr parse_postfix();
    NodePtr parse_primary();

    NodePtr parse_if(bool is_unless);
    NodePtr parse_while(bool is_until);
    NodePtr parse_for();
    NodePtr parse_case();
    NodePtr parse_def();
    NodePtr parse_class(bool is_module);
    NodePtr parse_begin();
    NodePtr parse_array();
    NodePtr parse_hash();

    std::vector<Param> parse_params(bool parenthesized);
    // Parse call arguments after a method name; fills splat flags / block pass.
    void parse_call_args(MethodCall& call, bool parenthesized);
    void maybe_parse_block(MethodCall& call);
    bool starts_command_arg() const; // can the current token begin a paren-less arg?

    NodePtr finish_assignment(NodePtr target);
};

} // namespace rb
