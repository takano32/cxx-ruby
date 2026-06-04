// builtins.cpp - to_s/inspect, equality, comparison and built-in methods.
#include "interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <random>
#include <sstream>

namespace rb {

static std::mt19937_64 g_rng{std::random_device{}()};

static std::string fmt_float(double d) {
    if (std::isinf(d)) return d < 0 ? "-Infinity" : "Infinity";
    if (std::isnan(d)) return "NaN";
    char buf[64];
    for (int prec = 1; prec <= 17; prec++) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, d);
        if (std::strtod(buf, nullptr) == d) break;
    }
    std::string s = buf;
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos &&
        s.find("inf") == std::string::npos && s.find("nan") == std::string::npos)
        s += ".0";
    return s;
}

// ---- to_s / inspect ---------------------------------------------------------

std::string Interpreter::to_s(const Value& v) {
    if (v.is_nil()) return "";
    if (v.is_bool()) return v.as_bool() ? "true" : "false";
    if (v.is_int()) return std::to_string(v.as_int());
    if (v.is_float()) return fmt_float(v.as_float());
    if (v.is_symbol()) return v.as_symbol().name;
    if (v.is_string()) return v.as_string()->s;
    if (v.is_array()) return inspect(v);
    if (v.is_hash()) return inspect(v);
    if (v.is_range()) {
        auto& r = *v.as_range();
        return to_s(r.lo) + (r.exclusive ? "..." : "..") + to_s(r.hi);
    }
    if (v.is_proc()) return "#<Proc>";
    if (v.is_class()) return v.as_class()->name;
    if (v.is_object()) {
        auto obj = v.as_object();
        if (obj->klass->lookup("to_s")) {
            Value r = const_cast<Interpreter*>(this)->call_method(v, "to_s", {}, nullptr);
            if (r.is_string()) return r.as_string()->s;
            return to_s(r);
        }
        // exception objects: show their message
        return "#<" + obj->klass->name + ">";
    }
    return "";
}

std::string Interpreter::inspect(const Value& v) {
    if (v.is_nil()) return "nil";
    if (v.is_string()) {
        std::string out = "\"";
        for (char c : v.as_string()->s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\t': out += "\\t"; break;
                case '\r': out += "\\r"; break;
                case '\033': out += "\\e"; break;
                default: out += c;
            }
        }
        return out + "\"";
    }
    if (v.is_symbol()) return ":" + v.as_symbol().name;
    if (v.is_array()) {
        std::string out = "[";
        auto& items = v.as_array()->items;
        for (std::size_t i = 0; i < items.size(); i++) {
            if (i) out += ", ";
            out += inspect(items[i]);
        }
        return out + "]";
    }
    if (v.is_hash()) {
        std::string out = "{";
        auto& e = v.as_hash()->entries;
        for (std::size_t i = 0; i < e.size(); i++) {
            if (i) out += ", ";
            if (e[i].first.is_symbol())
                out += e[i].first.as_symbol().name + ": " + inspect(e[i].second);
            else
                out += inspect(e[i].first) + " => " + inspect(e[i].second);
        }
        return out + "}";
    }
    if (v.is_object()) {
        auto obj = v.as_object();
        if (obj->klass->lookup("inspect")) {
            Value r = const_cast<Interpreter*>(this)->call_method(v, "inspect", {}, nullptr);
            return to_s(r);
        }
        std::string out = "#<" + obj->klass->name;
        bool first = true;
        for (auto& [k, val] : obj->ivars) {
            out += (first ? " " : ", ");
            out += k + "=" + inspect(val);
            first = false;
        }
        return out + ">";
    }
    return to_s(v);
}

// ---- Equality / comparison --------------------------------------------------

