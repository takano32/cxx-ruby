// value.hpp - Ruby object model for the C++23 interpreter.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "ast.hpp"

namespace rb {

// Forward declarations of heap-allocated reference types.
struct RString;
struct RArray;
struct RHash;
struct RRange;
struct RProc;
struct RClass;
struct RObject;
struct Node;          // AST node (defined in ast.hpp)
struct DefNode;       // method definition node
class Interpreter;

// A Ruby symbol. Interned by name; compared by value.
struct Symbol {
    std::string name;
    bool operator==(const Symbol& o) const { return name == o.name; }
};

// The dynamically typed Ruby value.
//
// Immediate types (nil, bool, int, float, symbol) are stored inline.
// Mutable / identity-bearing types are held through shared_ptr so that
// Ruby reference semantics work (two variables can share one Array).
class Value {
public:
    using Variant = std::variant<
        std::monostate,                 // nil
        bool,                           // true / false
        std::int64_t,                   // Integer
        double,                         // Float
        Symbol,                         // :symbol
        std::shared_ptr<RString>,       // "string"
        std::shared_ptr<RArray>,        // [ ... ]
        std::shared_ptr<RHash>,         // { ... }
        std::shared_ptr<RRange>,        // (a..b)
        std::shared_ptr<RProc>,         // proc / lambda / block
        std::shared_ptr<RClass>,        // Class / Module
        std::shared_ptr<RObject>>;      // user object instance

    Variant v;

    Value() : v(std::monostate{}) {}
    Value(Variant val) : v(std::move(val)) {}

    static Value nil() { return Value{}; }
    static Value boolean(bool b) { return Value{b}; }
    static Value integer(std::int64_t i) { return Value{i}; }
    static Value floating(double d) { return Value{d}; }
    static Value symbol(std::string name) { return Value{Symbol{std::move(name)}}; }
    static Value str(std::string s);
    static Value array(std::vector<Value> items = {});

    bool is_nil() const { return std::holds_alternative<std::monostate>(v); }
    bool is_bool() const { return std::holds_alternative<bool>(v); }
    bool is_int() const { return std::holds_alternative<std::int64_t>(v); }
    bool is_float() const { return std::holds_alternative<double>(v); }
    bool is_number() const { return is_int() || is_float(); }
    bool is_symbol() const { return std::holds_alternative<Symbol>(v); }
    bool is_string() const { return std::holds_alternative<std::shared_ptr<RString>>(v); }
    bool is_array() const { return std::holds_alternative<std::shared_ptr<RArray>>(v); }
    bool is_hash() const { return std::holds_alternative<std::shared_ptr<RHash>>(v); }
    bool is_range() const { return std::holds_alternative<std::shared_ptr<RRange>>(v); }
    bool is_proc() const { return std::holds_alternative<std::shared_ptr<RProc>>(v); }
    bool is_class() const { return std::holds_alternative<std::shared_ptr<RClass>>(v); }
    bool is_object() const { return std::holds_alternative<std::shared_ptr<RObject>>(v); }

    std::int64_t as_int() const { return std::get<std::int64_t>(v); }
    double as_float() const { return std::get<double>(v); }
    bool as_bool() const { return std::get<bool>(v); }
    const Symbol& as_symbol() const { return std::get<Symbol>(v); }
    const std::shared_ptr<RString>& as_string() const { return std::get<std::shared_ptr<RString>>(v); }
    const std::shared_ptr<RArray>& as_array() const { return std::get<std::shared_ptr<RArray>>(v); }
    const std::shared_ptr<RHash>& as_hash() const { return std::get<std::shared_ptr<RHash>>(v); }
    const std::shared_ptr<RRange>& as_range() const { return std::get<std::shared_ptr<RRange>>(v); }
    const std::shared_ptr<RProc>& as_proc() const { return std::get<std::shared_ptr<RProc>>(v); }
    const std::shared_ptr<RClass>& as_class() const { return std::get<std::shared_ptr<RClass>>(v); }
    const std::shared_ptr<RObject>& as_object() const { return std::get<std::shared_ptr<RObject>>(v); }

    // Ruby truthiness: everything except nil and false is truthy.
    bool truthy() const {
        if (is_nil()) return false;
        if (is_bool()) return as_bool();
        return true;
    }

    // numeric coercion helper
    double to_double() const { return is_int() ? double(as_int()) : as_float(); }
};

struct RString {
    std::string s;
};

struct RArray {
    std::vector<Value> items;
};

// Order-preserving hash, like Ruby's Hash.
struct RHash {
    std::vector<std::pair<Value, Value>> entries;
    int find(const Value& key) const; // index or -1
    Value get(const Value& key) const;
    void set(const Value& key, const Value& val);
};

struct RRange {
    Value lo, hi;
    bool exclusive; // true for ...
};

// A block / proc / lambda: captured parameters, body and closure environment.
struct Environment;
struct RProc {
    std::vector<Param> params;                // block/lambda parameters
    NodePtr body;                             // block/lambda body (AST)
    std::shared_ptr<Environment> closure;     // captured scope
    Value self;                               // captured self
    std::shared_ptr<RClass> defining_class;   // for super / method context
    bool is_lambda = false;
};

// Native (C++) method implementation.
using NativeFn = Value (*)(Interpreter&, Value self, std::vector<Value>& args,
                           std::shared_ptr<RProc> block);

struct Method {
    const DefNode* def = nullptr;   // Ruby-defined method, or
    NativeFn native = nullptr;      // built-in method
};

struct RClass {
    std::string name;
    std::shared_ptr<RClass> superclass;       // nullptr for Object/BasicObject
    std::map<std::string, Method> methods;    // instance methods
    std::map<std::string, Method> static_methods; // def self.x methods
    std::map<std::string, Value> constants;   // nested constants
    std::map<std::string, Value> class_vars;  // @@vars
    bool is_module = false;

    Method* lookup(const std::string& name);  // walks the ancestry chain
};

struct RObject {
    std::shared_ptr<RClass> klass;
    std::map<std::string, Value> ivars;       // @vars
};

} // namespace rb
