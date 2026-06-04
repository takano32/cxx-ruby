// builtins_dispatch.cpp - container methods + top-level builtin dispatch.
#include "interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <sstream>

namespace rb {

static std::mt19937_64 disp_rng{std::random_device{}()};

// ---- Universal methods (available on every object) --------------------------

bool Interpreter::universal_method(const Value& recv, const std::string& name,
                                   std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    if (name == "class") { result = Value{class_of(recv)}; return true; }
    if (name == "nil?") { result = Value::boolean(recv.is_nil()); return true; }
    if (name == "is_a?" || name == "kind_of?") {
        bool r = false;
        if (!args.empty() && args[0].is_class()) {
            for (RClass* c = class_of(recv).get(); c; c = c->superclass.get())
                if (c == args[0].as_class().get()) { r = true; break; }
        }
        result = Value::boolean(r); return true;
    }
    if (name == "instance_of?") { result = Value::boolean(!args.empty() && args[0].is_class() && class_of(recv).get()==args[0].as_class().get()); return true; }
    if (name == "respond_to?") {
        std::string m = args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]);
        bool r = class_of(recv)->lookup(m) != nullptr;
        if (!r) { Value dummy; std::vector<Value> none; try { r = builtin_method(recv, m+"?__probe__", none, nullptr, dummy); } catch(...){ r=false; } }
        // best effort: assume common methods exist
        if (!r) { static const char* common[]={"to_s","inspect","class","==","hash"}; for(auto c:common) if(m==c)r=true; }
        result = Value::boolean(r); return true;
    }
    if (name == "==") { result = Value::boolean(rb_equal(recv, args[0])); return true; }
    if (name == "!=") { result = Value::boolean(!rb_equal(recv, args[0])); return true; }
    if (name == "equal?") {
        bool r=false;
        if (recv.v.index()==args[0].v.index()) {
            if (recv.is_object()) r = recv.as_object().get()==args[0].as_object().get();
            else r = rb_equal(recv, args[0]);
        }
        result = Value::boolean(r); return true;
    }
    if (name == "eql?") { result = Value::boolean(recv.v.index()==args[0].v.index() && rb_equal(recv,args[0])); return true; }
    if (name == "!") { result = Value::boolean(!recv.truthy()); return true; }
    if (name == "to_s") { result = Value::str(to_s(recv)); return true; }
    if (name == "inspect") { result = Value::str(inspect(recv)); return true; }
    if (name == "freeze") { result = recv; return true; }
    if (name == "frozen?") { result = Value::boolean(recv.is_symbol()||recv.is_int()||recv.is_float()||recv.is_nil()||recv.is_bool()); return true; }
    if (name == "dup" || name == "clone") {
        if (recv.is_array()) { result = Value::array(recv.as_array()->items); return true; }
        if (recv.is_hash()) { auto h=std::make_shared<RHash>(*recv.as_hash()); result=Value{h}; return true; }
        if (recv.is_string()) { result = Value::str(recv.as_string()->s); return true; }
        if (recv.is_object()) { auto o=std::make_shared<RObject>(*recv.as_object()); result=Value{o}; return true; }
        result = recv; return true;
    }
    if (name == "itself") { result = recv; return true; }
    if (name == "tap") { if (block) call_proc(block, {recv}); result = recv; return true; }
    if (name == "then" || name == "yield_self") { result = block ? call_proc(block, {recv}) : recv; return true; }
    if (name == "send" || name == "__send__" || name == "public_send") {
        std::string m = args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]);
        std::vector<Value> rest(args.begin()+1, args.end());
        result = call_method(recv, m, rest, block);
        return true;
    }
    if (name == "object_id" || name == "__id__") {
        std::int64_t id;
        if (recv.is_int()) id = recv.as_int()*2+1;
        else if (recv.is_nil()) id = 8;
        else if (recv.is_bool()) id = recv.as_bool()?20:0;
        else if (recv.is_object()) id = (std::int64_t)(std::uintptr_t)recv.as_object().get();
        else if (recv.is_string()) id = (std::int64_t)(std::uintptr_t)recv.as_string().get();
        else if (recv.is_array()) id = (std::int64_t)(std::uintptr_t)recv.as_array().get();
        else id = 0;
        result = Value::integer(id); return true;
    }
    if (name == "hash") { result = Value::integer((std::int64_t)std::hash<std::string>{}(inspect(recv))); return true; }
    if (name == "instance_variable_get") {
        std::string n = args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]);
        if (recv.is_object() && recv.as_object()->ivars.count(n)) result = recv.as_object()->ivars[n];
        else result = Value::nil();
        return true;
    }
    if (name == "instance_variable_set") {
        std::string n = args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]);
        if (recv.is_object()) recv.as_object()->ivars[n] = args[1];
        result = args[1]; return true;
    }
    if (name == "instance_variables") {
        std::vector<Value> o; if (recv.is_object()) for (auto& [k,v]:recv.as_object()->ivars) o.push_back(Value::symbol(k));
        result = Value::array(o); return true;
    }
    if (name == "instance_variable_defined?") {
        std::string n = args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]);
        result = Value::boolean(recv.is_object() && recv.as_object()->ivars.count(n)>0); return true;
    }
    if (name == "methods" || name == "public_methods") {
        std::vector<Value> o; for (RClass* c=class_of(recv).get();c;c=c->superclass.get()) for(auto&[k,v]:c->methods) o.push_back(Value::symbol(k));
        result = Value::array(o); return true;
    }
    if (name == "message" || name == "to_str") {
        if (recv.is_object() && recv.as_object()->ivars.count("@message")) { result = recv.as_object()->ivars["@message"]; return true; }
    }
    if (name == "backtrace") { result = Value::array(); return true; }
    if (name == "display") { /* like print */ result = Value::nil(); return true; }
    return false;
}

