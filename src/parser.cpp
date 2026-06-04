// parser.cpp - Parser implementation.
#include "parser.hpp"

#include <stdexcept>

namespace rb {

template <class T>
static std::shared_ptr<T> mk(int line) {
    auto n = std::make_shared<T>();
    n->line = line;
    return n;
}

void Parser::error(const std::string& msg) {
    throw std::runtime_error("Parse error (line " + std::to_string(cur().line) +
                             "): " + msg + " near '" + cur().text + "'");
}

void Parser::expect_op(const char* s) {
    if (!accept_op(s)) error(std::string("expected '") + s + "'");
}
void Parser::expect_kw(const char* s) {
    if (!accept_kw(s)) error(std::string("expected keyword '") + s + "'");
}

void Parser::skip_newlines() {
    while (is(Tok::Newline)) advance();
}
void Parser::skip_terminators() {
    while (is(Tok::Newline)) advance();
}

bool Parser::at_block_end() const {
    if (is(Tok::Eof)) return true;
    if (cur().type == Tok::Keyword) {
        const std::string& t = cur().text;
        return t == "end" || t == "else" || t == "elsif" || t == "when" ||
               t == "rescue" || t == "ensure" || t == "then" || t == "in";
    }
    if (is_op("}")) return true;
    return false;
}

NodePtr Parser::parse_program() {
    auto body = mk<Body>(0);
    skip_terminators();
    while (!is(Tok::Eof)) {
        body->stmts.push_back(parse_stmt());
        skip_terminators();
    }
    return body;
}

NodePtr Parser::parse_body(const std::vector<std::string>& terminators) {
    auto body = mk<Body>(cur().line);
    skip_terminators();
    auto is_terminator = [&]() {
        if (is(Tok::Eof)) return true;
        if (cur().type == Tok::Keyword)
            for (auto& t : terminators) if (cur().text == t) return true;
        if (is_op("}")) for (auto& t : terminators) if (t == "}") return true;
        return false;
    };
    while (!is_terminator()) {
        body->stmts.push_back(parse_stmt());
        skip_terminators();
    }
    return body;
}

// A statement is an expression optionally followed by a modifier (if/unless/while/until).
NodePtr Parser::parse_stmt() {
    NodePtr e = parse_expr_stmt();
    while (cur().type == Tok::Keyword) {
        const std::string& kw = cur().text;
        if (kw == "if" || kw == "unless") {
            int line = cur().line;
            advance();
            NodePtr cond = parse_expression();
            auto node = mk<IfNode>(line);
            auto then_body = mk<Body>(line);
            then_body->stmts.push_back(e);
            if (kw == "unless") {
                auto notc = mk<NotOp>(line); notc->operand = cond;
                node->cond = notc;
            } else node->cond = cond;
            node->then_body = then_body;
            e = node;
        } else if (kw == "while" || kw == "until") {
            int line = cur().line;
            advance();
            NodePtr cond = parse_expression();
            auto node = mk<WhileNode>(line);
            node->until = (kw == "until");
            auto b = mk<Body>(line);
            b->stmts.push_back(e);
            node->cond = cond;
            node->body = b;
            e = node;
        } else break;
    }
    return e;
}

NodePtr Parser::parse_expr_stmt() {
    if (is_kw("return")) {
        int line = cur().line; advance();
        auto n = mk<ReturnNode>(line);
        if (!is(Tok::Newline) && !at_block_end() && !is(Tok::Eof) && !is_kw("if") && !is_kw("unless"))
            n->value = parse_expression();
        return n;
    }
    if (is_kw("break")) {
        int line = cur().line; advance();
        auto n = mk<BreakNode>(line);
        if (!is(Tok::Newline) && !at_block_end() && !is(Tok::Eof) && !is_kw("if") && !is_kw("unless"))
            n->value = parse_expression();
        return n;
    }
    if (is_kw("next")) {
        int line = cur().line; advance();
        auto n = mk<NextNode>(line);
        if (!is(Tok::Newline) && !at_block_end() && !is(Tok::Eof) && !is_kw("if") && !is_kw("unless"))
            n->value = parse_expression();
        return n;
    }
    return parse_expression();
}

NodePtr Parser::parse_expression() {
    return parse_assignment();
}

// Handle `and` / `or` keywords as low-precedence logical operators by wrapping.
NodePtr Parser::parse_assignment() {
    NodePtr lhs = parse_ternary();

    // Multiple assignment: a, b = ...
    if (is_op(",") &&
        (std::dynamic_pointer_cast<VarRef>(lhs) || std::dynamic_pointer_cast<IndexGet>(lhs))) {
        // Lookahead to see if there is an '=' before a newline at this depth.
        std::size_t save = pos_;
        std::vector<NodePtr> targets{lhs};
        int splat_index = -1;
        while (is_op(",")) {
            advance();
            if (is_op("*")) { advance(); splat_index = int(targets.size()); }
            if (is_op("=")) break; // trailing comma form
            targets.push_back(parse_ternary());
        }
        if (is_op("=")) {
            advance();
            auto node = mk<MultiAssign>(lhs->line);
            node->targets = targets;
            node->splat_index = splat_index;
            node->values.push_back(parse_ternary());
            while (is_op(",")) { advance(); node->values.push_back(parse_ternary()); }
            return node;
        }
        pos_ = save;
    }

    if (is_op("=")) {
        advance();
        skip_newlines();
        auto node = mk<Assign>(lhs->line);
        node->target = lhs;
        node->value = parse_assignment();
        return node;
    }
    static const char* opassigns[] = {"+=","-=","*=","/=","%=","**=","||=","&&=","|=","&=","^=","<<="};
    for (const char* oa : opassigns) {
        if (is_op(oa)) {
            advance();
            skip_newlines();
            auto node = mk<OpAssign>(lhs->line);
            node->target = lhs;
            node->op = std::string(oa, std::char_traits<char>::length(oa) - 1); // strip '='
            node->value = parse_assignment();
            return node;
        }
    }
    return lhs;
}

NodePtr Parser::parse_ternary() {
    NodePtr cond = parse_range();
    if (is_op("?")) {
        int line = cur().line; advance();
        skip_newlines();
        NodePtr t = parse_ternary();
        skip_newlines();
        expect_op(":");
        skip_newlines();
        NodePtr f = parse_ternary();
        auto node = mk<IfNode>(line);
        node->cond = cond; node->then_body = t; node->else_body = f;
        return node;
    }
    return cond;
}

NodePtr Parser::parse_range() {
    NodePtr lhs = parse_or();
    if (is_op("..") || is_op("...")) {
        bool excl = cur().text == "...";
        int line = cur().line; advance();
        auto node = mk<RangeLit>(line);
        node->lo = lhs;
        node->exclusive = excl;
        node->hi = parse_or();
        return node;
    }
    return lhs;
}

NodePtr Parser::parse_or() {
    NodePtr lhs = parse_and();
    while (is_op("||") || is_kw("or")) {
        int line = cur().line; advance(); skip_newlines();
        auto node = mk<LogicalOp>(line);
        node->is_and = false; node->lhs = lhs; node->rhs = parse_and();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_and() {
    NodePtr lhs = parse_not();
    while (is_op("&&") || is_kw("and")) {
        int line = cur().line; advance(); skip_newlines();
        auto node = mk<LogicalOp>(line);
        node->is_and = true; node->lhs = lhs; node->rhs = parse_not();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_not() {
    if (is_kw("not") || is_op("!")) {
        int line = cur().line; advance();
        auto node = mk<NotOp>(line);
        node->operand = parse_not();
        return node;
    }
    return parse_equality();
}

NodePtr Parser::parse_equality() {
    NodePtr lhs = parse_comparison();
    while (is_op("==") || is_op("!=") || is_op("===") || is_op("<=>") || is_op("=~")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_comparison();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_comparison() {
    NodePtr lhs = parse_bitor();
    while (is_op("<") || is_op(">") || is_op("<=") || is_op(">=")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_bitor();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_bitor() {
    NodePtr lhs = parse_bitand();
    while (is_op("|") || is_op("^")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_bitand();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_bitand() {
    NodePtr lhs = parse_shift();
    while (is_op("&")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_shift();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_shift() {
    NodePtr lhs = parse_additive();
    while (is_op("<<") || is_op(">>")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_additive();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_additive() {
    NodePtr lhs = parse_multiplicative();
    while (is_op("+") || is_op("-")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_multiplicative();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_multiplicative() {
    NodePtr lhs = parse_unary();
    while (is_op("*") || is_op("/") || is_op("%")) {
        std::string op = cur().text; int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = op; node->lhs = lhs; node->rhs = parse_unary();
        lhs = node;
    }
    return lhs;
}

NodePtr Parser::parse_unary() {
    if (is_op("-") || is_op("+") || is_op("~")) {
        std::string op = cur().text; int line = cur().line; advance();
        auto node = mk<UnaryOp>(line);
        node->op = op; node->operand = parse_unary();
        return node;
    }
    return parse_power();
}

NodePtr Parser::parse_power() {
    NodePtr lhs = parse_postfix();
    if (is_op("**")) {
        int line = cur().line; advance(); skip_newlines();
        auto node = mk<BinaryOp>(line);
        node->op = "**"; node->lhs = lhs; node->rhs = parse_unary(); // right assoc
        return node;
    }
    return lhs;
}

NodePtr Parser::parse_postfix() {
    NodePtr expr = parse_primary();
    for (;;) {
        if (is_op(".") || is_op("&.") || is_op("::")) {
            bool safe = cur().text == "&.";
            bool scope = cur().text == "::";
            int line = cur().line;
            advance();
            // Constant scope access  Foo::Bar
            if (scope && cur().type == Tok::Constant && !(peek(1).type == Tok::Op && peek(1).text == "(")) {
                auto vr = mk<VarRef>(line);
                vr->kind = VarKind::Constant;
                vr->name = advance().text;
                // model as method-like constant fetch on recv
                auto call = mk<MethodCall>(line);
                call->recv = expr;
                call->name = "::" + vr->name; // interpreter resolves constant on class
                expr = call;
                continue;
            }
            std::string name;
            if (cur().type == Tok::Ident || cur().type == Tok::Constant || cur().type == Tok::Keyword)
                name = advance().text;
            else if (cur().type == Tok::Op) name = advance().text; // operator method
            else error("expected method name after '.'");
            auto call = mk<MethodCall>(line);
            call->recv = expr;
            call->name = name;
            call->safe_nav = safe;
            // setter:  obj.attr = value
            if (is_op("=") && !(peek(1).type==Tok::Op && peek(1).text=="=")) {
                advance();
                call->name = name + "=";
                call->args.push_back(parse_expression());
                call->arg_splat.push_back(false);
                expr = call;
                continue;
            }
            if (is_op("(") && !cur().space_before) {
                advance();
                parse_call_args(*call, true);
                expect_op(")");
            } else if (starts_command_arg()) {
                parse_call_args(*call, false);
            }
            maybe_parse_block(*call);
            expr = call;
        } else if (is_op("[") && !cur().space_before) {
            int line = cur().line;
            advance();
            auto idx = mk<IndexGet>(line);
            idx->recv = expr;
            skip_newlines();
            if (!is_op("]")) {
                idx->args.push_back(parse_expression());
                while (is_op(",")) { advance(); skip_newlines(); idx->args.push_back(parse_expression()); }
            }
            skip_newlines();
            expect_op("]");
            expr = idx;
        } else {
            break;
        }
    }
    return expr;
}

bool Parser::starts_command_arg() const {
    // A paren-less argument list must be separated from the method name by a space.
    const Token& t = cur();
    if (!t.space_before) return false;
    switch (t.type) {
        case Tok::Int: case Tok::Float: case Tok::String: case Tok::Symbol:
        case Tok::IVar: case Tok::GVar: case Tok::CVar: case Tok::Constant:
            return true;
        case Tok::Ident:
            return true;
        case Tok::Keyword:
            return t.text == "nil" || t.text == "true" || t.text == "false" ||
                   t.text == "self" || t.text == "lambda" || t.text == "proc" ||
                   t.text == "not";
        case Tok::Op:
            if (t.text == "[" || t.text == "(" || t.text == "->" || t.text == "::")
                return true;
            // unary-ish operators count only when they bind tightly to the operand
            if (t.text == "-" || t.text == "+" || t.text == "*" || t.text == "&" ||
                t.text == "!" || t.text == "~")
                return !peek(1).space_before;
            return false;
        default:
            return false;
    }
}

void Parser::parse_call_args(MethodCall& call, bool parenthesized) {
    if (parenthesized) skip_newlines();
    auto at_end = [&]() {
        if (parenthesized) return is_op(")");
        return is(Tok::Newline) || is(Tok::Eof) || at_block_end() ||
               is_op("}") || is_op("]") || is_op(")") ||
               is_kw("do") || is_kw("if") || is_kw("unless") ||
               is_kw("while") || is_kw("until") || is_op(".");
    };
    if (at_end()) return;

    // Collect trailing keyword-style pairs into a hash literal.
    std::shared_ptr<HashLit> kwhash;
    for (;;) {
        // block pass &expr
        if (is_op("&")) {
            advance();
            call.block_pass = parse_ternary();
        } else if (is_op("*")) {
            advance();
            call.args.push_back(parse_ternary());
            call.arg_splat.push_back(true);
            call.has_splat_at = true;
        } else {
            // keyword argument:  name: value
            if ((cur().type == Tok::Ident || cur().type == Tok::Constant) &&
                peek(1).type == Tok::Op && peek(1).text == ":" &&
                !(peek(2).type == Tok::Op && peek(2).text == ":")) {
                std::string key = advance().text;
                advance(); // ':'
                skip_newlines();
                if (!kwhash) kwhash = mk<HashLit>(call.line);
                auto sym = mk<SymLit>(call.line); sym->name = key;
                kwhash->pairs.push_back({sym, parse_ternary()});
            } else {
                NodePtr a = parse_ternary();
                // hash rocket pair as bare arg:  key => value
                if (is_op("=>")) {
                    advance(); skip_newlines();
                    if (!kwhash) kwhash = mk<HashLit>(call.line);
                    kwhash->pairs.push_back({a, parse_ternary()});
                } else {
                    call.args.push_back(a);
                    call.arg_splat.push_back(false);
                }
            }
        }
        if (parenthesized) skip_newlines();
        if (is_op(",")) { advance(); if (parenthesized) skip_newlines(); continue; }
        break;
    }
    if (kwhash) {
        call.args.push_back(kwhash);
        call.arg_splat.push_back(false);
    }
}

void Parser::maybe_parse_block(MethodCall& call) {
    if (is_op("{")) {
        // brace block
        int line = cur().line;
        advance();
        skip_newlines();
        std::vector<Param> params;
        if (is_op("|")) {
            advance();
            params = parse_params(false);
            expect_op("|");
        }
        call.has_block = true;
        call.block_params = params;
        call.block_body = parse_body({"}"});
        expect_op("}");
    } else if (is_kw("do")) {
        int line = cur().line;
        advance();
        skip_newlines();
        std::vector<Param> params;
        if (is_op("|")) {
            advance();
            params = parse_params(false);
            expect_op("|");
        }
        call.has_block = true;
        call.block_params = params;
        call.block_body = parse_body({"end"});
        expect_kw("end");
    }
}

std::vector<Param> Parser::parse_params(bool parenthesized) {
    std::vector<Param> params;
    if (parenthesized && is_op(")")) return params;
    if (!parenthesized && is_op("|")) return params;
    for (;;) {
        skip_newlines();
        Param p;
        if (is_op("*")) { advance(); p.kind = ParamKind::Splat; }
        else if (is_op("**")) { advance(); p.kind = ParamKind::KeywordSplat; }
        else if (is_op("&")) { advance(); p.kind = ParamKind::Block; }
        if (cur().type == Tok::Ident || cur().type == Tok::Constant)
            p.name = advance().text;
        else if (p.kind == ParamKind::Splat) { /* anonymous splat */ }
        else error("expected parameter name");

        if (p.kind == ParamKind::Required) {
            if (is_op("=")) { advance(); p.kind = ParamKind::Optional; p.default_value = parse_ternary(); }
            else if (is_op(":")) {
                advance();
                p.kind = ParamKind::Optional; // treat keyword as optional positional-ish
                if (!is_op(",") && !is_op(")") && !is_op("|"))
                    p.default_value = parse_ternary();
            }
        }
        params.push_back(p);
        skip_newlines();
        if (is_op(",")) { advance(); continue; }
        break;
    }
    return params;
}

// ---- Primary ----------------------------------------------------------------

NodePtr Parser::parse_primary() {
    const Token& t = cur();
    int line = t.line;

    switch (t.type) {
        case Tok::Int: { auto n = mk<IntLit>(line); n->value = advance().intval; return n; }
        case Tok::Float: { auto n = mk<FloatLit>(line); n->value = advance().floatval; return n; }
        case Tok::Symbol: { auto n = mk<SymLit>(line); n->name = advance().text; return n; }
        case Tok::String: {
            auto n = mk<StrLit>(line);
            for (auto& part : t.parts) {
                StrPart sp;
                sp.is_code = part.is_code;
                if (part.is_code) {
                    Lexer lx(part.text);
                    Parser pp(lx.tokenize());
                    sp.expr = pp.parse_program();
                } else sp.text = part.text;
                n->parts.push_back(std::move(sp));
            }
            advance();
            // adjacent string literal concatenation
            return n;
        }
        case Tok::IVar: { auto n = mk<VarRef>(line); n->kind = VarKind::Instance; n->name = advance().text; return n; }
        case Tok::GVar: { auto n = mk<VarRef>(line); n->kind = VarKind::Global; n->name = advance().text; return n; }
        case Tok::CVar: { auto n = mk<VarRef>(line); n->kind = VarKind::Class; n->name = advance().text; return n; }
        case Tok::Constant: {
            std::string name = advance().text;
            // Could be a method call:  Foo(...) is rare; treat constant ref, but allow call form
            if (is_op("(")) {
                auto call = mk<MethodCall>(line);
                call->name = name;
                advance();
                parse_call_args(*call, true);
                expect_op(")");
                maybe_parse_block(*call);
                return call;
            }
            auto n = mk<VarRef>(line); n->kind = VarKind::Constant; n->name = name; return n;
        }
        case Tok::Ident: {
            std::string name = advance().text;
            auto call = mk<MethodCall>(line);
            call->name = name;
            if (is_op("(") && !cur().space_before) {
                advance();
                parse_call_args(*call, true);
                expect_op(")");
                maybe_parse_block(*call);
                return call;
            }
            // block without args:  foo { ... }
            if (is_op("{") || is_kw("do")) {
                maybe_parse_block(*call);
                return call;
            }
            if (starts_command_arg()) {
                parse_call_args(*call, false);
                maybe_parse_block(*call);
                return call;
            }
            // bare identifier: local var or zero-arg method (resolved at runtime)
            auto vr = mk<VarRef>(line);
            vr->kind = VarKind::Local;
            vr->name = name;
            return vr;
        }
        case Tok::Keyword: {
            const std::string& kw = t.text;
            if (kw == "nil") { advance(); return mk<NilLit>(line); }
            if (kw == "true") { advance(); auto n = mk<BoolLit>(line); n->value = true; return n; }
            if (kw == "false") { advance(); auto n = mk<BoolLit>(line); n->value = false; return n; }
            if (kw == "self") { advance(); return mk<SelfLit>(line); }
            if (kw == "if") return parse_if(false);
            if (kw == "unless") return parse_if(true);
            if (kw == "while") return parse_while(false);
            if (kw == "until") return parse_while(true);
            if (kw == "for") return parse_for();
            if (kw == "case") return parse_case();
            if (kw == "def") return parse_def();
            if (kw == "class") return parse_class(false);
            if (kw == "module") return parse_class(true);
            if (kw == "begin") return parse_begin();
            if (kw == "yield") {
                advance();
                auto n = mk<YieldNode>(line);
                if (is_op("(")) {
                    advance();
                    if (!is_op(")")) {
                        n->args.push_back(parse_ternary());
                        while (is_op(",")) { advance(); n->args.push_back(parse_ternary()); }
                    }
                    expect_op(")");
                } else if (starts_command_arg()) {
                    n->args.push_back(parse_ternary());
                    while (is_op(",")) { advance(); n->args.push_back(parse_ternary()); }
                }
                return n;
            }
            if (kw == "return" || kw == "break" || kw == "next") {
                // handled in parse_expr_stmt normally, but allow in expression context
                return parse_expr_stmt();
            }
            if (kw == "raise") {
                advance();
                auto call = mk<MethodCall>(line);
                call->name = "raise";
                if (is_op("(")) { advance(); parse_call_args(*call, true); expect_op(")"); }
                else if (starts_command_arg()) parse_call_args(*call, false);
                return call;
            }
            if (kw == "super") {
                advance();
                auto call = mk<MethodCall>(line);
                call->name = "super";
                if (is_op("(")) { advance(); parse_call_args(*call, true); expect_op(")"); }
                else if (starts_command_arg()) parse_call_args(*call, false);
                maybe_parse_block(*call);
                return call;
            }
            if (kw == "lambda" || kw == "proc") {
                advance();
                auto call = mk<MethodCall>(line);
                call->name = kw;
                maybe_parse_block(*call);
                return call;
            }
            if (kw == "attr_accessor" || kw == "attr_reader" || kw == "attr_writer" ||
                kw == "require" || kw == "require_relative") {
                advance();
                auto call = mk<MethodCall>(line);
                call->name = kw;
                if (is_op("(")) { advance(); parse_call_args(*call, true); expect_op(")"); }
                else if (starts_command_arg()) parse_call_args(*call, false);
                return call;
            }
            error("unexpected keyword");
        }
        case Tok::Op: {
            if (t.text == "(") {
                advance();
                skip_newlines();
                NodePtr e = parse_stmt();
                skip_newlines();
                expect_op(")");
                return e;
            }
            if (t.text == "[") return parse_array();
            if (t.text == "{") return parse_hash();
            if (t.text == "->") {
                // stabby lambda  ->(a, b) { ... }
                advance();
                auto call = mk<MethodCall>(line);
                call->name = "lambda";
                std::vector<Param> params;
                if (is_op("(")) { advance(); params = parse_params(true); expect_op(")"); }
                // body in { } or do..end
                if (is_op("{")) {
                    advance(); skip_newlines();
                    call->has_block = true;
                    call->block_params = params;
                    call->block_body = parse_body({"}"});
                    expect_op("}");
                } else if (is_kw("do")) {
                    advance(); skip_newlines();
                    call->has_block = true;
                    call->block_params = params;
                    call->block_body = parse_body({"end"});
                    expect_kw("end");
                }
                return call;
            }
            if (t.text == "::") {
                advance();
                // ::Const top-level constant
                if (cur().type == Tok::Constant) {
                    auto n = mk<VarRef>(line); n->kind = VarKind::Constant; n->name = advance().text;
                    return n;
                }
            }
            error("unexpected operator");
        }
        default:
            error("unexpected token");
    }
}

NodePtr Parser::parse_array() {
    int line = cur().line;
    expect_op("[");
    auto n = mk<ArrayLit>(line);
    skip_newlines();
    while (!is_op("]")) {
        if (is_op("*")) { advance(); /* splat in literal: flatten at runtime not supported, treat as element */ }
        n->elements.push_back(parse_ternary());
        skip_newlines();
        if (is_op(",")) { advance(); skip_newlines(); continue; }
        break;
    }
    skip_newlines();
    expect_op("]");
    return n;
}

NodePtr Parser::parse_hash() {
    int line = cur().line;
    expect_op("{");
    auto n = mk<HashLit>(line);
    skip_newlines();
    while (!is_op("}")) {
        // key: value   or   key => value
        NodePtr key;
        if ((cur().type == Tok::Ident || cur().type == Tok::Constant || cur().type == Tok::Keyword) &&
            peek(1).type == Tok::Op && peek(1).text == ":") {
            auto sym = mk<SymLit>(cur().line); sym->name = advance().text;
            advance(); // ':'
            key = sym;
            skip_newlines();
            n->pairs.push_back({key, parse_ternary()});
        } else if (cur().type == Tok::String && peek(1).type == Tok::Op && peek(1).text == ":") {
            // "str": value
            key = parse_primary();
            advance(); // ':'
            skip_newlines();
            n->pairs.push_back({key, parse_ternary()});
        } else {
            key = parse_ternary();
            skip_newlines();
            expect_op("=>");
            skip_newlines();
            n->pairs.push_back({key, parse_ternary()});
        }
        skip_newlines();
        if (is_op(",")) { advance(); skip_newlines(); continue; }
        break;
    }
    skip_newlines();
    expect_op("}");
    return n;
}

NodePtr Parser::parse_if(bool is_unless) {
    int line = cur().line;
    advance(); // if/unless
    NodePtr cond = parse_expression();
    if (is_unless) { auto notc = mk<NotOp>(line); notc->operand = cond; cond = notc; }
    accept_kw("then");
    skip_terminators();
    auto node = mk<IfNode>(line);
    node->cond = cond;
    node->then_body = parse_body({"end", "else", "elsif"});
    if (is_kw("elsif")) {
        node->else_body = parse_if(false); // elsif chains; reuse parse_if but it consumes 'elsif' as if
        return node;
    }
    if (accept_kw("else")) {
        skip_terminators();
        node->else_body = parse_body({"end"});
    }
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_while(bool is_until) {
    int line = cur().line;
    advance();
    NodePtr cond = parse_expression();
    accept_kw("do");
    skip_terminators();
    auto node = mk<WhileNode>(line);
    node->until = is_until;
    node->cond = cond;
    node->body = parse_body({"end"});
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_for() {
    int line = cur().line;
    advance(); // for
    auto node = mk<ForNode>(line);
    node->vars.push_back(advance().text);
    while (is_op(",")) { advance(); node->vars.push_back(advance().text); }
    expect_kw("in");
    node->iter = parse_expression();
    accept_kw("do");
    skip_terminators();
    node->body = parse_body({"end"});
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_case() {
    int line = cur().line;
    advance(); // case
    auto node = mk<CaseNode>(line);
    if (!is(Tok::Newline) && !is_kw("when")) node->subject = parse_expression();
    skip_terminators();
    while (is_kw("when")) {
        advance();
        WhenClause wc;
        wc.values.push_back(parse_ternary());
        while (is_op(",")) { advance(); skip_newlines(); wc.values.push_back(parse_ternary()); }
        accept_kw("then");
        skip_terminators();
        wc.body = parse_body({"when", "else", "end"});
        node->whens.push_back(wc);
    }
    if (accept_kw("else")) {
        skip_terminators();
        node->else_body = parse_body({"end"});
    }
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_def() {
    int line = cur().line;
    advance(); // def
    auto node = mk<DefNode>(line);

    // def self.name  or  def Recv.name
    if (is_kw("self") && peek(1).type == Tok::Op && peek(1).text == ".") {
        advance(); advance();
        auto s = mk<SelfLit>(line);
        node->singleton = s;
    } else if (cur().type == Tok::Constant && peek(1).type == Tok::Op && peek(1).text == ".") {
        auto vr = mk<VarRef>(line); vr->kind = VarKind::Constant; vr->name = advance().text;
        advance(); // .
        node->singleton = vr;
    }

    // method name (identifier, constant, keyword-ish, or operator)
    if (cur().type == Tok::Ident || cur().type == Tok::Constant) {
        node->name = advance().text;
    } else if (cur().type == Tok::Op) {
        node->name = advance().text;
        if (node->name == "[" ) { // []  or  []=
            expect_op("]");
            node->name = "[]";
            if (is_op("=")) { advance(); node->name = "[]="; }
        }
    } else {
        error("expected method name");
    }
    // setter form  def name=(v)
    if (node->name.back() != '=' && is_op("=") &&
        (peek(1).type == Tok::Op && peek(1).text == "(")) {
        advance();
        node->name += "=";
    }

    bool had_parens = false;
    if (is_op("(")) {
        advance();
        node->params = parse_params(true);
        expect_op(")");
        had_parens = true;
    } else if (!is(Tok::Newline) && !is_op(";") && !is_op("=")) {
        node->params = parse_params(false);
    }

    // Endless method definition:  def name(args) = expression
    if (is_op("=") && (had_parens || true)) {
        advance();
        skip_newlines();
        auto body = std::make_shared<Body>();
        body->stmts.push_back(parse_expression());
        node->body = body;
        return node;
    }

    skip_terminators();
    node->body = parse_body({"end", "rescue", "ensure"});
    // method-level rescue
    if (is_kw("rescue") || is_kw("ensure")) {
        auto begin = mk<BeginNode>(line);
        begin->body = node->body;
        while (is_kw("rescue")) {
            advance();
            RescueClause rc;
            while (cur().type == Tok::Constant) {
                auto vr = mk<VarRef>(cur().line); vr->kind = VarKind::Constant; vr->name = advance().text;
                rc.exception_types.push_back(vr);
                if (is_op(",")) { advance(); continue; }
                break;
            }
            if (is_op("=>")) { advance(); rc.var = advance().text; }
            skip_terminators();
            rc.body = parse_body({"end", "rescue", "ensure", "else"});
            begin->rescues.push_back(rc);
        }
        if (accept_kw("ensure")) { skip_terminators(); begin->ensure_body = parse_body({"end"}); }
        node->body = begin;
    }
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_class(bool is_module) {
    int line = cur().line;
    advance(); // class/module
    auto node = mk<ClassDef>(line);
    node->is_module = is_module;
    std::string name = advance().text; // Constant
    while (is_op("::")) { advance(); name += "::" + advance().text; }
    node->name = name;
    if (!is_module && is_op("<")) {
        advance();
        node->superclass = parse_expression();
    }
    skip_terminators();
    node->body = parse_body({"end"});
    expect_kw("end");
    return node;
}

NodePtr Parser::parse_begin() {
    int line = cur().line;
    advance(); // begin
    skip_terminators();
    auto node = mk<BeginNode>(line);
    node->body = parse_body({"end", "rescue", "ensure", "else"});
    while (is_kw("rescue")) {
        advance();
        RescueClause rc;
        while (cur().type == Tok::Constant) {
            auto vr = mk<VarRef>(cur().line); vr->kind = VarKind::Constant; vr->name = advance().text;
            rc.exception_types.push_back(vr);
            if (is_op(",")) { advance(); continue; }
            break;
        }
        if (is_op("=>")) { advance(); rc.var = advance().text; }
        skip_terminators();
        rc.body = parse_body({"end", "rescue", "ensure", "else"});
        node->rescues.push_back(rc);
    }
    if (accept_kw("else")) { skip_terminators(); /* else after rescue */ parse_body({"end","ensure"}); }
    if (accept_kw("ensure")) { skip_terminators(); node->ensure_body = parse_body({"end"}); }
    expect_kw("end");
    return node;
}

} // namespace rb
