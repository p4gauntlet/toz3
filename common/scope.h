#ifndef TOZ3_COMMON_SCOPE_H_
#define TOZ3_COMMON_SCOPE_H_

#include <cstddef>
#include <map>      // std::map
#include <utility>  // std::pair
#include <vector>   // std::vector

#include "type_complex.h"

namespace P4::ToZ3 {

class P4Scope {
 private:
    // maps of local values and types
    std::map<cstring, P4Declaration *> static_decls;
    std::map<cstring, std::vector<P4Declaration *>> overloads;
    // Depth of the enclosing scope for callable lookup. Zero denotes the global scope.
    size_t callable_parent = 0;
    VarMap var_map;
    std::map<cstring, const IR::Type *> type_map;
    bool is_returned = false;

    std::vector<std::pair<z3::expr, P4Z3Instance *>> return_exprs;
    std::vector<std::pair<z3::expr, VarMap>> return_states;
    std::vector<z3::expr> forward_conds;
    std::vector<z3::expr> return_conds;
    CopyArgs copy_out_args;

 public:
    /****** STATIC DECLS ******/
    size_t get_callable_parent() const { return callable_parent; }
    void set_callable_parent(size_t depth) { callable_parent = depth; }
    P4Declaration *get_static_decl(cstring name) const {
        auto it = static_decls.find(name);
        if (it != static_decls.end()) {
            return it->second;
        }
        BUG("Key %s not found in static declaration map.", name);
    }
    void declare_static_decl(cstring name, P4Declaration *val) {
        static_decls[name] = val;
        overloads[name].push_back(val);
    }
    const std::vector<P4Declaration *> &get_overloads(cstring name) const {
        return overloads.at(name);
    }
    bool has_static_decl(cstring name) const { return static_decls.count(name) > 0; }
    const std::map<cstring, P4Declaration *> *get_decl_map() const { return &static_decls; }
    /****** VARIABLES ******/
    P4Z3Instance *get_var(cstring name) const {
        auto it = var_map.find(name);
        if (it != var_map.end()) {
            return it->second.first;
        }
        BUG("Key %s not found in var map.", name);
    }
    const IR::Type *get_var_type(cstring name) const {
        auto it = var_map.find(name);
        if (it != var_map.end()) {
            return it->second.second;
        }
        BUG("Key %s not found in var map.", name);
    }
    void update_var(cstring name, P4Z3Instance *val) { var_map.at(name).first = val; }
    void declare_var(cstring name, P4Z3Instance *val, const IR::Type *decl_type) {
        // If the variable already exists, we override.
        var_map[name] = {val, decl_type};
    }
    bool has_var(cstring name) const { return var_map.count(name) > 0; }
    const VarMap &get_var_map() const { return var_map; }

    /****** TYPES ******/
    void add_type(cstring type_name, const IR::Type *t) { type_map[type_name] = t; }

    const IR::Type *get_type(cstring type_name) const {
        auto it = type_map.find(type_name);
        if (it != type_map.end()) {
            return it->second;
        }
        BUG("Key %s not found in scope type map.", type_name);
    }

    bool has_type(cstring name) const { return type_map.count(name) > 0; }

    const IR::Type *resolve_type(const IR::Type *type) const {
        const IR::Type *ret_type = type;
        if (const auto *tn = type->to<IR::Type_Name>()) {
            cstring type_name = tn->path->name.name;
            return get_type(type_name);
        }
        return ret_type;
    }
    /****** RETURN AND EXIT MANAGEMENT ******/
    void set_copy_out_args(const CopyArgs &input_args) { copy_out_args = input_args; }
    CopyArgs get_copy_out_args() const { return copy_out_args; }
    bool has_returned() const { return is_returned; }
    void set_returned(bool return_state) { is_returned = return_state; }

    void push_forward_cond(const z3::expr &forward_cond) {
        return forward_conds.push_back(forward_cond);
    }
    std::vector<z3::expr> get_forward_conds() const { return forward_conds; }
    void pop_forward_cond() { forward_conds.pop_back(); }

    void push_return_cond(const z3::expr &return_cond) {
        return return_conds.push_back(return_cond);
    }
    std::vector<z3::expr> get_return_conds() const { return return_conds; }

    void push_return_expr(const z3::expr &cond, P4Z3Instance *return_expr) {
        return_exprs.emplace_back(cond, return_expr);
    }
    std::vector<std::pair<z3::expr, P4Z3Instance *>> get_return_exprs() const {
        return return_exprs;
    }
    void push_return_state(const z3::expr &cond, const VarMap &state) {
        return_states.emplace_back(cond, state);
    }
    const std::vector<std::pair<z3::expr, VarMap>> &get_return_states() const {
        return return_states;
    }
    void clear_return_states() { return_states.clear(); }
    void clear_return_exprs() { return_exprs.clear(); }

    P4Scope clone() const {
        auto new_scope = *this;
        for (const auto &value_tuple : get_var_map()) {
            auto var_name = value_tuple.first;
            auto *member_cpy = value_tuple.second.first->copy();
            new_scope.update_var(var_name, member_cpy);
        }
        return new_scope;
    }
    friend inline std::ostream &operator<<(std::ostream &out, const P4Scope &scope) {
        const auto &var_map = scope.get_var_map();
        for (auto it = var_map.begin(); it != var_map.end(); ++it) {
            const cstring name = it->first;
            auto val = it->second;
            out << name << ": " << *val.first;
            if (std::next(it) != var_map.end()) {
                out << ", ";
            }
        }
        return out;
    }
};

using ProgState = std::vector<P4Scope>;

}  // namespace P4::ToZ3

#endif  // TOZ3_COMMON_SCOPE_H_