// ---- Array ------------------------------------------------------------------

bool Interpreter::array_method(const Value& recv, const std::string& name,
                               std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto ap = recv.as_array();
    auto& a = ap->items;
    auto norm = [&](std::int64_t i){ if(i<0)i+=(std::int64_t)a.size(); return i; };

    if (name == "length" || name == "size") { result = Value::integer((std::int64_t)a.size()); return true; }
    if (name == "empty?") { result = Value::boolean(a.empty()); return true; }
    if (name == "push" || name == "append") { for (auto& x : args) a.push_back(x); result = recv; return true; }
    if (name == "<<") { a.push_back(args[0]); result = recv; return true; }
    if (name == "pop") { if(a.empty()){result=Value::nil();return true;} result=a.back(); a.pop_back(); return true; }
    if (name == "shift") { if(a.empty()){result=Value::nil();return true;} result=a.front(); a.erase(a.begin()); return true; }
    if (name == "unshift" || name == "prepend") { a.insert(a.begin(), args.begin(), args.end()); result = recv; return true; }
    if (name == "first") { if(!args.empty()){std::int64_t n=args[0].as_int();std::vector<Value>o;for(std::int64_t i=0;i<n&&i<(std::int64_t)a.size();i++)o.push_back(a[i]);result=Value::array(o);} else result=a.empty()?Value::nil():a.front(); return true; }
    if (name == "last") { if(!args.empty()){std::int64_t n=args[0].as_int();std::vector<Value>o;std::int64_t st=std::max<std::int64_t>(0,(std::int64_t)a.size()-n);for(std::int64_t i=st;i<(std::int64_t)a.size();i++)o.push_back(a[i]);result=Value::array(o);} else result=a.empty()?Value::nil():a.back(); return true; }
    if (name == "[]" || name == "slice" || name == "at") {
        if (args.size()==1 && args[0].is_int()) { std::int64_t i=norm(args[0].as_int()); result=(i<0||i>=(std::int64_t)a.size())?Value::nil():a[i]; return true; }
        if (args.size()==1 && args[0].is_range()) {
            auto& r=*args[0].as_range(); std::int64_t lo=norm(r.lo.as_int()), hi=norm(r.hi.as_int()); if(!r.exclusive)hi++;
            std::vector<Value> o; for(std::int64_t i=lo;i<hi&&i<(std::int64_t)a.size();i++) if(i>=0)o.push_back(a[i]);
            result=Value::array(o); return true;
        }
        if (args.size()==2 && args[0].is_int()) { std::int64_t i=norm(args[0].as_int()), len=args[1].as_int(); std::vector<Value>o; for(std::int64_t k=i;k<i+len&&k<(std::int64_t)a.size();k++) if(k>=0)o.push_back(a[k]); result=Value::array(o); return true; }
        result = Value::nil(); return true;
    }
    if (name == "[]=") {
        if (args.size()==2 && args[0].is_int()) { std::int64_t i=norm(args[0].as_int()); if(i>=0){ while((std::int64_t)a.size()<=i)a.push_back(Value::nil()); a[i]=args[1]; } result=args[1]; return true; }
        if (args.size()==3 && args[0].is_int()) { std::int64_t i=norm(args[0].as_int()), len=args[1].as_int(); std::vector<Value> repl; if(args[2].is_array())repl=args[2].as_array()->items; else repl.push_back(args[2]); if(i>=0&&i<=(std::int64_t)a.size()){ std::int64_t end=std::min<std::int64_t>(i+len,a.size()); a.erase(a.begin()+i,a.begin()+end); a.insert(a.begin()+i,repl.begin(),repl.end()); } result=args[2]; return true; }
        result = Value::nil(); return true;
    }
    if (name == "dig") {
        Value cur = recv;
        for (auto& k : args) { if (!cur.is_array()&&!cur.is_hash()) { cur=Value::nil(); break; } std::vector<Value> ka{k}; cur = call_method(cur, "[]", ka, nullptr); if (cur.is_nil()) break; }
        result = cur; return true;
    }
    if (name == "index" || name == "find_index") {
        if (block) { for(std::size_t i=0;i<a.size();i++) if(call_proc(block,{a[i]}).truthy()){result=Value::integer((std::int64_t)i);return true;} result=Value::nil(); return true; }
        for(std::size_t i=0;i<a.size();i++) if(rb_equal(a[i],args[0])){result=Value::integer((std::int64_t)i);return true;} result=Value::nil(); return true;
    }
    if (name == "rindex") { for(std::int64_t i=(std::int64_t)a.size()-1;i>=0;i--) if(rb_equal(a[i],args[0])){result=Value::integer(i);return true;} result=Value::nil(); return true; }
    if (name == "join") {
        std::string sep = args.empty() ? "" : to_s(args[0]);
        std::string out; bool first = true;
        std::function<void(const Value&)> go = [&](const Value& v) {
            if (v.is_array()) { for (auto& e : v.as_array()->items) go(e); }
            else { if (!first) out += sep; out += to_s(v); first = false; }
        };
        go(recv); result = Value::str(out); return true;
    }
    if (name == "reverse") { std::vector<Value> o(a.rbegin(),a.rend()); result=Value::array(o); return true; }
    if (name == "reverse!") { std::reverse(a.begin(),a.end()); result=recv; return true; }
    if (name == "sort!") { std::sort(a.begin(),a.end(),[&](const Value&x,const Value&y){ return block?call_proc(block,{x,y}).as_int()<0:rb_compare(x,y)<0; }); result=recv; return true; }
    if (name == "sort_by!") { std::vector<std::pair<Value,Value>> k; for(auto&it:a)k.push_back({call_proc(block,{it}),it}); std::stable_sort(k.begin(),k.end(),[&](auto&x,auto&y){return rb_compare(x.first,y.first)<0;}); a.clear(); for(auto&p:k)a.push_back(p.second); result=recv; return true; }
    if (name == "map!" || name == "collect!") { for(auto&it:a) it=call_proc(block,{it}); result=recv; return true; }
    if (name == "select!" || name == "filter!" || name == "keep_if") { std::vector<Value> o; for(auto&it:a) if(call_proc(block,{it}).truthy())o.push_back(it); a=o; result=recv; return true; }
    if (name == "reject!" || name == "delete_if") { std::vector<Value> o; for(auto&it:a) if(!call_proc(block,{it}).truthy())o.push_back(it); a=o; result=recv; return true; }
    if (name == "flatten" || name == "flatten!") { std::vector<Value> o; std::function<void(const Value&)> go=[&](const Value&v){ if(v.is_array()) for(auto&e:v.as_array()->items)go(e); else o.push_back(v); }; for(auto&it:a)go(it); if(name=="flatten!"){a=o;result=recv;} else result=Value::array(o); return true; }
    if (name == "compact" || name == "compact!") { std::vector<Value> o; for(auto&it:a) if(!it.is_nil())o.push_back(it); if(name=="compact!"){a=o;result=recv;} else result=Value::array(o); return true; }
    if (name == "uniq" || name == "uniq!") { std::vector<Value> o; for(auto&it:a){ Value key=block?call_proc(block,{it}):it; bool dup=false; for(auto&e:o){ Value ek=block?call_proc(block,{e}):e; if(rb_equal(ek,key)){dup=true;break;} } if(!dup)o.push_back(it);} if(name=="uniq!"){a=o;result=recv;} else result=Value::array(o); return true; }
    if (name == "concat") { for(auto&x:args) if(x.is_array()) for(auto&e:x.as_array()->items)a.push_back(e); result=recv; return true; }
    if (name == "+") { std::vector<Value> o=a; if(args[0].is_array()) for(auto&e:args[0].as_array()->items)o.push_back(e); result=Value::array(o); return true; }
    if (name == "-") { std::vector<Value> o; auto&b=args[0].as_array()->items; for(auto&it:a){bool f=false;for(auto&e:b)if(rb_equal(it,e)){f=true;break;}if(!f)o.push_back(it);} result=Value::array(o); return true; }
    if (name == "*") { if(args[0].is_string()){ std::string sep=args[0].as_string()->s,out; for(std::size_t i=0;i<a.size();i++){if(i)out+=sep;out+=to_s(a[i]);} result=Value::str(out);} else { std::int64_t n=args[0].as_int(); std::vector<Value>o; for(std::int64_t k=0;k<n;k++) for(auto&e:a)o.push_back(e); result=Value::array(o);} return true; }
    if (name == "&") { std::vector<Value> o; auto&b=args[0].as_array()->items; for(auto&it:a){bool inb=false;for(auto&e:b)if(rb_equal(it,e)){inb=true;break;} bool ino=false; for(auto&e:o)if(rb_equal(it,e)){ino=true;break;} if(inb&&!ino)o.push_back(it);} result=Value::array(o); return true; }
    if (name == "|") { std::vector<Value> o; auto addu=[&](const Value&x){for(auto&e:o)if(rb_equal(e,x))return; o.push_back(x);}; for(auto&it:a)addu(it); for(auto&e:args[0].as_array()->items)addu(e); result=Value::array(o); return true; }
    if (name == "delete") { Value last=Value::nil(); std::vector<Value> o; for(auto&it:a){ if(rb_equal(it,args[0]))last=it; else o.push_back(it);} bool found=o.size()!=a.size(); a=o; result=found?args[0]:(block?call_proc(block,{}):Value::nil()); return true; }
    if (name == "delete_at") { std::int64_t i=norm(args[0].as_int()); if(i<0||i>=(std::int64_t)a.size()){result=Value::nil();return true;} result=a[i]; a.erase(a.begin()+i); return true; }
    if (name == "insert") { std::int64_t i=args[0].as_int(); if(i<0)i+=a.size()+1; for(std::size_t k=1;k<args.size();k++) a.insert(a.begin()+std::min<std::int64_t>(i+(k-1),a.size()),args[k]); result=recv; return true; }
    if (name == "clear") { a.clear(); result=recv; return true; }
    if (name == "fill") { for(auto&it:a) it=block?call_proc(block,{it}):args[0]; result=recv; return true; }
    if (name == "rotate") { std::int64_t n=args.empty()?1:args[0].as_int(); std::vector<Value> o=a; if(!o.empty()){n=((n%(std::int64_t)o.size())+o.size())%o.size(); std::rotate(o.begin(),o.begin()+n,o.end());} result=Value::array(o); return true; }
    if (name == "sample") { if(a.empty()){result=Value::nil();return true;} std::uniform_int_distribution<std::size_t> d(0,a.size()-1); result=a[d(disp_rng)]; return true; }
    if (name == "shuffle") { std::vector<Value> o=a; std::shuffle(o.begin(),o.end(),disp_rng); result=Value::array(o); return true; }
    if (name == "min" || name == "max" || name == "minmax") { std::vector<Value> items=a; if(name=="minmax"){ if(items.empty()){result=Value::array({Value::nil(),Value::nil()});return true;} Value mn=items[0],mx=items[0]; for(auto&it:items){if(rb_compare(it,mn)<0)mn=it;if(rb_compare(it,mx)>0)mx=it;} result=Value::array({mn,mx}); return true;} return enumerable_method(recv,items,name,args,block,result); }
    if (name == "pack") { result = Value::str(""); return true; }
    if (name == "to_a" || name == "to_ary" || name == "entries") { result = recv; return true; }
    if (name == "freeze" || name == "frozen?") { result = name=="frozen?"?Value::boolean(false):recv; return true; }
    if (name == "hash") { result = Value::integer((std::int64_t)a.size()); return true; }
    if (name == "values_at") { std::vector<Value> o; for(auto&k:args){std::int64_t i=norm(k.as_int()); o.push_back((i<0||i>=(std::int64_t)a.size())?Value::nil():a[i]);} result=Value::array(o); return true; }

    // Fall back to generic enumerable.
    std::vector<Value> items = a;
    return enumerable_method(recv, items, name, args, block, result);
}

