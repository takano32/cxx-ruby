// ast.hpp - Abstract syntax tree for the Ruby subset.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rb {

struct Node {
    int line = 0;
    virtual ~Node() = default;
};
using NodePtr = std::shared_ptr<Node>;

// ---- Literals ---------------------------------------------------------------

struct IntLit : Node { std::int64_t value; };
struct FloatLit : Node { double value; };
struct BoolLit : Node { bool value; };
struct NilLit : Node {};
struct SelfLit : Node {};
struct SymLit : Node { std::string name; };

// A string piece is either literal text or an embedded expression (#{...}).
struct StrPart {
    bool is_code = false;
    std::string text;        // literal text when !is_code
    NodePtr expr;            // parsed expression when is_code
};
struct StrLit : Node { std::vector<StrPart> parts; };

struct ArrayLit : Node { std::vector<NodePtr> elements; };
struct HashLit : Node { std::vector<std::pair<NodePtr, NodePtr>> pairs; };
struct RangeLit : Node { NodePtr lo, hi; bool exclusive = false; };

// ---- Variables and references ----------------------------------------------

enum class VarKind { Local, Instance, Global, Class, Constant };
struct VarRef : Node { VarKind kind; std::string name; };

// ---- Assignment -------------------------------------------------------------

struct Assign : Node { NodePtr target; NodePtr value; };
struct OpAssign : Node { NodePtr target; std::string op; NodePtr value; };
// Multiple assignment: a, b = 1, 2   (splat_index marks a *target, or -1)
struct MultiAssign : Node { std::vector<NodePtr> targets; std::vector<NodePtr> values; int splat_index = -1; };

// ---- Operators --------------------------------------------------------------

struct BinaryOp : Node { std::string op; NodePtr lhs, rhs; };
struct UnaryOp : Node { std::string op; NodePtr operand; };
struct LogicalOp : Node { bool is_and; NodePtr lhs, rhs; }; // && / ||
struct NotOp : Node { NodePtr operand; };

// recv[args...]
struct IndexGet : Node { NodePtr recv; std::vector<NodePtr> args; };
// recv[args...] = value
struct IndexSet : Node { NodePtr recv; std::vector<NodePtr> args; NodePtr value; };

// ---- Calls ------------------------------------------------------------------

struct BlockArg; // defined below via DefNode-like params

// Method parameter for def and blocks.
enum class ParamKind { Required, Optional, Splat, Block, KeywordSplat };
struct Param {
    ParamKind kind = ParamKind::Required;
    std::string name;
    NodePtr default_value;   // for Optional
};

struct MethodCall : Node {
    NodePtr recv;               // nullptr => implicit self / function call
    std::string name;
    std::vector<NodePtr> args;
    bool has_splat_at = false;  // any arg is a splat
    std::vector<bool> arg_splat; // parallel to args: true if *arg
    // Optional attached block:
    std::vector<Param> block_params;
    NodePtr block_body;         // nullptr if no block
    bool has_block = false;
    NodePtr block_pass;         // &expr  (pass a proc as block)
    bool safe_nav = false;      // &.
};

// ---- Control flow -----------------------------------------------------------

struct Body : Node { std::vector<NodePtr> stmts; };

struct IfNode : Node {
    NodePtr cond;
    NodePtr then_body;
    NodePtr else_body;          // may be another IfNode (elsif) or Body or null
};

struct WhileNode : Node { NodePtr cond; NodePtr body; bool until = false; };
struct ForNode : Node { std::vector<std::string> vars; NodePtr iter; NodePtr body; };

struct WhenClause { std::vector<NodePtr> values; NodePtr body; };
struct CaseNode : Node {
    NodePtr subject;            // may be null (case with bare when conditions)
    std::vector<WhenClause> whens;
    NodePtr else_body;
};

struct ReturnNode : Node { NodePtr value; };
struct BreakNode : Node { NodePtr value; };
struct NextNode : Node { NodePtr value; };
struct YieldNode : Node { std::vector<NodePtr> args; };

// ---- Definitions ------------------------------------------------------------

struct DefNode : Node {
    std::string name;
    std::vector<Param> params;
    NodePtr body;
    NodePtr singleton;          // for def self.foo / def obj.foo (receiver), else null
};

struct ClassDef : Node {
    std::string name;
    NodePtr superclass;         // expression evaluating to a class, or null
    NodePtr body;
    bool is_module = false;
};

// begin / rescue / ensure
struct RescueClause { std::vector<NodePtr> exception_types; std::string var; NodePtr body; };
struct BeginNode : Node {
    NodePtr body;
    std::vector<RescueClause> rescues;
    NodePtr ensure_body;
};

} // namespace rb
