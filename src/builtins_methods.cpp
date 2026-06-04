// builtins_methods.cpp - per-type built-in instance methods.
#include "interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <sstream>

namespace rb {

static Value yield1(Interpreter& in, const std::shared_ptr<RProc>& b, Value a) {
    return in.call_proc(b, {std::move(a)});
}

// Expand a range/array into a flat vector of values.
static std::vector<Value> expand_range(const RRange& r) {
    std::vector<Value> out;
    if (r.lo.is_int() && r.hi.is_int()) {
        std::int64_t hi = r.hi.as_int();
        for (std::int64_t i = r.lo.as_int(); r.exclusive ? i < hi : i <= hi; i++)
            out.push_back(Value::integer(i));
    } else if (r.lo.is_string() && r.hi.is_string()) {
        std::string s = r.lo.as_string()->s, e = r.hi.as_string()->s;
        // simple succ over single-char-ish strings
        while (true) {
            if (r.exclusive && s == e) break;
            out.push_back(Value::str(s));
            if (s == e) break;
            // increment last char
            int i = int(s.size()) - 1;
            while (i >= 0) { if (s[i] < 'z' && s[i] != '9') { s[i]++; break; } s[i] = (s[i]=='9'?'0':'a'); i--; }
            if (i < 0) break;
            if (s.size() > e.size()) break;
        }
    }
    return out;
}

// ---- Generic enumerable over a vector of items ------------------------------
// Returns true if `name` was an enumerable method.
bool Interpreter::enumerable_method(const Value& recv, std::vector<Value>& items,
                                    const std::string& name, std::vector<Value>& args,
                                    std::shared_ptr<RProc> block, Value& result) {
    auto& in = *this;
    if (name == "each") {
        if (!block) { result = recv; return true; }
        for (auto& it : items) yield1(in, block, it);
        result = recv;
        return true;
    }
    if (name == "each_with_index") {
        if (!block) { result = recv; return true; }
        for (std::size_t i = 0; i < items.size(); i++)
            call_proc(block, {items[i], Value::integer(std::int64_t(i))});
        result = recv;
        return true;
    }
    if (name == "each_with_object") {
        Value obj = args.empty() ? Value::nil() : args[0];
        for (auto& it : items) call_proc(block, {it, obj});
        result = obj;
        return true;
    }
    if (name == "map" || name == "collect") {
        std::vector<Value> out;
        for (auto& it : items) out.push_back(block ? yield1(in, block, it) : it);
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "flat_map" || name == "collect_concat") {
        std::vector<Value> out;
        for (auto& it : items) {
            Value r = yield1(in, block, it);
            if (r.is_array()) for (auto& e : r.as_array()->items) out.push_back(e);
            else out.push_back(r);
        }
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "select" || name == "filter") {
        std::vector<Value> out;
        for (auto& it : items) if (yield1(in, block, it).truthy()) out.push_back(it);
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "reject") {
        std::vector<Value> out;
        for (auto& it : items) if (!yield1(in, block, it).truthy()) out.push_back(it);
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "find" || name == "detect") {
        for (auto& it : items) if (yield1(in, block, it).truthy()) { result = it; return true; }
        result = Value::nil();
        return true;
    }
    if (name == "find_index") {
        for (std::size_t i = 0; i < items.size(); i++) {
            bool hit = block ? yield1(in, block, items[i]).truthy() : rb_equal(items[i], args[0]);
            if (hit) { result = Value::integer(std::int64_t(i)); return true; }
        }
        result = Value::nil();
        return true;
    }
    if (name == "find_all") { return enumerable_method(recv, items, "select", args, block, result); }
    if (name == "count") {
        if (block) { std::int64_t n=0; for (auto& it: items) if (yield1(in,block,it).truthy()) n++; result=Value::integer(n); return true; }
        if (!args.empty()) { std::int64_t n=0; for (auto& it: items) if (rb_equal(it,args[0])) n++; result=Value::integer(n); return true; }
        result = Value::integer(std::int64_t(items.size()));
        return true;
    }
    if (name == "reduce" || name == "inject") {
        Value acc;
        std::size_t start = 0;
        std::string op;
        if (args.size() == 2) { acc = args[0]; op = args[1].is_symbol()?args[1].as_symbol().name:to_s(args[1]); }
        else if (args.size() == 1 && args[0].is_symbol()) { op = args[0].as_symbol().name; if(items.empty()){result=Value::nil();return true;} acc=items[0]; start=1; }
        else if (args.size() == 1) { acc = args[0]; }
        else { if (items.empty()) { result = Value::nil(); return true; } acc = items[0]; start = 1; }
        for (std::size_t i = start; i < items.size(); i++) {
            if (!op.empty()) acc = call_method(acc, op, {items[i]}, nullptr);
            else acc = call_proc(block, {acc, items[i]});
        }
        result = acc;
        return true;
    }
    if (name == "sum") {
        Value acc = args.empty() ? Value::integer(0) : args[0];
        for (auto& it : items) {
            Value v = block ? yield1(in, block, it) : it;
            acc = eval_binary("+", acc, v, 0);
        }
        result = acc;
        return true;
    }
    if (name == "min" || name == "max") {
        if (items.empty()) { result = Value::nil(); return true; }
        Value best = items[0];
        for (std::size_t i = 1; i < items.size(); i++) {
            int c;
            if (block) c = int(call_proc(block, {items[i], best}).as_int());
            else c = rb_compare(items[i], best);
            if ((name == "min" && c < 0) || (name == "max" && c > 0)) best = items[i];
        }
        result = best;
        return true;
    }
    if (name == "min_by" || name == "max_by") {
        if (items.empty()) { result = Value::nil(); return true; }
        Value best = items[0]; Value bestk = yield1(in, block, items[0]);
        for (std::size_t i = 1; i < items.size(); i++) {
            Value k = yield1(in, block, items[i]);
            int c = rb_compare(k, bestk);
            if ((name == "min_by" && c < 0) || (name == "max_by" && c > 0)) { best = items[i]; bestk = k; }
        }
        result = best;
        return true;
    }
    if (name == "sort") {
        std::vector<Value> out = items;
        std::sort(out.begin(), out.end(), [&](const Value& a, const Value& b) {
            if (block) return call_proc(block, {a, b}).as_int() < 0;
            return rb_compare(a, b) < 0;
        });
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "sort_by") {
        std::vector<std::pair<Value,Value>> keyed;
        for (auto& it : items) keyed.push_back({yield1(in, block, it), it});
        std::stable_sort(keyed.begin(), keyed.end(), [&](auto& a, auto& b){ return rb_compare(a.first,b.first)<0; });
        std::vector<Value> out; for (auto& p : keyed) out.push_back(p.second);
        result = Value::array(std::move(out));
        return true;
    }
    if (name == "group_by") {
        auto h = std::make_shared<RHash>();
        for (auto& it : items) {
            Value k = yield1(in, block, it);
            int idx = h->find(k);
            if (idx < 0) { h->set(k, Value::array({it})); }
            else h->entries[idx].second.as_array()->items.push_back(it);
        }
        result = Value{h};
        return true;
    }
    if (name == "partition") {
        std::vector<Value> t, f;
        for (auto& it : items) (yield1(in, block, it).truthy() ? t : f).push_back(it);
        result = Value::array({Value::array(std::move(t)), Value::array(std::move(f))});
        return true;
    }
    if (name == "any?") {
        for (auto& it : items) { bool b = block?yield1(in,block,it).truthy():it.truthy(); if (b){result=Value::boolean(true);return true;} }
        result = Value::boolean(false); return true;
    }
    if (name == "all?") {
        for (auto& it : items) { bool b = block?yield1(in,block,it).truthy():it.truthy(); if (!b){result=Value::boolean(false);return true;} }
        result = Value::boolean(true); return true;
    }
    if (name == "none?") {
        for (auto& it : items) { bool b = block?yield1(in,block,it).truthy():it.truthy(); if (b){result=Value::boolean(false);return true;} }
        result = Value::boolean(true); return true;
    }
    if (name == "tally") {
        auto h = std::make_shared<RHash>();
        for (auto& it : items) { int i = h->find(it); if (i<0) h->set(it, Value::integer(1)); else h->entries[i].second = Value::integer(h->entries[i].second.as_int()+1); }
        result = Value{h}; return true;
    }
    if (name == "to_a" || name == "entries" || name == "to_ary") { result = Value::array(items); return true; }
    if (name == "first") {
        if (!args.empty()) { std::int64_t n=args[0].as_int(); std::vector<Value> o; for (std::int64_t i=0;i<n && i<(std::int64_t)items.size();i++) o.push_back(items[i]); result=Value::array(o);}
        else result = items.empty()?Value::nil():items[0];
        return true;
    }
    if (name == "include?" || name == "member?") {
        for (auto& it : items) if (rb_equal(it, args[0])) { result = Value::boolean(true); return true; }
        result = Value::boolean(false); return true;
    }
    if (name == "each_slice") {
        std::int64_t n = args[0].as_int(); std::vector<Value> out;
        for (std::size_t i=0;i<items.size();i+=n){ std::vector<Value> s; for (std::size_t j=i;j<i+n&&j<items.size();j++) s.push_back(items[j]); Value sv=Value::array(s); if(block) yield1(in,block,sv); else out.push_back(sv);}
        result = block?recv:Value::array(out); return true;
    }
    if (name == "each_cons") {
        std::int64_t n = args[0].as_int(); std::vector<Value> out;
        for (std::size_t i=0;i+n<=items.size();i++){ std::vector<Value> s; for (std::size_t j=i;j<i+n;j++) s.push_back(items[j]); Value sv=Value::array(s); if(block) yield1(in,block,sv); else out.push_back(sv);}
        result = block?recv:Value::array(out); return true;
    }
    if (name == "zip") {
        std::vector<Value> out;
        for (std::size_t i=0;i<items.size();i++){ std::vector<Value> row{items[i]}; for (auto& a:args){ if (a.is_array()) row.push_back(i<a.as_array()->items.size()?a.as_array()->items[i]:Value::nil()); } out.push_back(Value::array(row)); }
        result = Value::array(out); return true;
    }
    if (name == "take") { std::int64_t n=args[0].as_int(); std::vector<Value> o; for (std::int64_t i=0;i<n&&i<(std::int64_t)items.size();i++) o.push_back(items[i]); result=Value::array(o); return true; }
    if (name == "drop") { std::int64_t n=args[0].as_int(); std::vector<Value> o; for (std::size_t i=n;i<items.size();i++) o.push_back(items[i]); result=Value::array(o); return true; }
    if (name == "take_while") { std::vector<Value> o; for (auto& it:items){ if(!yield1(in,block,it).truthy()) break; o.push_back(it);} result=Value::array(o); return true; }
    if (name == "drop_while") { std::vector<Value> o; bool dropping=true; for (auto& it:items){ if(dropping&&yield1(in,block,it).truthy()) continue; dropping=false; o.push_back(it);} result=Value::array(o); return true; }
    if (name == "to_h") {
        auto h = std::make_shared<RHash>();
        for (auto& it : items) {
            Value pair = block ? yield1(in, block, it) : it;
            if (pair.is_array() && pair.as_array()->items.size()==2)
                h->set(pair.as_array()->items[0], pair.as_array()->items[1]);
        }
        result = Value{h}; return true;
    }
    if (name == "reverse_each") {
        for (auto it = items.rbegin(); it != items.rend(); ++it) yield1(in, block, *it);
        result = recv; return true;
    }
    return false;
}

// ---- Numeric ----------------------------------------------------------------

bool Interpreter::numeric_method(const Value& recv, const std::string& name,
                                 std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto& in = *this;
    static const char* ops[] = {"+","-","*","/","%","**","<",">","<=",">=","<=>","&","|","^","<<",">>"};
    for (auto op : ops) if (name == op) { result = eval_binary(op, recv, args[0], 0); return true; }

    bool isf = recv.is_float();
    double d = recv.to_double();
    std::int64_t i = isf ? 0 : recv.as_int();

    if (name == "to_i" || name == "to_int" || name == "truncate") { result = Value::integer(isf?std::int64_t(d):i); return true; }
    if (name == "to_f") { result = Value::floating(d); return true; }
    if (name == "to_s") { if (!isf && !args.empty()){ std::int64_t base=args[0].as_int(); std::int64_t n=i; std::string s; bool neg=n<0; std::uint64_t u=neg?-n:n; if(u==0)s="0"; const char* dig="0123456789abcdefghijklmnopqrstuvwxyz"; while(u){s=dig[u%base]+s;u/=base;} if(neg)s="-"+s; result=Value::str(s);} else result = Value::str(to_s(recv)); return true; }
    if (name == "to_r" || name == "to_c") { result = recv; return true; }
    if (name == "abs" || name == "magnitude") { result = isf?Value::floating(std::fabs(d)):Value::integer(std::llabs(i)); return true; }
    if (name == "even?") { result = Value::boolean(i % 2 == 0); return true; }
    if (name == "odd?") { result = Value::boolean(i % 2 != 0); return true; }
    if (name == "zero?") { result = Value::boolean(d == 0); return true; }
    if (name == "nonzero?") { result = d==0?Value::nil():recv; return true; }
    if (name == "positive?") { result = Value::boolean(d > 0); return true; }
    if (name == "negative?") { result = Value::boolean(d < 0); return true; }
    if (name == "succ" || name == "next") { result = isf?Value::floating(d+1):Value::integer(i+1); return true; }
    if (name == "pred") { result = isf?Value::floating(d-1):Value::integer(i-1); return true; }
    if (name == "integer?") { result = Value::boolean(!isf); return true; }
    if (name == "finite?") { result = Value::boolean(std::isfinite(d)); return true; }
    if (name == "infinite?") { result = std::isinf(d)?Value::integer(d<0?-1:1):Value::nil(); return true; }
    if (name == "nan?") { result = Value::boolean(std::isnan(d)); return true; }
    if (name == "floor") { if (args.empty()) result = Value::integer((std::int64_t)std::floor(d)); else { double f=std::pow(10,args[0].as_int()); result=Value::floating(std::floor(d*f)/f);} return true; }
    if (name == "ceil") { if (args.empty()) result = Value::integer((std::int64_t)std::ceil(d)); else { double f=std::pow(10,args[0].as_int()); result=Value::floating(std::ceil(d*f)/f);} return true; }
    if (name == "round") {
        if (args.empty() || args[0].as_int()==0) result = Value::integer((std::int64_t)std::llround(d));
        else { double f=std::pow(10,args[0].as_int()); result=Value::floating(std::round(d*f)/f); }
        return true;
    }
    if (name == "chr") { result = Value::str(std::string(1, char(i))); return true; }
    if (name == "ord") { result = recv; return true; }
    if (name == "times") {
        if (!block) { result = recv; return true; }
        try { for (std::int64_t k = 0; k < i; k++) { try { call_proc(block, {Value::integer(k)}); } catch (NextExc&){} } }
        catch (BreakExc& b) { result = b.value; return true; }
        result = recv; return true;
    }
    if (name == "upto") {
        std::int64_t to = args[0].as_int();
        try { for (std::int64_t k=i;k<=to;k++){ try{ call_proc(block,{Value::integer(k)}); }catch(NextExc&){} } }
        catch(BreakExc& b){ result=b.value; return true; }
        result = recv; return true;
    }
    if (name == "downto") {
        std::int64_t to = args[0].as_int();
        try { for (std::int64_t k=i;k>=to;k--){ try{ call_proc(block,{Value::integer(k)}); }catch(NextExc&){} } }
        catch(BreakExc& b){ result=b.value; return true; }
        result = recv; return true;
    }
    if (name == "step") {
        double to = args[0].to_double();
        double by = args.size()>1?args[1].to_double():1;
        if (block) {
            if (by>0) for (double k=d;k<=to+1e-9;k+=by) call_proc(block,{isf||args[0].is_float()?Value::floating(k):Value::integer((std::int64_t)k)});
            else for (double k=d;k>=to-1e-9;k+=by) call_proc(block,{isf?Value::floating(k):Value::integer((std::int64_t)k)});
            result = recv;
        } else result = recv;
        return true;
    }
    if (name == "divmod") { std::int64_t b=args[0].as_int(); std::int64_t q=eval_binary("/",recv,args[0],0).as_int(); std::int64_t m=eval_binary("%",recv,args[0],0).as_int(); result=Value::array({Value::integer(q),Value::integer(m)}); (void)b; return true; }
    if (name == "fdiv") { result = Value::floating(d / args[0].to_double()); return true; }
    if (name == "pow") { result = eval_binary("**", recv, args[0], 0); return true; }
    if (name == "gcd") { std::int64_t a=std::llabs(i), b=std::llabs(args[0].as_int()); while(b){ std::int64_t t=a%b; a=b; b=t; } result=Value::integer(a); return true; }
    if (name == "lcm") { std::int64_t a=std::llabs(i), b=std::llabs(args[0].as_int()); std::int64_t g=a; std::int64_t bb=b; while(bb){std::int64_t t=g%bb;g=bb;bb=t;} result=Value::integer(g?a/g*b:0); return true; }
    if (name == "between?") { result = Value::boolean(rb_compare(recv,args[0])>=0 && rb_compare(recv,args[1])<=0); return true; }
    if (name == "clamp") {
        if (args.size()==1 && args[0].is_range()) { auto& r=*args[0].as_range(); if(rb_compare(recv,r.lo)<0) result=r.lo; else if(rb_compare(recv,r.hi)>0) result=r.hi; else result=recv; }
        else { if(rb_compare(recv,args[0])<0) result=args[0]; else if(rb_compare(recv,args[1])>0) result=args[1]; else result=recv; }
        return true;
    }
    if (name == "digits") { std::int64_t base=args.empty()?10:args[0].as_int(); std::int64_t n=std::llabs(i); std::vector<Value> o; if(n==0)o.push_back(Value::integer(0)); while(n){o.push_back(Value::integer(n%base));n/=base;} result=Value::array(o); return true; }
    if (name == "coerce") { result = Value::array({Value::floating(args[0].to_double()), Value::floating(d)}); return true; }
    if (name == "hash") { result = Value::integer(i); return true; }
    (void)in;
    return false;
}

// ---- String -----------------------------------------------------------------

static std::string str_replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    std::size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) { s.replace(pos, from.size(), to); pos += to.size(); }
    return s;
}