// ---- Hash -------------------------------------------------------------------

bool Interpreter::hash_method(const Value& recv, const std::string& name,
                              std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto hp = recv.as_hash();
    auto& e = hp->entries;

    if (name == "[]") { result = hp->get(args[0]); return true; }
    if (name == "[]=" || name == "store") { hp->set(args[0], args[1]); result = args[1]; return true; }
    if (name == "fetch") { int i=hp->find(args[0]); if(i>=0){result=e[i].second;return true;} if(args.size()>1){result=args[1];return true;} if(block){result=call_proc(block,{args[0]});return true;} raise("KeyError","key not found: "+inspect(args[0])); }
    if (name == "dig") { Value cur=recv; for(auto&k:args){ if(!cur.is_hash()&&!cur.is_array()){cur=Value::nil();break;} std::vector<Value> ka{k}; cur=call_method(cur,"[]",ka,nullptr); if(cur.is_nil())break;} result=cur; return true; }
    if (name == "keys") { std::vector<Value> o; for(auto&p:e)o.push_back(p.first); result=Value::array(o); return true; }
    if (name == "values") { std::vector<Value> o; for(auto&p:e)o.push_back(p.second); result=Value::array(o); return true; }
    if (name == "size" || name == "length" || name == "count") { if((name=="count")&&block){std::int64_t n=0;for(auto&p:e)if(call_proc(block,{p.first,p.second}).truthy())n++;result=Value::integer(n);return true;} result=Value::integer((std::int64_t)e.size()); return true; }
    if (name == "empty?") { result = Value::boolean(e.empty()); return true; }
    if (name == "key?" || name == "has_key?" || name == "include?" || name == "member?") { result = Value::boolean(hp->find(args[0])>=0); return true; }
    if (name == "value?" || name == "has_value?") { bool b=false; for(auto&p:e)if(rb_equal(p.second,args[0])){b=true;break;} result=Value::boolean(b); return true; }
    if (name == "key") { for(auto&p:e)if(rb_equal(p.second,args[0])){result=p.first;return true;} result=Value::nil(); return true; }
    if (name == "delete") { int i=hp->find(args[0]); if(i>=0){result=e[i].second;e.erase(e.begin()+i);}else result=block?call_proc(block,{args[0]}):Value::nil(); return true; }
    if (name == "each" || name == "each_pair") { if(block){ for(auto&p:e) call_proc(block,{p.first,p.second}); } result=recv; return true; }
    if (name == "each_key") { if(block) for(auto&p:e) call_proc(block,{p.first}); result=recv; return true; }
    if (name == "each_value") { if(block) for(auto&p:e) call_proc(block,{p.second}); result=recv; return true; }
    if (name == "each_with_index") { std::int64_t i=0; for(auto&p:e) call_proc(block,{Value::array({p.first,p.second}),Value::integer(i++)}); result=recv; return true; }
    if (name == "each_with_object") { Value obj=args[0]; for(auto&p:e) call_proc(block,{Value::array({p.first,p.second}),obj}); result=obj; return true; }
    if (name == "map" || name == "collect" || name == "flat_map") { std::vector<Value> o; for(auto&p:e){ Value r=call_proc(block,{p.first,p.second}); if(name=="flat_map"&&r.is_array()){for(auto&x:r.as_array()->items)o.push_back(x);} else o.push_back(r);} result=Value::array(o); return true; }
    if (name == "select" || name == "filter") { auto h=std::make_shared<RHash>(); for(auto&p:e) if(call_proc(block,{p.first,p.second}).truthy()) h->set(p.first,p.second); result=Value{h}; return true; }
    if (name == "reject") { auto h=std::make_shared<RHash>(); for(auto&p:e) if(!call_proc(block,{p.first,p.second}).truthy()) h->set(p.first,p.second); result=Value{h}; return true; }
    if (name == "find" || name == "detect") { for(auto&p:e) if(call_proc(block,{p.first,p.second}).truthy()){result=Value::array({p.first,p.second});return true;} result=Value::nil(); return true; }
    if (name == "any?") { for(auto&p:e){ bool b=block?call_proc(block,{p.first,p.second}).truthy():true; if(b){result=Value::boolean(true);return true;} } result=Value::boolean(false); return true; }
    if (name == "all?") { for(auto&p:e){ bool b=block?call_proc(block,{p.first,p.second}).truthy():true; if(!b){result=Value::boolean(false);return true;} } result=Value::boolean(true); return true; }
    if (name == "none?") { for(auto&p:e){ bool b=block?call_proc(block,{p.first,p.second}).truthy():true; if(b){result=Value::boolean(false);return true;} } result=Value::boolean(true); return true; }
    if (name == "min_by" || name == "max_by" || name == "sort_by" || name == "sum" || name == "reduce" || name == "inject" || name == "group_by" || name == "partition" || name == "to_a" || name == "entries") {
        std::vector<Value> items; for(auto&p:e) items.push_back(Value::array({p.first,p.second}));
        return enumerable_method(recv, items, name, args, block, result);
    }
    if (name == "merge" || name == "merge!" || name == "update") {
        auto h = (name=="merge") ? std::make_shared<RHash>(*hp) : hp;
        for (auto& a : args) if (a.is_hash()) for (auto& p : a.as_hash()->entries) {
            if (block) { int i=h->find(p.first); if(i>=0){ h->set(p.first, call_proc(block,{p.first,h->entries[i].second,p.second})); continue; } }
            h->set(p.first, p.second);
        }
        result = Value{h}; return true;
    }
    if (name == "to_h") { result = recv; return true; }
    if (name == "invert") { auto h=std::make_shared<RHash>(); for(auto&p:e)h->set(p.second,p.first); result=Value{h}; return true; }
    if (name == "transform_values") { auto h=std::make_shared<RHash>(); for(auto&p:e)h->set(p.first,call_proc(block,{p.second})); result=Value{h}; return true; }
    if (name == "transform_keys") { auto h=std::make_shared<RHash>(); for(auto&p:e)h->set(call_proc(block,{p.first}),p.second); result=Value{h}; return true; }
    if (name == "values_at") { std::vector<Value> o; for(auto&k:args)o.push_back(hp->get(k)); result=Value::array(o); return true; }
    if (name == "slice") { auto h=std::make_shared<RHash>(); for(auto&k:args){int i=hp->find(k); if(i>=0)h->set(k,e[i].second);} result=Value{h}; return true; }
    if (name == "clear") { e.clear(); result=recv; return true; }
    if (name == "freeze" || name == "dup" || name == "clone") { if(name=="freeze"){result=recv;}else{auto h=std::make_shared<RHash>(*hp);result=Value{h};} return true; }
    if (name == "sort") { std::vector<Value> items; for(auto&p:e)items.push_back(Value::array({p.first,p.second})); return enumerable_method(recv,items,"sort",args,block,result); }
    if (name == "default") { result = Value::nil(); return true; }
    return false;
}

