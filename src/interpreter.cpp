// interpreter.cpp - the tree-walking evaluator.
#include "interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>

namespace rb {

template <class T>
static std::shared_ptr<T> as(const NodePtr& n) { return std::dynamic_pointer_cast<T>(n); }

Interpreter::Interpreter() {
    globals_env_ = std::make_shared<Environment>();
    setup_core_classes();
    // top-level "main" object
    auto obj = builtin_classes_["Object"];
    auto main = std::make_shared<RObject>();
    main->klass = obj;
    self_ = Value{main};
    current_class_ = nullptr;
}

void Interpreter::setup_core_classes() {
    auto make = [&](const std::string& name, std::shared_ptr<RClass> super = nullptr,
                    bool is_module = false) {
        auto c = std::make_shared<RClass>();
        c->name = name;
        c->superclass = super;
        c->is_module = is_module;
        builtin_classes_[name] = c;
        top_constants_[name] = Value{c};
        return c;
    };
    auto basic = make("BasicObject");
    auto object = make("Object", basic);
    make("Module", object);
    make("Class", object);
    make("Comparable", nullptr, true);
    make("Kernel", nullptr, true);
    auto numeric = make("Numeric", object);
    make("Integer", numeric);
    make("Float", numeric);
    make("String", object);
    make("Symbol", object);
    make("Array", object);
    make("Hash", object);
    make("Range", object);
    make("Proc", object);
    make("NilClass", object);
    make("TrueClass", object);
    make("FalseClass", object);
    // Exception hierarchy
    auto exc = make("Exception", object);
    auto stderr_ = make("StandardError", exc);
    make("RuntimeError", stderr_);
    make("ArgumentError", stderr_);
    make("TypeError", stderr_);
    make("NameError", stderr_);
    make("NoMethodError", builtin_classes_["NameError"]);
    make("ZeroDivisionError", stderr_);
    make("IndexError", stderr_);
    make("KeyError", builtin_classes_["IndexError"]);
    make("RangeError", stderr_);
    make("NotImplementedError", stderr_);
    make("StopIteration", builtin_classes_["IndexError"]);
    make("IOError", stderr_);
    make("FrozenError", builtin_classes_["RuntimeError"]);

    // Math module with constants
    auto math = make("Math", nullptr, true);
    math->constants["PI"] = Value::floating(M_PI);
    math->constants["E"] = Value::floating(M_E);

    top_constants_["RUBY_VERSION"] = Value::str("3.4.0 (cxx-ruby)");
    top_constants_["ARGV"] = Value::array();
}

std::shared_ptr<RClass> Interpreter::get_class(const std::string& name) {
    auto it = builtin_classes_.find(name);
    return it == builtin_classes_.end() ? nullptr : it->second;
}

std::shared_ptr<RClass> Interpreter::class_of(const Value& v) {
    if (v.is_nil()) return builtin_classes_["NilClass"];
    if (v.is_bool()) return builtin_classes_[v.as_bool() ? "TrueClass" : "FalseClass"];
    if (v.is_int()) return builtin_classes_["Integer"];
    if (v.is_float()) return builtin_classes_["Float"];
    if (v.is_symbol()) return builtin_classes_["Symbol"];
    if (v.is_string()) return builtin_classes_["String"];
    if (v.is_array()) return builtin_classes_["Array"];
    if (v.is_hash()) return builtin_classes_["Hash"];
    if (v.is_range()) return builtin_classes_["Range"];
    if (v.is_proc()) return builtin_classes_["Proc"];
    if (v.is_class()) return builtin_classes_["Class"];
    if (v.is_object()) return v.as_object()->klass;
    return builtin_classes_["Object"];
}

void Interpreter::run(const NodePtr& program) {
    try {
        eval(program, globals_env_);
    } catch (RubyError& e) {
        std::string cls = e.exception.is_object() ? e.exception.as_object()->klass->name : "RuntimeError";
        std::cerr << cls << ": " << e.message << "\n";
        std::exit(1);
    }
}

// ---- Core eval --------------------------------------------------------------

Value Interpreter::eval_body(const NodePtr& body, EnvPtr env) {
    auto b = as<Body>(body);
    if (!b) return body ? eval(body, env) : Value::nil();
    Value result = Value::nil();
    for (auto& s : b->stmts) result = eval(s, env);
    return result;
}

Value Interpreter::eval(const NodePtr& node, EnvPtr env) {
    if (!node) return Value::nil();

    if (auto n = as<IntLit>(node)) return Value::integer(n->value);
    if (auto n = as<FloatLit>(node)) return Value::floating(n->value);
    if (auto n = as<BoolLit>(node)) return Value::boolean(n->value);
    if (as<NilLit>(node)) return Value::nil();
    if (as<SelfLit>(node)) return self_;
    if (auto n = as<SymLit>(node)) return Value::symbol(n->name);

    if (auto n = as<StrLit>(node)) {
        std::string s;
        for (auto& p : n->parts) {
            if (p.is_code) s += to_s(eval(p.expr, env));
            else s += p.text;
        }
        return Value::str(s);
    }
    if (auto n = as<ArrayLit>(node)) {
        std::vector<Value> items;
        for (auto& e : n->elements) items.push_back(eval(e, env));
        return Value::array(std::move(items));
    }
    if (auto n = as<HashLit>(node)) {
        auto h = std::make_shared<RHash>();
        for (auto& [k, v] : n->pairs) h->set(eval(k, env), eval(v, env));
        return Value{h};
    }
    if (auto n = as<RangeLit>(node)) {
        auto r = std::make_shared<RRange>();
        r->lo = eval(n->lo, env);
        r->hi = eval(n->hi, env);
        r->exclusive = n->exclusive;
        return Value{r};
    }

    if (auto n = as<VarRef>(node)) {
        switch (n->kind) {
            case VarKind::Local: {
                if (Value* p = env->find(n->name)) return *p;
                // not a local: treat as zero-arg method call on self
                return call_method(self_, n->name, {}, nullptr);
            }
            case VarKind::Instance: {
                if (self_.is_object()) {
                    auto& iv = self_.as_object()->ivars;
                    auto it = iv.find(n->name);
                    return it == iv.end() ? Value::nil() : it->second;
                }
                return Value::nil();
            }
            case VarKind::Global: {
                auto it = global_vars_.find(n->name);
                return it == global_vars_.end() ? Value::nil() : it->second;
            }
            case VarKind::Class: {
                for (RClass* c = current_class_.get(); c; c = c->superclass.get()) {
                    auto it = c->class_vars.find(n->name);
                    if (it != c->class_vars.end()) return it->second;
                }
                return Value::nil();
            }
            case VarKind::Constant:
                return lookup_constant(n->name);
        }
    }

    if (auto n = as<Assign>(node)) return eval_assign(n, env);
    if (auto n = as<OpAssign>(node)) return eval_opassign(n, env);
    if (auto n = as<MultiAssign>(node)) return eval_multiassign(n, env);

    if (auto n = as<BinaryOp>(node)) {
        Value l = eval(n->lhs, env);
        Value r = eval(n->rhs, env);
        return eval_binary(n->op, l, r, n->line);
    }
    if (auto n = as<UnaryOp>(node)) {
        Value v = eval(n->operand, env);
        if (n->op == "-") {
            if (v.is_int()) return Value::integer(-v.as_int());
            if (v.is_float()) return Value::floating(-v.as_float());
            return call_method(v, "-@", {}, nullptr);
        }
        if (n->op == "+") return v;
        if (n->op == "~" && v.is_int()) return Value::integer(~v.as_int());
        return v;
    }
    if (auto n = as<NotOp>(node)) return Value::boolean(!eval(n->operand, env).truthy());
    if (auto n = as<LogicalOp>(node)) {
        Value l = eval(n->lhs, env);
        if (n->is_and) return l.truthy() ? eval(n->rhs, env) : l;
        return l.truthy() ? l : eval(n->rhs, env);
    }

    if (auto n = as<IndexGet>(node)) {
        Value recv = eval(n->recv, env);
        std::vector<Value> args;
        for (auto& a : n->args) args.push_back(eval(a, env));
        return call_method(recv, "[]", args, nullptr);
    }

    if (auto n = as<MethodCall>(node)) return eval_call(n, env);
    if (auto n = as<IfNode>(node)) return eval_if(n, env);
    if (auto n = as<WhileNode>(node)) return eval_while(n, env);
    if (auto n = as<ForNode>(node)) return eval_for(n, env);
    if (auto n = as<CaseNode>(node)) return eval_case(n, env);
    if (auto n = as<ClassDef>(node)) return eval_class(n, env);
    if (auto n = as<DefNode>(node)) return eval_def(n, env);
    if (auto n = as<BeginNode>(node)) return eval_begin(n, env);
    if (auto n = as<Body>(node)) return eval_body(node, env);

    if (auto n = as<ReturnNode>(node)) throw ReturnExc{n->value ? eval(n->value, env) : Value::nil()};
    if (auto n = as<BreakNode>(node)) throw BreakExc{n->value ? eval(n->value, env) : Value::nil()};
    if (auto n = as<NextNode>(node)) throw NextExc{n->value ? eval(n->value, env) : Value::nil()};
    if (auto n = as<YieldNode>(node)) {
        if (!current_block_) raise("LocalJumpError", "no block given (yield)");
        std::vector<Value> args;
        for (auto& a : n->args) args.push_back(eval(a, env));
        return call_proc(current_block_, std::move(args));
    }

    throw std::runtime_error("eval: unhandled AST node");
}

// ---- Assignment -------------------------------------------------------------

void Interpreter::assign_to(const NodePtr& target, const Value& val, EnvPtr env) {
    if (auto v = as<VarRef>(target)) {
        switch (v->kind) {
            case VarKind::Local: env->set(v->name, val); return;
            case VarKind::Instance:
                if (self_.is_object()) self_.as_object()->ivars[v->name] = val;
                return;
            case VarKind::Global: global_vars_[v->name] = val; return;
            case VarKind::Class:
                if (current_class_) current_class_->class_vars[v->name] = val;
                return;
            case VarKind::Constant:
                if (current_class_) current_class_->constants[v->name] = val;
                else top_constants_[v->name] = val;
                return;
        }
    }
    if (auto idx = as<IndexGet>(target)) {
        Value recv = eval(idx->recv, env);
        std::vector<Value> args;
        for (auto& a : idx->args) args.push_back(eval(a, env));
        args.push_back(val);
        call_method(recv, "[]=", args, nullptr);
        return;
    }
    if (auto call = as<MethodCall>(target)) {
        // attribute setter:  obj.attr = val
        Value recv = call->recv ? eval(call->recv, env) : self_;
        call_method(recv, call->name + "=", {val}, nullptr);
        return;
    }
    throw std::runtime_error("invalid assignment target");
}

Value Interpreter::eval_assign(const std::shared_ptr<Assign>& n, EnvPtr env) {
    Value v = eval(n->value, env);
    assign_to(n->target, v, env);
    return v;
}

Value Interpreter::eval_opassign(const std::shared_ptr<OpAssign>& n, EnvPtr env) {
    // Evaluate current value of the target.
    Value cur;
    bool defined = true;
    if (auto vr = as<VarRef>(n->target)) {
        if (vr->kind == VarKind::Local) {
            Value* p = env->find(vr->name);
            if (p) cur = *p; else { cur = Value::nil(); defined = false; }
        } else cur = eval(n->target, env);
    } else {
        cur = eval(n->target, env);
    }

    if (n->op == "||") {
        if (cur.truthy()) return cur;
        Value v = eval(n->value, env);
        assign_to(n->target, v, env);
        return v;
    }
    if (n->op == "&&") {
        if (!cur.truthy()) return cur;
        Value v = eval(n->value, env);
        assign_to(n->target, v, env);
        return v;
    }
    Value rhs = eval(n->value, env);
    Value result = eval_binary(n->op, cur, rhs, n->line);
    assign_to(n->target, result, env);
    return result;
}

Value Interpreter::eval_multiassign(const std::shared_ptr<MultiAssign>& n, EnvPtr env) {
    std::vector<Value> values;
    if (n->values.size() == 1) {
        Value v = eval(n->values[0], env);
        if (v.is_array()) values = v.as_array()->items;
        else values.push_back(v);
    } else {
        for (auto& e : n->values) values.push_back(eval(e, env));
    }
    if (n->splat_index < 0) {
        for (std::size_t i = 0; i < n->targets.size(); i++) {
            Value v = i < values.size() ? values[i] : Value::nil();
            assign_to(n->targets[i], v, env);
        }
    } else {
        int nt = int(n->targets.size());
        int after = nt - n->splat_index - 1;   // targets following the splat
        int vi = 0;
        for (int i = 0; i < n->splat_index; i++)
            assign_to(n->targets[i], vi < (int)values.size() ? values[vi++] : Value::nil(), env);
        int splat_count = std::max(0, (int)values.size() - vi - after);
        std::vector<Value> mid;
        for (int k = 0; k < splat_count; k++) mid.push_back(values[vi++]);
        assign_to(n->targets[n->splat_index], Value::array(std::move(mid)), env);
        for (int i = n->splat_index + 1; i < nt; i++)
            assign_to(n->targets[i], vi < (int)values.size() ? values[vi++] : Value::nil(), env);
    }
    return Value::array(values);
}

// ---- Binary operators -------------------------------------------------------

Value Interpreter::eval_binary(const std::string& op, const Value& l, const Value& r, int line) {
    if (op == "==") return Value::boolean(rb_equal(l, r));
    if (op == "!=") return Value::boolean(!rb_equal(l, r));

    if (l.is_number() && r.is_number()) {
        bool fl = l.is_float() || r.is_float();
        if (op == "+") return fl ? Value::floating(l.to_double()+r.to_double()) : Value::integer(l.as_int()+r.as_int());
        if (op == "-") return fl ? Value::floating(l.to_double()-r.to_double()) : Value::integer(l.as_int()-r.as_int());
        if (op == "*") return fl ? Value::floating(l.to_double()*r.to_double()) : Value::integer(l.as_int()*r.as_int());
        if (op == "/") {
            if (fl) return Value::floating(l.to_double()/r.to_double());
            if (r.as_int() == 0) raise("ZeroDivisionError", "divided by 0");
            // Ruby integer division floors toward negative infinity
            std::int64_t a = l.as_int(), b = r.as_int();
            std::int64_t q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
            return Value::integer(q);
        }
        if (op == "%") {
            if (fl) { double m = std::fmod(l.to_double(), r.to_double()); if (m != 0 && (m<0)!=(r.to_double()<0)) m += r.to_double(); return Value::floating(m); }
            if (r.as_int() == 0) raise("ZeroDivisionError", "divided by 0");
            std::int64_t a = l.as_int(), b = r.as_int();
            std::int64_t m = a % b; if (m != 0 && (m<0)!=(b<0)) m += b;
            return Value::integer(m);
        }
        if (op == "**") {
            if (fl || r.as_int() < 0) return Value::floating(std::pow(l.to_double(), r.to_double()));
            std::int64_t base = l.as_int(), e = r.as_int(), res = 1;
            while (e-- > 0) res *= base;
            return Value::integer(res);
        }
        if (op == "<") return Value::boolean(l.to_double() < r.to_double());
        if (op == ">") return Value::boolean(l.to_double() > r.to_double());
        if (op == "<=") return Value::boolean(l.to_double() <= r.to_double());
        if (op == ">=") return Value::boolean(l.to_double() >= r.to_double());
        if (op == "<=>") return Value::integer(l.to_double()<r.to_double()?-1:(l.to_double()>r.to_double()?1:0));
        if (!fl) {
            if (op == "&") return Value::integer(l.as_int() & r.as_int());
            if (op == "|") return Value::integer(l.as_int() | r.as_int());
            if (op == "^") return Value::integer(l.as_int() ^ r.as_int());
            if (op == "<<") return Value::integer(l.as_int() << r.as_int());
            if (op == ">>") return Value::integer(l.as_int() >> r.as_int());
        }
    }

    // Everything else dispatches as a method (string +, array +, user operators).
    return call_method(l, op, {r}, nullptr);
}

// ---- Control flow -----------------------------------------------------------

Value Interpreter::eval_if(const std::shared_ptr<IfNode>& n, EnvPtr env) {
    if (eval(n->cond, env).truthy()) return eval(n->then_body, env);
    if (n->else_body) return eval(n->else_body, env);
    return Value::nil();
}

Value Interpreter::eval_while(const std::shared_ptr<WhileNode>& n, EnvPtr env) {
    Value result = Value::nil();
    for (;;) {
        bool c = eval(n->cond, env).truthy();
        if (n->until) c = !c;
        if (!c) break;
        try {
            eval(n->body, env);
        } catch (BreakExc& b) { return b.value; }
          catch (NextExc&) { continue; }
    }
    return result;
}

Value Interpreter::eval_for(const std::shared_ptr<ForNode>& n, EnvPtr env) {
    Value iter = eval(n->iter, env);
    std::vector<Value> items;
    if (iter.is_array()) items = iter.as_array()->items;
    else if (iter.is_range()) {
        auto& rg = *iter.as_range();
        if (rg.lo.is_int() && rg.hi.is_int()) {
            std::int64_t hi = rg.hi.as_int();
            for (std::int64_t i = rg.lo.as_int(); rg.exclusive ? i < hi : i <= hi; i++)
                items.push_back(Value::integer(i));
        }
    }
    for (auto& it : items) {
        if (n->vars.size() == 1) env->set(n->vars[0], it);
        else if (it.is_array()) {
            for (std::size_t i = 0; i < n->vars.size(); i++)
                env->set(n->vars[i], i < it.as_array()->items.size() ? it.as_array()->items[i] : Value::nil());
        }
        try { eval(n->body, env); }
        catch (BreakExc& b) { return b.value; }
        catch (NextExc&) { continue; }
    }
    return iter;
}

Value Interpreter::eval_case(const std::shared_ptr<CaseNode>& n, EnvPtr env) {
    if (n->subject) {
        Value subj = eval(n->subject, env);
        for (auto& wc : n->whens) {
            for (auto& vexpr : wc.values) {
                Value cand = eval(vexpr, env);
                // case uses ===
                Value m = call_method(cand, "===", {subj}, nullptr);
                if (m.truthy()) return eval(wc.body, env);
            }
        }
    } else {
        for (auto& wc : n->whens) {
            for (auto& vexpr : wc.values) {
                if (eval(vexpr, env).truthy()) return eval(wc.body, env);
            }
        }
    }
    if (n->else_body) return eval(n->else_body, env);
    return Value::nil();
}

Value Interpreter::eval_begin(const std::shared_ptr<BeginNode>& n, EnvPtr env) {
    Value result = Value::nil();
    try {
        result = eval(n->body, env);
    } catch (RubyError& err) {
        bool handled = false;
        for (auto& rc : n->rescues) {
            bool matches = rc.exception_types.empty();
            for (auto& te : rc.exception_types) {
                Value tc = eval(te, env);
                if (tc.is_class() && err.exception.is_object()) {
                    for (RClass* c = err.exception.as_object()->klass.get(); c; c = c->superclass.get())
                        if (c == tc.as_class().get()) { matches = true; break; }
                }
                if (matches) break;
            }
            if (!matches && rc.exception_types.empty()) matches = true;
            if (matches) {
                if (!rc.var.empty()) env->set(rc.var, err.exception);
                try { result = eval(rc.body, env); }
                catch (...) { if (n->ensure_body) eval(n->ensure_body, env); throw; }
                handled = true;
                break;
            }
        }
        if (!handled) { if (n->ensure_body) eval(n->ensure_body, env); throw; }
    }
    if (n->ensure_body) eval(n->ensure_body, env);
    return result;
}

// ---- Definitions ------------------------------------------------------------

Value Interpreter::eval_def(const std::shared_ptr<DefNode>& n, EnvPtr env) {
    Method m;
    m.def = n.get();
    if (n->singleton) {
        // def self.x  -> static method on current class
        if (current_class_) current_class_->static_methods[n->name] = m;
        else if (self_.is_object()) {
            // define on main object's class
            self_.as_object()->klass->static_methods[n->name] = m;
        }
    } else if (current_class_) {
        current_class_->methods[n->name] = m;
    } else {
        // top-level method -> private method on Object
        builtin_classes_["Object"]->methods[n->name] = m;
    }
    return Value::symbol(n->name);
}

Value Interpreter::eval_class(const std::shared_ptr<ClassDef>& n, EnvPtr env) {
    // Resolve (or create) the class. Support a single-segment name.
    std::string name = n->name;
    auto npos = name.rfind("::");
    std::string simple = npos == std::string::npos ? name : name.substr(npos + 2);

    std::shared_ptr<RClass> cls;
    // existing constant?
    Value existing;
    bool found = false;
    if (current_class_ && current_class_->constants.count(simple)) { existing = current_class_->constants[simple]; found = true; }
    else if (top_constants_.count(simple)) { existing = top_constants_[simple]; found = true; }

    if (found && existing.is_class()) {
        cls = existing.as_class();
    } else {
        cls = std::make_shared<RClass>();
        cls->name = simple;
        cls->is_module = n->is_module;
        cls->superclass = n->is_module ? nullptr : builtin_classes_["Object"];
        if (n->superclass) {
            Value sup = eval(n->superclass, env);
            if (sup.is_class()) cls->superclass = sup.as_class();
        }
        if (current_class_) current_class_->constants[simple] = Value{cls};
        else top_constants_[simple] = Value{cls};
    }

    // Evaluate the body with current_class_ = cls and self = the class.
    auto saved_self = self_;
    auto saved_class = current_class_;
    self_ = Value{cls};
    current_class_ = cls;
    auto body_env = std::make_shared<Environment>();
    Value result = Value::nil();
    try {
        result = eval(n->body, body_env);
    } catch (...) {
        self_ = saved_self; current_class_ = saved_class; throw;
    }
    self_ = saved_self;
    current_class_ = saved_class;
    return result;
}

// ---- Constants --------------------------------------------------------------

Value Interpreter::lookup_constant(const std::string& name) {
    for (RClass* c = current_class_.get(); c; c = c->superclass.get()) {
        auto it = c->constants.find(name);
        if (it != c->constants.end()) return it->second;
    }
    auto it = top_constants_.find(name);
    if (it != top_constants_.end()) return it->second;
    raise("NameError", "uninitialized constant " + name);
}

// ---- Calls ------------------------------------------------------------------

void Interpreter::bind_params(const std::vector<Param>& params, std::vector<Value>& args,
                              EnvPtr env, std::shared_ptr<RProc> block) {
    std::vector<const Param*> leading, trailing;
    const Param* splat = nullptr;
    const Param* blockp = nullptr;
    bool seen_splat = false;
    for (auto& p : params) {
        if (p.kind == ParamKind::Block) blockp = &p;
        else if (p.kind == ParamKind::KeywordSplat) { /* collect leftover hash: ignore */ }
        else if (p.kind == ParamKind::Splat) { splat = &p; seen_splat = true; }
        else if (!seen_splat) leading.push_back(&p);
        else trailing.push_back(&p);
    }
    int total = int(args.size());
    int trailing_count = int(trailing.size());
    int idx = 0;
    int limit = total - trailing_count;
    if (limit < 0) limit = 0;
    for (auto* p : leading) {
        if (idx < limit) env->declare(p->name, args[idx++]);
        else if (p->kind == ParamKind::Optional && p->default_value)
            env->declare(p->name, eval(p->default_value, env));
        else env->declare(p->name, Value::nil());
    }
    if (splat) {
        std::vector<Value> rest;
        while (idx < limit) rest.push_back(args[idx++]);
        if (!splat->name.empty()) env->declare(splat->name, Value::array(std::move(rest)));
    }
    for (auto* p : trailing) {
        if (idx < total) env->declare(p->name, args[idx++]);
        else env->declare(p->name, Value::nil());
    }
    if (blockp && !blockp->name.empty())
        env->declare(blockp->name, block ? Value{block} : Value::nil());
}

Value Interpreter::call_proc(const std::shared_ptr<RProc>& proc, std::vector<Value> args) {
    // Block auto-splat: a single array argument spreads across multiple params.
    int real_params = 0;
    for (auto& p : proc->params)
        if (p.kind != ParamKind::Block) real_params++;
    if (real_params > 1 && args.size() == 1 && args[0].is_array())
        args = args[0].as_array()->items;

    auto penv = std::make_shared<Environment>();
    penv->parent = proc->closure;
    penv->is_block = true;
    bind_params(proc->params, args, penv, nullptr);

    auto saved_self = self_;
    auto saved_block = current_block_;
    auto saved_mclass = current_method_class_;
    self_ = proc->self;
    current_method_class_ = proc->defining_class;

    Value result = Value::nil();
    try {
        result = eval(proc->body, penv);
    } catch (NextExc& nx) {
        result = nx.value;
    } catch (...) {
        self_ = saved_self; current_block_ = saved_block; current_method_class_ = saved_mclass;
        throw;
    }
    self_ = saved_self;
    current_block_ = saved_block;
    current_method_class_ = saved_mclass;
    return result;
}

Value Interpreter::call_method(Value recv, const std::string& name,
                               std::vector<Value> args, std::shared_ptr<RProc> block) {
    // Class receivers: static methods / built-in class methods / new.
    if (recv.is_class()) {
        auto cls = recv.as_class();
        if (auto it = cls->static_methods.find(name); it != cls->static_methods.end()) {
            // run static method
            const DefNode* def = it->second.def;
            auto menv = std::make_shared<Environment>();
            bind_params(def->params, args, menv, block);
            auto s_self=self_; auto s_cls=current_class_; auto s_blk=current_block_;
            auto s_mc=current_method_class_; auto s_mn=current_method_name_;
            self_ = recv; current_class_ = cls; current_block_ = block;
            current_method_class_ = cls; current_method_name_ = name;
            Value result = Value::nil();
            try { result = eval(def->body, menv); }
            catch (ReturnExc& r) { result = r.value; }
            catch (...) { self_=s_self;current_class_=s_cls;current_block_=s_blk;current_method_class_=s_mc;current_method_name_=s_mn; throw; }
            self_=s_self;current_class_=s_cls;current_block_=s_blk;current_method_class_=s_mc;current_method_name_=s_mn;
            return result;
        }
        Value cresult;
        if (class_builtin(cls, name, args, block, cresult)) return cresult;
        if (name == "new") {
            auto obj = std::make_shared<RObject>();
            obj->klass = cls;
            Value ov{obj};
            if (cls->lookup("initialize"))
                call_method(ov, "initialize", args, block);
            return ov;
        }
        if (name == "allocate") {
            auto obj = std::make_shared<RObject>();
            obj->klass = cls;
            return Value{obj};
        }
        // class-level universal methods (respond_to?, is_a?, etc.)
        Value ures;
        if (universal_method(recv, name, args, block, ures)) return ures;
    }

    // User-defined instance method (walks ancestry).
    auto cls = class_of(recv);
    std::shared_ptr<RClass> owner;
    Method* m = nullptr;
    for (std::shared_ptr<RClass> c = cls; c; c = c->superclass) {
        auto it = c->methods.find(name);
        if (it != c->methods.end()) { m = &it->second; owner = c; break; }
    }
    if (m && m->def) {
        const DefNode* def = m->def;
        auto menv = std::make_shared<Environment>();
        bind_params(def->params, args, menv, block);
        auto s_self=self_; auto s_cls=current_class_; auto s_blk=current_block_;
        auto s_mc=current_method_class_; auto s_mn=current_method_name_;
        self_ = recv;
        current_class_ = owner;
        current_block_ = block;
        current_method_class_ = owner;
        current_method_name_ = name;
        Value result = Value::nil();
        try { result = eval(def->body, menv); }
        catch (ReturnExc& r) { result = r.value; }
        catch (...) { self_=s_self;current_class_=s_cls;current_block_=s_blk;current_method_class_=s_mc;current_method_name_=s_mn; throw; }
        self_=s_self;current_class_=s_cls;current_block_=s_blk;current_method_class_=s_mc;current_method_name_=s_mn;
        return result;
    }
    if (m && m->native) {
        return m->native(*this, recv, args, block);
    }

    // Built-in instance methods by type.
    Value result;
    if (builtin_method(recv, name, args, block, result)) return result;

    // Comparable-style fallback via <=> for user objects.
    if ((name=="<"||name==">"||name=="<="||name==">="||name=="==") && recv.is_object()) {
        if (recv.as_object()->klass->lookup("<=>")) {
            Value c = call_method(recv, "<=>", {args[0]}, nullptr);
            if (c.is_int()) {
                int cc = int(c.as_int());
                if (name=="<") return Value::boolean(cc<0);
                if (name==">") return Value::boolean(cc>0);
                if (name=="<=") return Value::boolean(cc<=0);
                if (name==">=") return Value::boolean(cc>=0);
                if (name=="==") return Value::boolean(cc==0);
            }
        }
    }

    // Kernel methods (puts, p, etc.) available everywhere.
    if (kernel_method(name, args, block, result)) return result;

    raise("NoMethodError", "undefined method '" + name + "' for " +
          (recv.is_nil() ? "nil" : class_of(recv)->name));
}

Value Interpreter::eval_call(const std::shared_ptr<MethodCall>& call, EnvPtr env) {
    int line = call->line;

    // lambda / proc literal
    if (!call->recv && (call->name == "lambda" || call->name == "proc") && call->has_block) {
        auto proc = std::make_shared<RProc>();
        proc->params = call->block_params;
        proc->body = call->block_body;
        proc->closure = env;
        proc->self = self_;
        proc->defining_class = current_method_class_;
        proc->is_lambda = (call->name == "lambda");
        return Value{proc};
    }

    // super
    if (!call->recv && call->name == "super") {
        if (!current_method_class_ || !current_method_class_->superclass)
            raise("RuntimeError", "super called outside of method");
        std::vector<Value> args;
        for (auto& a : call->args) args.push_back(eval(a, env));
        std::shared_ptr<RClass> owner;
        Method* m = nullptr;
        for (std::shared_ptr<RClass> c = current_method_class_->superclass; c; c = c->superclass) {
            auto it = c->methods.find(current_method_name_);
            if (it != c->methods.end()) { m=&it->second; owner=c; break; }
        }
        if (m && m->def) {
            const DefNode* def = m->def;
            auto menv = std::make_shared<Environment>();
            bind_params(def->params, args, menv, current_block_);
            auto s_mc=current_method_class_;
            current_method_class_ = owner;
            Value result = Value::nil();
            try { result = eval(def->body, menv); }
            catch (ReturnExc& r) { result = r.value; }
            catch(...) { current_method_class_=s_mc; throw; }
            current_method_class_ = s_mc;
            return result;
        }
        // builtin super (e.g. initialize) -> no-op
        return Value::nil();
    }

    // Build attached block, if any.
    std::shared_ptr<RProc> block;
    if (call->has_block) {
        block = std::make_shared<RProc>();
        block->params = call->block_params;
        block->body = call->block_body;
        block->closure = env;
        block->self = self_;
        block->defining_class = current_method_class_;
        block->is_lambda = false;
    } else if (call->block_pass) {
        Value bp = eval(call->block_pass, env);
        if (bp.is_proc()) block = bp.as_proc();
        else if (bp.is_symbol()) {
            // &:sym -> block calling the method named sym on its argument
            auto sym = bp.as_symbol().name;
            auto proc = std::make_shared<RProc>();
            // synthesize: { |x| x.sym }
            auto body = std::make_shared<Body>();
            auto mc = std::make_shared<MethodCall>();
            auto arg = std::make_shared<VarRef>(); arg->kind=VarKind::Local; arg->name="__x";
            mc->recv = arg; mc->name = sym;
            body->stmts.push_back(mc);
            Param p; p.name = "__x"; proc->params.push_back(p);
            proc->body = body; proc->closure = env; proc->self = self_;
            block = proc;
        }
    }

    // Evaluate arguments (expanding splats).
    std::vector<Value> args;
    for (std::size_t i = 0; i < call->args.size(); i++) {
        Value a = eval(call->args[i], env);
        bool splat = i < call->arg_splat.size() && call->arg_splat[i];
        if (splat && a.is_array()) {
            for (auto& el : a.as_array()->items) args.push_back(el);
        } else if (splat && a.is_range()) {
            Value arr = call_method(a, "to_a", {}, nullptr);
            for (auto& el : arr.as_array()->items) args.push_back(el);
        } else {
            args.push_back(a);
        }
    }

    // Constant scope access  recv::Const
    if (call->name.rfind("::", 0) == 0) {
        Value recv = eval(call->recv, env);
        std::string cname = call->name.substr(2);
        if (recv.is_class()) {
            auto& consts = recv.as_class()->constants;
            auto it = consts.find(cname);
            if (it != consts.end()) return it->second;
        }
        return lookup_constant(cname);
    }

    Value recv;
    if (call->recv) {
        recv = eval(call->recv, env);
        if (call->safe_nav && recv.is_nil()) return Value::nil();
    } else {
        recv = self_;
    }

    return call_method(recv, call->name, std::move(args), block);
}

} // namespace rb
