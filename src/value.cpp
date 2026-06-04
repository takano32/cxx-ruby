// value.cpp - small helpers for the object model.
#include "value.hpp"

namespace rb {

Value Value::str(std::string s) {
    return Value{std::make_shared<RString>(RString{std::move(s)})};
}
Value Value::array(std::vector<Value> items) {
    return Value{std::make_shared<RArray>(RArray{std::move(items)})};
}

// Structural equality used for hash keys (mirrors Ruby's eql?/hash semantics
// closely enough for the supported key types).
static bool key_equal(const Value& a, const Value& b) {
    if (a.v.index() != b.v.index()) {
        // allow int/float cross compare only when numerically equal? Ruby keys
        // 1 and 1.0 differ, so keep them distinct.
        return false;
    }
    if (a.is_nil()) return true;
    if (a.is_bool()) return a.as_bool() == b.as_bool();
    if (a.is_int()) return a.as_int() == b.as_int();
    if (a.is_float()) return a.as_float() == b.as_float();
    if (a.is_symbol()) return a.as_symbol().name == b.as_symbol().name;
    if (a.is_string()) return a.as_string()->s == b.as_string()->s;
    if (a.is_array()) {
        const auto& x = a.as_array()->items;
        const auto& y = b.as_array()->items;
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i < x.size(); i++)
            if (!key_equal(x[i], y[i])) return false;
        return true;
    }
    // reference identity for objects/classes/etc.
    return &a.v == &b.v ? true : false;
}

int RHash::find(const Value& key) const {
    for (std::size_t i = 0; i < entries.size(); i++)
        if (key_equal(entries[i].first, key)) return int(i);
    return -1;
}
Value RHash::get(const Value& key) const {
    int i = find(key);
    return i < 0 ? Value::nil() : entries[i].second;
}
void RHash::set(const Value& key, const Value& val) {
    int i = find(key);
    if (i < 0) entries.push_back({key, val});
    else entries[i].second = val;
}

Method* RClass::lookup(const std::string& name) {
    for (RClass* c = this; c; c = c->superclass.get()) {
        auto it = c->methods.find(name);
        if (it != c->methods.end()) return &it->second;
    }
    return nullptr;
}

} // namespace rb