// ---- Range ------------------------------------------------------------------

static std::vector<Value> range_items(Interpreter& in, const Value& recv);

bool Interpreter::range_method(const Value& recv, const std::string& name,
                               std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto& r = *recv.as_range();
    if (name == "begin" || name == "first") {
        if (name=="first" && !args.empty()) { auto items=range_items(*this,recv); std::int64_t n=args[0].as_int(); std::vector<Value>o; for(std::int64_t i=0;i<n&&i<(std::int64_t)items.size();i++)o.push_back(items[i]); result=Value::array(o); return true; }
        result = r.lo; return true;
    }
    if (name == "end" || name == "last") {
        if (name=="last" && !args.empty()) { auto items=range_items(*this,recv); std::int64_t n=args[0].as_int(); std::vector<Value>o; std::int64_t st=std::max<std::int64_t>(0,(std::int64_t)items.size()-n); for(std::int64_t i=st;i<(std::int64_t)items.size();i++)o.push_back(items[i]); result=Value::array(o); return true; }
        result = r.hi; return true;
    }
    if (name == "exclude_end?") { result = Value::boolean(r.exclusive); return true; }
    if (name == "include?" || name == "member?" || name == "cover?" || name == "===") {
        Value v = args[0];
        bool ok = rb_compare(v, r.lo) >= 0 && (r.exclusive ? rb_compare(v, r.hi) < 0 : rb_compare(v, r.hi) <= 0);
        result = Value::boolean(ok); return true;
    }
    if (name == "size" || name == "count" || name == "length") {
        if (name=="count" && (block||!args.empty())) { auto items=range_items(*this,recv); return enumerable_method(recv,items,"count",args,block,result); }
        if (r.lo.is_int()&&r.hi.is_int()) { std::int64_t n=r.hi.as_int()-r.lo.as_int()+(r.exclusive?0:1); result=Value::integer(n<0?0:n); }
        else { auto items=range_items(*this,recv); result=Value::integer((std::int64_t)items.size()); }
        return true;
    }
    if (name == "step") {
        std::int64_t by = args[0].as_int();
        if (r.lo.is_int()&&r.hi.is_int()&&block) { std::int64_t hi=r.hi.as_int(); for(std::int64_t i=r.lo.as_int(); r.exclusive?i<hi:i<=hi; i+=by) call_proc(block,{Value::integer(i)}); }
        result = recv; return true;
    }
    if (name == "each") {
        auto items = range_items(*this, recv);
        if (!block) { result = recv; return true; }
        try { for (auto& it : items) { try { call_proc(block, {it}); } catch(NextExc&){} } }
        catch (BreakExc& b) { result = b.value; return true; }
        result = recv; return true;
    }
    // Everything else via enumerable.
    auto items = range_items(*this, recv);
    return enumerable_method(recv, items, name, args, block, result);
}

