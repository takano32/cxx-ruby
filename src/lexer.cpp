// lexer.cpp - Tokenizer implementation.
#include "lexer.hpp"

#include <cctype>
#include <stdexcept>
#include <unordered_set>

namespace rb {

static const std::unordered_set<std::string> kKeywords = {
    "def", "end", "if", "elsif", "else", "unless", "while", "until", "for",
    "in", "do", "return", "class", "module", "self", "nil", "true", "false",
    "and", "or", "not", "then", "yield", "begin", "rescue", "ensure", "raise",
    "case", "when", "break", "next", "super", "lambda", "proc",
    "attr_accessor", "attr_reader", "attr_writer", "require", "require_relative",
};

bool is_keyword(const std::string& s) { return kKeywords.count(s) > 0; }

static bool ident_start(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
static bool ident_part(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

void Lexer::push(Tok t, std::string text) {
    Token tok;
    tok.type = t;
    tok.text = std::move(text);
    tok.line = line_;
    tok.space_before = pending_space_;
    pending_space_ = false;
    out_.push_back(std::move(tok));
}

bool Lexer::prev_is_value() const {
    if (out_.empty()) return false;
    const Token& t = out_.back();
    switch (t.type) {
        case Tok::Int: case Tok::Float: case Tok::String: case Tok::Symbol:
        case Tok::Ident: case Tok::Constant: case Tok::IVar: case Tok::GVar:
        case Tok::CVar:
            return true;
        case Tok::Keyword:
            return t.text == "self" || t.text == "nil" || t.text == "true" ||
                   t.text == "false" || t.text == "end";
        case Tok::Op:
            return t.text == ")" || t.text == "]" || t.text == "}";
        default:
            return false;
    }
}

void Lexer::lex_number() {
    std::size_t start = pos_;
    bool is_float = false;
    while (std::isdigit((unsigned char)peek()) || peek() == '_') advance();
    if (peek() == '.' && std::isdigit((unsigned char)peek(1))) {
        is_float = true;
        advance(); // .
        while (std::isdigit((unsigned char)peek()) || peek() == '_') advance();
    }
    if (peek() == 'e' || peek() == 'E') {
        is_float = true;
        advance();
        if (peek() == '+' || peek() == '-') advance();
        while (std::isdigit((unsigned char)peek())) advance();
    }
    std::string lit = src_.substr(start, pos_ - start);
    std::string clean;
    for (char c : lit) if (c != '_') clean += c;
    Token tok;
    tok.line = line_;
    tok.space_before = pending_space_; pending_space_ = false;
    if (is_float) { tok.type = Tok::Float; tok.floatval = std::stod(clean); }
    else { tok.type = Tok::Int; tok.intval = std::stoll(clean); }
    tok.text = clean;
    out_.push_back(std::move(tok));
}

void Lexer::lex_string(char quote) {
    advance(); // opening quote
    Token tok;
    tok.type = Tok::String;
    tok.line = line_;
    tok.space_before = pending_space_; pending_space_ = false;
    std::string cur;
    bool interpolate = (quote == '"');
    while (!eof() && peek() != quote) {
        char c = peek();
        if (c == '\\') {
            advance();
            char e = advance();
            if (interpolate) {
                switch (e) {
                    case 'n': cur += '\n'; break;
                    case 't': cur += '\t'; break;
                    case 'r': cur += '\r'; break;
                    case '0': cur += '\0'; break;
                    case 's': cur += ' '; break;
                    case 'e': cur += '\033'; break;
                    case '\\': cur += '\\'; break;
                    case '"': cur += '"'; break;
                    case '#': cur += '#'; break;
                    default: cur += e; break;
                }
            } else {
                if (e == '\\' || e == '\'') cur += e;
                else { cur += '\\'; cur += e; }
            }
            continue;
        }
        if (interpolate && c == '#' && peek(1) == '{') {
            if (!cur.empty()) { tok.parts.push_back({false, cur}); cur.clear(); }
            advance(); advance(); // #{
            std::string code;
            int depth = 1;
            while (!eof() && depth > 0) {
                char d = peek();
                if (d == '{') depth++;
                else if (d == '}') { depth--; if (depth == 0) { advance(); break; } }
                code += advance();
            }
            tok.parts.push_back({true, code});
            continue;
        }
        cur += advance();
    }
    if (eof()) throw std::runtime_error("unterminated string literal");
    advance(); // closing quote
    if (!cur.empty() || tok.parts.empty()) tok.parts.push_back({false, cur});
    out_.push_back(std::move(tok));
}

void Lexer::lex_symbol() {
    advance(); // ':'
    Token tok;
    tok.type = Tok::Symbol;
    tok.line = line_;
    tok.space_before = pending_space_; pending_space_ = false;
    if (peek() == '"') {
        // :"..." — treat as plain symbol of literal text (no interpolation here)
        advance();
        std::string s;
        while (!eof() && peek() != '"') s += advance();
        advance();
        tok.text = s;
        out_.push_back(std::move(tok));
        return;
    }
    std::string s;
    // operator symbols like :+, :==, :<=>, :[]
    static const char* opsyms[] = {"<=>","===","==","!=","<=",">=","<<",">>","[]=","[]","+","-","*","/","%","<",">","!","&","|","^"};
    for (const char* op : opsyms) {
        std::size_t len = std::char_traits<char>::length(op);
        if (src_.compare(pos_, len, op) == 0) {
            s = op;
            for (std::size_t i = 0; i < len; i++) advance();
            tok.text = s;
            out_.push_back(std::move(tok));
            return;
        }
    }
    while (ident_part(peek())) s += advance();
    if (peek() == '?' || peek() == '!' || peek() == '=') s += advance();
    tok.text = s;
    out_.push_back(std::move(tok));
}

void Lexer::lex_ident() {
    std::string s;
    while (ident_part(peek())) s += advance();
    if (peek() == '?' || peek() == '!') s += advance();
    Token tok;
    tok.line = line_;
    tok.space_before = pending_space_; pending_space_ = false;
    tok.text = s;
    if (is_keyword(s)) tok.type = Tok::Keyword;
    else if (std::isupper((unsigned char)s[0])) tok.type = Tok::Constant;
    else tok.type = Tok::Ident;
    out_.push_back(std::move(tok));
}

std::vector<Token> Lexer::tokenize() {
    while (!eof()) {
        char c = peek();
        // line continuation
        if (c == '\\' && peek(1) == '\n') { advance(); advance(); pending_space_ = true; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { advance(); pending_space_ = true; continue; }
        if (c == '#') { while (!eof() && peek() != '\n') advance(); pending_space_ = true; continue; }

        if (c == '\n') { advance(); push(Tok::Newline, "\n"); pending_space_ = true; continue; }
        if (c == ';') { advance(); push(Tok::Newline, ";"); continue; }

        // =begin / =end block comments
        if (c == '=' && pos_ + 6 <= src_.size() && src_.compare(pos_, 6, "=begin") == 0 &&
            (pos_ == 0 || src_[pos_ - 1] == '\n')) {
            while (!eof()) {
                if (peek() == '\n' && src_.compare(pos_ + 1, 4, "=end") == 0) {
                    advance(); // newline
                    while (!eof() && peek() != '\n') advance();
                    break;
                }
                advance();
            }
            continue;
        }

        if (std::isdigit((unsigned char)c)) { lex_number(); continue; }
        if (c == '"' || c == '\'') { lex_string(c); continue; }

        if (c == ':' && peek(1) == ':') { advance(); advance(); push(Tok::Op, "::"); continue; }
        if (c == ':' && (ident_start(peek(1)) || peek(1) == '"' ||
                         std::string("+-*/%<>=!&|^[").find(peek(1)) != std::string::npos)) {
            lex_symbol(); continue;
        }

        if (c == '@') {
            if (peek(1) == '@') {
                advance(); advance();
                std::string s = "@@";
                while (ident_part(peek())) s += advance();
                push(Tok::CVar, s);
            } else {
                advance();
                std::string s = "@";
                while (ident_part(peek())) s += advance();
                push(Tok::IVar, s);
            }
            continue;
        }
        if (c == '$') {
            advance();
            std::string s = "$";
            while (ident_part(peek())) s += advance();
            push(Tok::GVar, s);
            continue;
        }

        if (ident_start(c)) { lex_ident(); continue; }

        // Multi-char operators (longest match first).
        static const char* ops[] = {
            "**=", "<=>", "===", "...", "&&=", "||=",
            "**", "==", "!=", "<=", ">=", "<<", ">>", "&&", "||", "+=", "-=",
            "*=", "/=", "%=", "=>", "->", "..", "::", "&.",
            "+", "-", "*", "/", "%", "=", "<", ">", "!", "&", "|", "^", "~",
            "(", ")", "[", "]", "{", "}", ",", ".", "?", ":",
        };
        bool matched = false;
        for (const char* op : ops) {
            std::size_t len = std::char_traits<char>::length(op);
            if (src_.compare(pos_, len, op) == 0) {
                for (std::size_t i = 0; i < len; i++) advance();
                push(Tok::Op, op);
                matched = true;
                break;
            }
        }
        if (!matched) {
            throw std::runtime_error(std::string("unexpected character '") + c +
                                     "' at line " + std::to_string(line_));
        }
    }
    push(Tok::Eof, "");
    return out_;
}

} // namespace rb