bool Interpreter::rb_equal(const Value& a, const Value& b) {
    if (a.is_number() && b.is_number()) {
        if (a.is_int() && b.is_int()) return a.as_int() == b.as_int();
        return a.to_double() == b.to_double();
    }
    if (a.v.index() != b.v.index()) {
        if (a.is_object() && a.as_object()->klass->lookup("==")) {
            Value r = call_method(const_cast<Value&>(a), "==", {b}, nullptr);
            return r.truthy();
        }
        return false;
    }
    if (a.is_nil()) return true;
    if (a.is_bool()) return a.as_bool() == b.as_bool();
    if (a.is_symbol()) return a.as_symbol().name == b.as_symbol().name;
    if (a.is_string()) return a.as_string()->s == b.as_string()->s;
    if (a.is_array()) {
        auto& x = a.as_array()->items; auto& y = b.as_array()->items;
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i < x.size(); i++) if (!rb_equal(x[i], y[i])) return false;
        return true;
    }
    if (a.is_hash()) {
        auto& x = a.as_hash()->entries; auto& y = *b.as_hash();
        if (x.size() != y.entries.size()) return false;
        for (auto& [k, val] : x) { int i = y.find(k); if (i < 0 || !rb_equal(val, y.entries[i].second)) return false; }
        return true;
    }
    if (a.is_range()) {
        auto& x = *a.as_range(); auto& y = *b.as_range();
        return rb_equal(x.lo, y.lo) && rb_equal(x.hi, y.hi) && x.exclusive == y.exclusive;
    }
    if (a.is_object()) {
        if (a.as_object()->klass->lookup("==")) {
            Value r = call_method(const_cast<Value&>(a), "==", {b}, nullptr);
            return r.truthy();
        }
        return a.as_object().get() == b.as_object().get();
    }
    if (a.is_class()) return a.as_class().get() == b.as_class().get();
    if (a.is_proc()) return a.as_proc().get() == b.as_proc().get();
    return false;
}