static std::vector<Value> range_items(Interpreter& in, const Value& recv) {
    auto& r = *recv.as_range();
    std::vector<Value> out;
    if (r.lo.is_int() && r.hi.is_int()) {
        std::int64_t hi = r.hi.as_int();
        for (std::int64_t i = r.lo.as_int(); r.exclusive ? i < hi : i <= hi; i++)
            out.push_back(Value::integer(i));
    } else if (r.lo.is_string() && r.hi.is_string()) {
        std::string s=r.lo.as_string()->s, e=r.hi.as_string()->s;
        while (true) { if(r.exclusive&&s==e)break; out.push_back(Value::str(s)); if(s==e)break;
            // succ
            int i=(int)s.size()-1; while(i>=0){ if(s[i]>='0'&&s[i]<'9'){s[i]++;break;} if(s[i]=='9'){s[i]='0';i--;continue;} if(s[i]>='a'&&s[i]<'z'){s[i]++;break;} if(s[i]=='z'){s[i]='a';i--;continue;} if(s[i]>='A'&&s[i]<'Z'){s[i]++;break;} if(s[i]=='Z'){s[i]='A';i--;continue;} s[i]++;break;} if(i<0)break; if(s.size()>e.size())break; }
    }
    return out;
}

// ---- Proc -------------------------------------------------------------------

