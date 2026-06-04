// lexer.hpp - Tokenizer for the Ruby subset.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

enum class Tok {
    Int, Float, String, Symbol,
    Ident, Constant, IVar, GVar, CVar,
    Keyword,
    Op,            // operator or punctuation (text holds the lexeme)
    Newline,
    Eof,
};

// One piece of a (possibly interpolated) string literal.
struct LexStrPart {
    bool is_code = false;
    std::string text;   // literal text, or source code of #{...}
};

struct Token {
    Tok type = Tok::Eof;
    std::string text;                 // lexeme / identifier / keyword / op
    std::int64_t intval = 0;
    double floatval = 0;
    std::vector<LexStrPart> parts;    // for String tokens
    int line = 1;
    bool space_before = false;        // whitespace/newline preceded this token
};

class Lexer {
public:
    explicit Lexer(std::string src) : src_(std::move(src)) {}
    std::vector<Token> tokenize();

private:
    std::string src_;
    std::size_t pos_ = 0;
    int line_ = 1;
    bool pending_space_ = false;
    std::vector<Token> out_;

    char peek(int off = 0) const {
        std::size_t i = pos_ + off;
        return i < src_.size() ? src_[i] : '\0';
    }
    char advance() { char c = src_[pos_++]; if (c == '\n') line_++; return c; }
    bool eof() const { return pos_ >= src_.size(); }
    bool match(char c) { if (peek() == c) { advance(); return true; } return false; }

    void push(Tok t, std::string text);
    void lex_number();
    void lex_string(char quote);
    void lex_symbol();
    void lex_ident();
    bool prev_is_value() const;  // was the previous token a value (affects regex/unary)
};

bool is_keyword(const std::string& s);

} // namespace rb