bool Interpreter::string_method(const Value& recv, const std::string& name,
                                std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto sp = recv.as_string();
    std::string& s = sp->s;
    auto& in = *this;

    if (name == "length" || name == "size") { result = Value::integer((std::int64_t)s.size()); return true; }
    if (name == "upcase") { std::string r=s; for(auto&c:r)c=std::toupper((unsigned char)c); result=Value::str(r); return true; }
    if (name == "downcase") { std::string r=s; for(auto&c:r)c=std::tolower((unsigned char)c); result=Value::str(r); return true; }
    if (name == "upcase!") { for(auto&c:s)c=std::toupper((unsigned char)c); result=recv; return true; }
    if (name == "downcase!") { for(auto&c:s)c=std::tolower((unsigned char)c); result=recv; return true; }
    if (name == "capitalize") { std::string r=s; for(auto&c:r)c=std::tolower((unsigned char)c); if(!r.empty())r[0]=std::toupper((unsigned char)r[0]); result=Value::str(r); return true; }
    if (name == "swapcase") { std::string r=s; for(auto&c:r) c=std::isupper((unsigned char)c)?std::tolower((unsigned char)c):std::toupper((unsigned char)c); result=Value::str(r); return true; }
    if (name == "reverse") { result=Value::str(std::string(s.rbegin(), s.rend())); return true; }
    if (name == "strip") { auto b=s.find_first_not_of(" \t\n\r\f\v"); auto e=s.find_last_not_of(" \t\n\r\f\v"); result=Value::str(b==std::string::npos?"":s.substr(b,e-b+1)); return true; }
    if (name == "lstrip") { auto b=s.find_first_not_of(" \t\n\r\f\v"); result=Value::str(b==std::string::npos?"":s.substr(b)); return true; }
    if (name == "rstrip") { auto e=s.find_last_not_of(" \t\n\r\f\v"); result=Value::str(e==std::string::npos?"":s.substr(0,e+1)); return true; }
    if (name == "chomp") { std::string r=s; if(!r.empty()&&r.back()=='\n')r.pop_back(); if(!r.empty()&&r.back()=='\r')r.pop_back(); result=Value::str(r); return true; }
    if (name == "chop") { std::string r=s; if(!r.empty())r.pop_back(); result=Value::str(r); return true; }
    if (name == "chars") { std::vector<Value> o; for(char c:s) o.push_back(Value::str(std::string(1,c))); result=Value::array(o); return true; }
    if (name == "bytes") { std::vector<Value> o; for(unsigned char c:s) o.push_back(Value::integer(c)); result=Value::array(o); return true; }
    if (name == "each_char") { if(block){ for(char c:s) yield1(in,block,Value::str(std::string(1,c))); result=recv;} else result=recv; return true; }
    if (name == "lines") { std::vector<Value> o; std::string cur; for(char c:s){cur+=c; if(c=='\n'){o.push_back(Value::str(cur));cur.clear();}} if(!cur.empty())o.push_back(Value::str(cur)); result=Value::array(o); return true; }
    if (name == "split") {
        std::vector<Value> o;
        if (args.empty() || args[0].is_nil()) {
            std::istringstream iss(s); std::string w; while (iss>>w) o.push_back(Value::str(w));
        } else if (args[0].is_string()) {
            std::string sep = args[0].as_string()->s;
            if (sep.empty()) { for (char c:s) o.push_back(Value::str(std::string(1,c))); }
            else { std::size_t pos=0,p; while((p=s.find(sep,pos))!=std::string::npos){ o.push_back(Value::str(s.substr(pos,p-pos))); pos=p+sep.size(); } o.push_back(Value::str(s.substr(pos)));
                   while(!o.empty() && o.back().as_string()->s.empty()) o.pop_back(); }
        }
        result = Value::array(o); return true;
    }
    if (name == "include?") { result = Value::boolean(s.find(args[0].as_string()->s)!=std::string::npos); return true; }
    if (name == "start_with?") { bool b=false; for(auto&a:args){ auto&p=a.as_string()->s; if(s.compare(0,p.size(),p)==0){b=true;break;} } result=Value::boolean(b); return true; }
    if (name == "end_with?") { bool b=false; for(auto&a:args){ auto&p=a.as_string()->s; if(p.size()<=s.size()&&s.compare(s.size()-p.size(),p.size(),p)==0){b=true;break;} } result=Value::boolean(b); return true; }
    if (name == "index") { auto p=s.find(args[0].as_string()->s); result=p==std::string::npos?Value::nil():Value::integer((std::int64_t)p); return true; }
    if (name == "rindex") { auto p=s.rfind(args[0].as_string()->s); result=p==std::string::npos?Value::nil():Value::integer((std::int64_t)p); return true; }
    if (name == "count") { std::int64_t n=0; if(!args.empty()&&args[0].is_string()){auto&t=args[0].as_string()->s; for(char c:s) if(t.find(c)!=std::string::npos)n++;} result=Value::integer(n); return true; }
    if (name == "replace") { s = args[0].as_string()->s; result=recv; return true; }
    if (name == "sub" || name == "sub!") {
        std::string from = args[0].is_string()?args[0].as_string()->s:to_s(args[0]);
        std::string r = s; auto p = r.find(from);
        if (p != std::string::npos) { std::string to = block? to_s(yield1(in,block,Value::str(from))) : (args.size()>1?to_s(args[1]):""); r.replace(p, from.size(), to); }
        if (name=="sub!"){ s=r; result=recv; } else result = Value::str(r);
        return true;
    }
    if (name == "gsub" || name == "gsub!") {
        std::string from = args[0].is_string()?args[0].as_string()->s:to_s(args[0]);
        std::string r;
        if (block) { std::size_t pos=0,p; while((p=s.find(from,pos))!=std::string::npos){ r+=s.substr(pos,p-pos); r+=to_s(yield1(in,block,Value::str(from))); pos=p+from.size(); if(from.empty())break;} r+=s.substr(pos); }
        else { std::string to = args.size()>1?to_s(args[1]):""; r = str_replace_all(s, from, to); }
        if (name=="gsub!"){ s=r; result=recv; } else result = Value::str(r);
        return true;
    }
    if (name == "tr") { std::string from=args[0].as_string()->s, to=args[1].as_string()->s, r=s; for(auto&c:r){ auto p=from.find(c); if(p!=std::string::npos) c= p<to.size()?to[p]:to.back(); } result=Value::str(r); return true; }
    if (name == "delete") { std::string from=args[0].as_string()->s, r; for(char c:s) if(from.find(c)==std::string::npos) r+=c; result=Value::str(r); return true; }
    if (name == "to_i") { try{ result=Value::integer(std::stoll(s)); }catch(...){ result=Value::integer(0);} return true; }
    if (name == "to_f") { try{ result=Value::floating(std::stod(s)); }catch(...){ result=Value::floating(0);} return true; }
    if (name == "to_s" || name == "to_str") { result = recv; return true; }
    if (name == "to_sym" || name == "intern") { result = Value::symbol(s); return true; }
    if (name == "empty?") { result = Value::boolean(s.empty()); return true; }
    if (name == "ord") { result = Value::integer((unsigned char)s[0]); return true; }
    if (name == "hex") { try{ result=Value::integer(std::stoll(s,nullptr,16)); }catch(...){result=Value::integer(0);} return true; }
    if (name == "center" || name == "ljust" || name == "rjust") {
        std::int64_t w = args[0].as_int(); std::string pad = args.size()>1?args[1].as_string()->s:" ";
        std::string r = s;
        if ((std::int64_t)s.size() < w && !pad.empty()) {
            std::int64_t total = w - (std::int64_t)s.size();
            auto build=[&](std::int64_t n){ std::string o; while((std::int64_t)o.size()<n)o+=pad; return o.substr(0,n); };
            if (name=="ljust") r = s + build(total);
            else if (name=="rjust") r = build(total) + s;
            else { std::int64_t l=total/2,rr=total-l; r=build(l)+s+build(rr); }
        }
        result = Value::str(r); return true;
    }
    if (name == "concat" || name == "<<" || name == "+") {
        if (name=="+") { result = Value::str(s + (args[0].is_string()?args[0].as_string()->s:to_s(args[0]))); return true; }
        if (args[0].is_int()) s += char(args[0].as_int()); else s += args[0].is_string()?args[0].as_string()->s:to_s(args[0]);
        result = recv; return true;
    }
    if (name == "*") { std::string r; std::int64_t n=args[0].as_int(); for(std::int64_t k=0;k<n;k++)r+=s; result=Value::str(r); return true; }
    if (name == "%") {
        std::vector<Value> fa; fa.push_back(recv);
        if (args[0].is_array()) for (auto& a:args[0].as_array()->items) fa.push_back(a); else fa.push_back(args[0]);
        result = Value::str(sprintf_impl(fa)); return true;
    }
    if (name == "<=>") { if(!args[0].is_string()){result=Value::nil();return true;} int c=s.compare(args[0].as_string()->s); result=Value::integer(c<0?-1:(c>0?1:0)); return true; }
    if (name == "<" ) { result=Value::boolean(s < args[0].as_string()->s); return true; }
    if (name == ">" ) { result=Value::boolean(s > args[0].as_string()->s); return true; }
    if (name == "<=") { result=Value::boolean(s <= args[0].as_string()->s); return true; }
    if (name == ">=") { result=Value::boolean(s >= args[0].as_string()->s); return true; }
    if (name == "eql?") { result=Value::boolean(args[0].is_string() && s==args[0].as_string()->s); return true; }
    if (name == "freeze" || name == "dup" || name == "clone" || name == "+@" || name == "-@") { result = (name=="dup"||name=="clone")?Value::str(s):recv; return true; }
    if (name == "hash") { result = Value::integer((std::int64_t)std::hash<std::string>{}(s)); return true; }
    if (name == "each_line") { if(block){ std::string cur; for(char c:s){cur+=c; if(c=='\n'){yield1(in,block,Value::str(cur));cur.clear();}} if(!cur.empty())yield1(in,block,Value::str(cur)); } result=recv; return true; }
    if (name == "slice" || name == "[]") {
        // delegated to index access below via call path; handle here for send()
        std::vector<Value> a = args;
        result = string_index(recv, a);
        return true;
    }
    if (name == "[]=") {
        std::int64_t idx = args[0].as_int(); if(idx<0)idx+=s.size();
        if (args.size()==2) { if(idx>=0&&idx<(std::int64_t)s.size()) s = s.substr(0,idx)+to_s(args[1])+s.substr(idx+1); }
        result = args.back(); return true;
    }
    if (name == "succ" || name == "next") { std::string r=s; if(!r.empty()){ int idx=r.size()-1; while(idx>=0){ if(r[idx]>='0'&&r[idx]<'9'){r[idx]++;break;} if(r[idx]=='9'){r[idx]='0';idx--;continue;} if(r[idx]>='a'&&r[idx]<'z'){r[idx]++;break;} if(r[idx]=='z'){r[idx]='a';idx--;continue;} if(r[idx]>='A'&&r[idx]<'Z'){r[idx]++;break;} if(r[idx]=='Z'){r[idx]='A';idx--;continue;} r[idx]++;break; } } result=Value::str(r); return true; }
    if (name == "format") { result = recv; return true; }
    if (name == "match?" ) { result = Value::boolean(s.find(args[0].is_string()?args[0].as_string()->s:to_s(args[0]))!=std::string::npos); return true; }
    if (name == "inspect") { result = Value::str(inspect(recv)); return true; }
    if (name == "scan") { // string-literal scan only
        std::vector<Value> o; std::string pat = args[0].is_string()?args[0].as_string()->s:to_s(args[0]); if(!pat.empty()){ std::size_t pos=0,p; while((p=s.find(pat,pos))!=std::string::npos){o.push_back(Value::str(pat));pos=p+pat.size();} } result=Value::array(o); return true;
    }
    return false;
}