int Interpreter::rb_compare(const Value& a, const Value& b) {
    if (a.is_number() && b.is_number()) {
        double x = a.to_double(), y = b.to_double();
        return x < y ? -1 : (x > y ? 1 : 0);
    }
    if (a.is_string() && b.is_string()) {
        int c = a.as_string()->s.compare(b.as_string()->s);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (a.is_symbol() && b.is_symbol()) {
        int c = a.as_symbol().name.compare(b.as_symbol().name);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (a.is_array() && b.is_array()) {
        auto& x = a.as_array()->items; auto& y = b.as_array()->items;
        for (std::size_t i = 0; i < x.size() && i < y.size(); i++) {
            int c = rb_compare(x[i], y[i]);
            if (c) return c;
        }
        return x.size() < y.size() ? -1 : (x.size() > y.size() ? 1 : 0);
    }
    if (a.is_object() && a.as_object()->klass->lookup("<=>")) {
        Value r = call_method(const_cast<Value&>(a), "<=>", {b}, nullptr);
        if (r.is_int()) return int(r.as_int());
    }
    raise("ArgumentError", "comparison failed");
}

// ---- Exceptions -------------------------------------------------------------

Value Interpreter::make_exception(const std::string& klass, const std::string& msg) {
    auto it = builtin_classes_.find(klass);
    std::shared_ptr<RClass> cls;
    if (it != builtin_classes_.end()) cls = it->second;
    else if (top_constants_.count(klass) && top_constants_[klass].is_class())
        cls = top_constants_[klass].as_class();
    else cls = builtin_classes_["RuntimeError"];
    auto obj = std::make_shared<RObject>();
    obj->klass = cls;
    obj->ivars["@message"] = Value::str(msg);
    return Value{obj};
}

void Interpreter::raise(const std::string& klass, const std::string& msg) {
    throw RubyError{make_exception(klass, msg), msg};
}

// ---- Kernel methods ---------------------------------------------------------

static void puts_value(Interpreter& in, const Value& v, std::string& out) {
    if (v.is_array()) {
        if (v.as_array()->items.empty()) { out += "\n"; return; }
        for (auto& el : v.as_array()->items) puts_value(in, el, out);
        return;
    }
    std::string s = in.to_s(v);
    out += s;
    if (s.empty() || s.back() != '\n') out += "\n";
}

bool Interpreter::kernel_method(const std::string& name, std::vector<Value>& args,
                                std::shared_ptr<RProc> block, Value& result) {
    if (name == "puts") {
        std::string out;
        if (args.empty()) out = "\n";
        else for (auto& a : args) {
            if (a.is_array() && a.as_array()->items.empty()) { out += "\n"; continue; }
            puts_value(*this, a, out);
        }
        std::cout << out;
        result = Value::nil();
        return true;
    }
    if (name == "print") {
        for (auto& a : args) std::cout << to_s(a);
        result = Value::nil();
        return true;
    }
    if (name == "p") {
        for (auto& a : args) std::cout << inspect(a) << "\n";
        if (args.empty()) result = Value::nil();
        else if (args.size() == 1) result = args[0];
        else result = Value::array(args);
        return true;
    }
    if (name == "pp") {
        for (auto& a : args) std::cout << inspect(a) << "\n";
        result = args.size() == 1 ? args[0] : Value::array(args);
        return true;
    }
    if (name == "require" || name == "require_relative") { result = Value::boolean(false); return true; }
    if (name == "raise" || name == "fail") {
        if (args.empty()) raise("RuntimeError", "unhandled exception");
        Value a = args[0];
        if (a.is_string()) throw RubyError{make_exception("RuntimeError", a.as_string()->s), a.as_string()->s};
        if (a.is_class()) {
            std::string msg = args.size() > 1 ? to_s(args[1]) : a.as_class()->name;
            auto obj = std::make_shared<RObject>();
            obj->klass = a.as_class();
            obj->ivars["@message"] = Value::str(msg);
            throw RubyError{Value{obj}, msg};
        }
        if (a.is_object()) {
            std::string msg = a.as_object()->ivars.count("@message")
                ? to_s(a.as_object()->ivars["@message"]) : a.as_object()->klass->name;
            throw RubyError{a, msg};
        }
        raise("RuntimeError", to_s(a));
    }
    if (name == "rand") {
        if (args.empty()) { result = Value::floating(std::uniform_real_distribution<double>(0,1)(g_rng)); return true; }
        if (args[0].is_int()) {
            std::int64_t n = args[0].as_int();
            if (n <= 0) { result = Value::floating(std::uniform_real_distribution<double>(0,1)(g_rng)); return true; }
            result = Value::integer(std::int64_t(std::uniform_int_distribution<std::int64_t>(0, n-1)(g_rng)));
            return true;
        }
        if (args[0].is_range()) {
            auto& r = *args[0].as_range();
            std::int64_t lo = r.lo.as_int(), hi = r.hi.as_int() - (r.exclusive ? 1 : 0);
            result = Value::integer(std::uniform_int_distribution<std::int64_t>(lo, hi)(g_rng));
            return true;
        }
        result = Value::floating(std::uniform_real_distribution<double>(0,1)(g_rng));
        return true;
    }
    if (name == "srand") { g_rng.seed(args.empty()?0:args[0].as_int()); result = Value::integer(0); return true; }
    if (name == "sleep") { result = Value::integer(0); return true; }
    if (name == "exit" || name == "exit!") { std::exit(args.empty()?0:(args[0].is_int()?int(args[0].as_int()):(args[0].truthy()?0:1))); }
    if (name == "abort") { if(!args.empty()) std::cerr << to_s(args[0]) << "\n"; std::exit(1); }
    if (name == "block_given?") { result = Value::boolean(current_block_ != nullptr); return true; }
    if (name == "loop") {
        if (!block) { result = Value::nil(); return true; }
        try { for (;;) { try { call_proc(block, {}); } catch (NextExc&) {} } }
        catch (BreakExc& b) { result = b.value; return true; }
        catch (RubyError& e) {
            if (e.exception.is_object()) {
                for (RClass* c = e.exception.as_object()->klass.get(); c; c = c->superclass.get())
                    if (c == builtin_classes_["StopIteration"].get()) { result = Value::nil(); return true; }
            }
            throw;
        }
    }
    if (name == "format" || name == "sprintf") {
        result = Value::str(sprintf_impl(args));
        return true;
    }
    if (name == "printf") { for (;;) { std::cout << sprintf_impl(args); break; } result = Value::nil(); return true; }
    if (name == "Integer") {
        if (args[0].is_string()) { try { result = Value::integer(std::stoll(args[0].as_string()->s)); } catch (...) { raise("ArgumentError", "invalid value for Integer()"); } }
        else if (args[0].is_float()) result = Value::integer(std::int64_t(args[0].as_float()));
        else result = args[0];
        return true;
    }
    if (name == "Float") {
        if (args[0].is_string()) { try { result = Value::floating(std::stod(args[0].as_string()->s)); } catch (...) { raise("ArgumentError", "invalid value for Float()"); } }
        else result = Value::floating(args[0].to_double());
        return true;
    }
    if (name == "String") { result = Value::str(to_s(args[0])); return true; }
    if (name == "Array") {
        if (args[0].is_array()) result = args[0];
        else if (args[0].is_nil()) result = Value::array();
        else result = Value::array({args[0]});
        return true;
    }
    if (name == "gets") { std::string line; if (std::getline(std::cin, line)) result = Value::str(line + "\n"); else result = Value::nil(); return true; }
    if (name == "freeze" || name == "tap") { result = self_; return true; }

    // attr_* and module-ish helpers run in class body context.
    if (name == "attr_accessor" || name == "attr_reader" || name == "attr_writer") {
        if (!current_class_) { result = Value::nil(); return true; }
        for (auto& a : args) {
            std::string field = a.is_symbol() ? a.as_symbol().name : to_s(a);
            std::string ivar = "@" + field;
            if (name != "attr_writer") {
                auto def = std::make_shared<DefNode>();
                def->name = field;
                auto body = std::make_shared<Body>();
                auto ref = std::make_shared<VarRef>(); ref->kind = VarKind::Instance; ref->name = ivar;
                body->stmts.push_back(ref);
                def->body = body;
                attr_defs_.push_back(def); // keep AST alive
                Method m; m.def = def.get();
                current_class_->methods[field] = m;
            }
            if (name != "attr_reader") {
                auto def = std::make_shared<DefNode>();
                def->name = field + "=";
                Param p; p.name = "value"; def->params.push_back(p);
                auto body = std::make_shared<Body>();
                auto asn = std::make_shared<Assign>();
                auto ref = std::make_shared<VarRef>(); ref->kind = VarKind::Instance; ref->name = ivar;
                auto val = std::make_shared<VarRef>(); val->kind = VarKind::Local; val->name = "value";
                asn->target = ref; asn->value = val;
                body->stmts.push_back(asn);
                def->body = body;
                attr_defs_.push_back(def);
                Method m; m.def = def.get();
                current_class_->methods[field + "="] = m;
            }
        }
        result = Value::nil();
        return true;
    }
    if (name == "include" || name == "extend" || name == "private" || name == "public" ||
        name == "protected" || name == "module_function") {
        result = Value::nil();
        return true;
    }
    if (name == "proc" && block) {
        auto p = block; result = Value{p}; return true;
    }
    if (name == "lambda" && block) {
        block->is_lambda = true; result = Value{block}; return true;
    }
    return false;
}

std::string Interpreter::sprintf_impl(std::vector<Value>& args) {
    if (args.empty() || !args[0].is_string()) return "";
    const std::string& fmt = args[0].as_string()->s;
    std::string out;
    std::size_t ai = 1;
    for (std::size_t i = 0; i < fmt.size(); i++) {
        if (fmt[i] != '%') { out += fmt[i]; continue; }
        std::size_t j = i + 1;
        std::string spec = "%";
        while (j < fmt.size() && std::strchr("-+ 0#123456789.*", fmt[j])) { spec += fmt[j]; j++; }
        if (j >= fmt.size()) { out += spec; break; }
        char conv = fmt[j];
        spec += conv;
        char buf[128];
        Value a = ai < args.size() ? args[ai++] : Value::nil();
        switch (conv) {
            case '%': out += '%'; ai--; break;
            case 'd': case 'i': {
                std::string s2 = spec; s2.insert(s2.size()-1, "ll");
                std::snprintf(buf, sizeof buf, s2.c_str(), (long long)(a.is_float()?(long long)a.as_float():a.as_int())); out += buf; break;
            }
            case 'f': case 'e': case 'g': case 'E': case 'G':
                std::snprintf(buf, sizeof buf, spec.c_str(), a.to_double()); out += buf; break;
            case 'x': case 'X': case 'o': case 'b': {
                std::string s2 = spec; s2.insert(s2.size()-1, "ll");
                if (conv=='b') { // binary not in printf; do manually
                    std::int64_t n=a.as_int(); std::string bs; if(n==0) bs="0"; bool neg=n<0; unsigned long long u=neg?-n:n; while(u){bs=char('0'+(u&1))+bs;u>>=1;} if(neg)bs="-"+bs; out+=bs;
                } else { std::snprintf(buf, sizeof buf, s2.c_str(), (long long)a.as_int()); out += buf; }
                break;
            }
            case 's': { std::snprintf(buf, sizeof buf, spec.c_str(), to_s(a).c_str()); out += buf; break; }
            default: out += spec; break;
        }
        i = j;
    }
    return out;
}

} // namespace rb