bool Interpreter::proc_method(const Value& recv, const std::string& name,
                              std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    auto p = recv.as_proc();
    if (name == "call" || name == "()" || name == "[]" || name == "yield" || name == "===") {
        result = call_proc(p, args); return true;
    }
    if (name == "lambda?") { result = Value::boolean(p->is_lambda); return true; }
    if (name == "arity") {
        int req=0; bool opt=false; for(auto&pr:p->params){ if(pr.kind==ParamKind::Required)req++; else opt=true; }
        result = Value::integer(opt?-(req+1):req); return true;
    }
    if (name == "to_proc") { result = recv; return true; }
    if (name == "curry") { result = recv; return true; }
    return false;
}

// ---- Top-level dispatch -----------------------------------------------------

bool Interpreter::builtin_method(const Value& recv, const std::string& name,
                                 std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    // Type-specific first so e.g. Integer#to_s wins over the universal to_s.
    if (recv.is_number()) { if (numeric_method(recv, name, args, block, result)) return true; }
    else if (recv.is_string()) { if (string_method(recv, name, args, block, result)) return true; }
    else if (recv.is_array()) { if (array_method(recv, name, args, block, result)) return true; }
    else if (recv.is_hash()) { if (hash_method(recv, name, args, block, result)) return true; }
    else if (recv.is_range()) { if (range_method(recv, name, args, block, result)) return true; }
    else if (recv.is_proc()) { if (proc_method(recv, name, args, block, result)) return true; }
    else if (recv.is_symbol()) {
        const std::string& s = recv.as_symbol().name;
        if (name == "to_s" || name == "id2name" || name == "name") { result = Value::str(s); return true; }
        if (name == "to_sym") { result = recv; return true; }
        if (name == "to_proc") {
            auto proc = std::make_shared<RProc>();
            auto body = std::make_shared<Body>();
            auto mc = std::make_shared<MethodCall>();
            auto arg = std::make_shared<VarRef>(); arg->kind=VarKind::Local; arg->name="__x";
            mc->recv = arg; mc->name = s; body->stmts.push_back(mc);
            Param pp; pp.name="__x"; proc->params.push_back(pp); proc->body=body; proc->self=self_;
            result = Value{proc}; return true;
        }
        if (name == "length" || name == "size") { result = Value::integer((std::int64_t)s.size()); return true; }
        if (name == "upcase") { std::string r=s; for(auto&c:r)c=std::toupper((unsigned char)c); result=Value::symbol(r); return true; }
        if (name == "downcase") { std::string r=s; for(auto&c:r)c=std::tolower((unsigned char)c); result=Value::symbol(r); return true; }
        if (name == "<=>") { if(!args[0].is_symbol()){result=Value::nil();return true;} int c=s.compare(args[0].as_symbol().name); result=Value::integer(c<0?-1:(c>0?1:0)); return true; }
    }
    else if (recv.is_nil()) {
        if (name == "to_a") { result = Value::array(); return true; }
        if (name == "to_s") { result = Value::str(""); return true; }
        if (name == "to_i") { result = Value::integer(0); return true; }
        if (name == "to_f") { result = Value::floating(0); return true; }
        if (name == "to_h") { result = Value{std::make_shared<RHash>()}; return true; }
        if (name == "inspect") { result = Value::str("nil"); return true; }
        if (name == "nil?") { result = Value::boolean(true); return true; }
        if (name == "&") { result = Value::boolean(false); return true; }
        if (name == "|") { result = Value::boolean(args[0].truthy()); return true; }
    }
    else if (recv.is_bool()) {
        if (name == "&") { result = Value::boolean(recv.as_bool() && args[0].truthy()); return true; }
        if (name == "|") { result = Value::boolean(recv.as_bool() || args[0].truthy()); return true; }
        if (name == "^") { result = Value::boolean(recv.as_bool() != args[0].truthy()); return true; }
        if (name == "to_s") { result = Value::str(recv.as_bool()?"true":"false"); return true; }
    }

    // Universal methods last.
    return universal_method(recv, name, args, block, result);
}