// String index helper (used by [] and slice).
Value Interpreter::string_index(const Value& recv, std::vector<Value>& args) {
    std::string& s = recv.as_string()->s;
    if (args.size() == 1) {
        if (args[0].is_int()) {
            std::int64_t i = args[0].as_int(); if (i<0) i+=s.size();
            if (i<0 || i>=(std::int64_t)s.size()) return Value::nil();
            return Value::str(std::string(1, s[i]));
        }
        if (args[0].is_range()) {
            auto& r = *args[0].as_range();
            std::int64_t lo=r.lo.as_int(), hi=r.hi.as_int();
            if (lo<0) lo+=s.size(); if (hi<0) hi+=s.size();
            if (!r.exclusive) hi++;
            if (lo<0||lo>(std::int64_t)s.size()) return Value::nil();
            std::int64_t len = hi-lo; if(len<0)len=0; if(lo+len>(std::int64_t)s.size())len=s.size()-lo;
            return Value::str(s.substr(lo,len));
        }
        if (args[0].is_string()) { return s.find(args[0].as_string()->s)!=std::string::npos?args[0]:Value::nil(); }
    }
    if (args.size() == 2 && args[0].is_int() && args[1].is_int()) {
        std::int64_t i=args[0].as_int(); if(i<0)i+=s.size(); std::int64_t len=args[1].as_int();
        if (i<0||i>(std::int64_t)s.size()||len<0) return Value::nil();
        if (i+len>(std::int64_t)s.size()) len=s.size()-i;
        return Value::str(s.substr(i,len));
    }
    return Value::nil();
}

} // namespace rb
