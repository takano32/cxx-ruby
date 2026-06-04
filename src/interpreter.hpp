// interpreter.hpp - Tree-walking evaluator.
#pragma once

#include "ast.hpp"
#include "value.hpp"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rb {

// Lexical scope. Method bodies get a fresh scope (parent == nullptr);
// blocks capture their defining scope (parent set, is_block == true).
struct Environment {
    std::map<std::string, Value> vars;
    std::shared_ptr<Environment> parent;
    bool is_block = false;

    Value* find(const std::string& name) {
        auto it = vars.find(name);
        if (it != vars.end()) return &it->second;
        if (is_block && parent) return parent->find(name);
        return nullptr;
    }
    void set(const std::string& name, const Value& v) {
        if (Value* p = find(name)) { *p = v; return; }
        vars[name] = v;
    }
    void declare(const std::string& name, const Value& v) { vars[name] = v; }
};
using EnvPtr = std::shared_ptr<Environment>;

// ---- Non-local control flow, implemented with C++ exceptions. --------------
struct ReturnExc { Value value; };
struct BreakExc { Value value; };
struct NextExc { Value value; };
struct StopIterationExc {};
struct RubyError {                 // a raised Ruby exception object
    Value exception;
    std::string message;
};

class Interpreter {
public:
    Interpreter();
    void run(const NodePtr& program);
    Value eval(const NodePtr& node, EnvPtr env);

    // Public so builtins.cpp can reach them.
    Value call_method(Value recv, const std::string& name,
                      std::vector<Value> args, std::shared_ptr<RProc> block);
    Value call_proc(const std::shared_ptr<RProc>& proc, std::vector<Value> args);
    std::shared_ptr<RClass> class_of(const Value& v);
    std::string to_s(const Value& v);
    std::string inspect(const Value& v);
    bool rb_equal(const Value& a, const Value& b);
    int rb_compare(const Value& a, const Value& b); // -1/0/1, throws if uncomparable
    [[noreturn]] void raise(const std::string& klass, const std::string& msg);
    Value make_exception(const std::string& klass, const std::string& msg);

    std::shared_ptr<RClass> get_class(const std::string& name);

private:
    EnvPtr globals_env_;
    std::map<std::string, Value> global_vars_;        // $vars
    std::map<std::string, Value> top_constants_;      // top-level constants & classes

    // Current execution frame.
    Value self_;
    std::shared_ptr<RClass> current_class_;           // class being defined / method owner
    std::shared_ptr<RProc> current_block_;            // block passed to current method
    std::shared_ptr<RClass> current_method_class_;    // owner class of running method (for super)
    std::string current_method_name_;

    // builtin classes
    std::map<std::string, std::shared_ptr<RClass>> builtin_classes_;

    void setup_core_classes();

    // Statement / expression evaluation helpers.
    Value eval_body(const NodePtr& body, EnvPtr env);
    Value eval_call(const std::shared_ptr<MethodCall>& call, EnvPtr env);
    Value eval_if(const std::shared_ptr<IfNode>& n, EnvPtr env);
    Value eval_while(const std::shared_ptr<WhileNode>& n, EnvPtr env);
    Value eval_for(const std::shared_ptr<ForNode>& n, EnvPtr env);
    Value eval_case(const std::shared_ptr<CaseNode>& n, EnvPtr env);
    Value eval_class(const std::shared_ptr<ClassDef>& n, EnvPtr env);
    Value eval_def(const std::shared_ptr<DefNode>& n, EnvPtr env);
    Value eval_assign(const std::shared_ptr<Assign>& n, EnvPtr env);
    Value eval_opassign(const std::shared_ptr<OpAssign>& n, EnvPtr env);
    Value eval_multiassign(const std::shared_ptr<MultiAssign>& n, EnvPtr env);
    Value eval_begin(const std::shared_ptr<BeginNode>& n, EnvPtr env);
    Value eval_binary(const std::string& op, const Value& l, const Value& r, int line);

    void assign_to(const NodePtr& target, const Value& val, EnvPtr env);

    Value lookup_constant(const std::string& name);

    // Bind call arguments to parameters in a fresh scope.
    void bind_params(const std::vector<Param>& params, std::vector<Value>& args,
                     EnvPtr env, std::shared_ptr<RProc> block);

    // Builtin method dispatch (returns true if handled).
    bool builtin_method(const Value& recv, const std::string& name,
                        std::vector<Value>& args, std::shared_ptr<RProc> block,
                        Value& result);
    bool kernel_method(const std::string& name, std::vector<Value>& args,
                       std::shared_ptr<RProc> block, Value& result);
    bool class_builtin(const std::shared_ptr<RClass>& cls, const std::string& name,
                       std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    std::string sprintf_impl(std::vector<Value>& args);

    bool universal_method(const Value& recv, const std::string& name,
                          std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool enumerable_method(const Value& recv, std::vector<Value>& items,
                           const std::string& name, std::vector<Value>& args,
                           std::shared_ptr<RProc> block, Value& result);
    bool numeric_method(const Value& recv, const std::string& name,
                        std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool string_method(const Value& recv, const std::string& name,
                       std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool array_method(const Value& recv, const std::string& name,
                      std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool hash_method(const Value& recv, const std::string& name,
                     std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool range_method(const Value& recv, const std::string& name,
                      std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    bool proc_method(const Value& recv, const std::string& name,
                     std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result);
    Value string_index(const Value& recv, std::vector<Value>& args);

    // AST synthesized for attr_accessor and friends; kept alive here.
    std::vector<std::shared_ptr<DefNode>> attr_defs_;

    friend struct Builtins;
};

} // namespace rb