// ---- Class / module methods -------------------------------------------------

bool Interpreter::class_builtin(const std::shared_ptr<RClass>& cls, const std::string& name,
                                std::vector<Value>& args, std::shared_ptr<RProc> block, Value& result) {
    if (name == "name" || name == "to_s" || name == "inspect") { result = Value::str(cls->name); return true; }
    if (name == "class") { result = Value{builtin_classes_[cls->is_module?"Module":"Class"]}; return true; }
    if (name == "===") {
        bool r=false; if(!args.empty()){ for(RClass* c=class_of(args[0]).get();c;c=c->superclass.get()) if(c==cls.get()){r=true;break;} } result=Value::boolean(r); return true;
    }
    if (name == "==") { result = Value::boolean(!args.empty() && args[0].is_class() && args[0].as_class().get()==cls.get()); return true; }
    if (name == "superclass") { result = cls->superclass?Value{cls->superclass}:Value::nil(); return true; }
    if (name == "ancestors") { std::vector<Value> o; for(RClass* c=cls.get();c;c=c->superclass.get())o.push_back(Value{builtin_classes_.count(c->name)?builtin_classes_[c->name]:std::shared_ptr<RClass>(cls,c)}); result=Value::array(o); return true; }
    if (name == "instance_methods" || name == "methods") { std::vector<Value> o; for(RClass* c=cls.get();c;c=c->superclass.get()) for(auto&[k,v]:c->methods)o.push_back(Value::symbol(k)); result=Value::array(o); return true; }
    if (name == "method_defined?") { std::string m=args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]); result=Value::boolean(cls->lookup(m)!=nullptr); return true; }
    if (name == "const_get") { std::string m=args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]); auto it=cls->constants.find(m); result=it!=cls->constants.end()?it->second:Value::nil(); return true; }
    if (name == "const_set") { std::string m=args[0].is_symbol()?args[0].as_symbol().name:to_s(args[0]); cls->constants[m]=args[1]; result=args[1]; return true; }

    // Constructors for built-in classes.
    if (name == "new") {
        if (cls.get() == builtin_classes_["String"].get()) { result = Value::str(args.empty()?"":to_s(args[0])); return true; }
        if (cls.get() == builtin_classes_["Array"].get()) {
            std::vector<Value> v;
            if (!args.empty() && args[0].is_int()) { std::int64_t n=args[0].as_int(); for(std::int64_t i=0;i<n;i++) v.push_back(block?call_proc(block,{Value::integer(i)}):(args.size()>1?args[1]:Value::nil())); }
            else if (!args.empty() && args[0].is_array()) v = args[0].as_array()->items;
            result = Value::array(v); return true;
        }
        if (cls.get() == builtin_classes_["Hash"].get()) { result = Value{std::make_shared<RHash>()}; return true; }
        // exception subclasses: build object with @message
        for (RClass* c=cls.get();c;c=c->superclass.get()) if (c==builtin_classes_["Exception"].get()) {
            auto obj=std::make_shared<RObject>(); obj->klass=cls; obj->ivars["@message"]=Value::str(args.empty()?cls->name:to_s(args[0]));
            if (cls->lookup("initialize")) call_method(Value{obj},"initialize",args,block);
            result=Value{obj}; return true;
        }
        return false; // generic new handled by caller
    }

    // Math module functions.
    if (cls.get() == builtin_classes_["Math"].get()) {
        double x = args.empty()?0:args[0].to_double();
        if (name=="sqrt") { result=Value::floating(std::sqrt(x)); return true; }
        if (name=="cbrt") { result=Value::floating(std::cbrt(x)); return true; }
        if (name=="sin") { result=Value::floating(std::sin(x)); return true; }
        if (name=="cos") { result=Value::floating(std::cos(x)); return true; }
        if (name=="tan") { result=Value::floating(std::tan(x)); return true; }
        if (name=="atan") { result=Value::floating(std::atan(x)); return true; }
        if (name=="atan2") { result=Value::floating(std::atan2(x,args[1].to_double())); return true; }
        if (name=="exp") { result=Value::floating(std::exp(x)); return true; }
        if (name=="log") { result=Value::floating(args.size()>1?std::log(x)/std::log(args[1].to_double()):std::log(x)); return true; }
        if (name=="log2") { result=Value::floating(std::log2(x)); return true; }
        if (name=="log10") { result=Value::floating(std::log10(x)); return true; }
        if (name=="pow") { result=Value::floating(std::pow(x,args[1].to_double())); return true; }
        if (name=="hypot") { result=Value::floating(std::hypot(x,args[1].to_double())); return true; }
        if (name=="floor") { result=Value::floating(std::floor(x)); return true; }
    }
    return false;
}

} // namespace rb
