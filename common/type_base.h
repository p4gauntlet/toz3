#ifndef TOZ3_COMMON_TYPE_BASE_H_
#define TOZ3_COMMON_TYPE_BASE_H_

#include <z3++.h>

#include <algorithm>
#include <cstdio>
#include <map>  // std::map
#include <memory>
#include <stack>    // std::stack
#include <utility>  // std::pair
#include <variant>  // std::variant
#include <vector>   // std::vector

#include "ir/ir.h"
#include "lib/castable.h"
#include "lib/cstring.h"
#include "util.h"

namespace P4::ToZ3 {

using namespace P4::literals;  // NOLINT

class EvaluationContext;
class P4State;
class P4Z3Instance;
class Z3Int;
class Z3Bitvector;
class VoidResult;
class StructInstance;
class HeaderInstance;
class HeaderUnionInstance;
class EnumInstance;
class ErrorInstance;
class SerEnumInstance;
class ListInstance;
class ExternInstance;
class P4TableInstance;

using P4Z3Function = std::function<void(EvaluationContext *, const IR::Vector<IR::Argument> *)>;
using FunOrMethod = std::variant<P4Z3Function, const IR::Method *>;

struct Z3Slice {
    z3::expr hi;
    z3::expr lo;
};

inline std::ostream &operator<<(std::ostream &out, const Z3Slice &z3_slice) {
    out << "[" << z3_slice.hi << ":" << z3_slice.lo << "]";
    return out;
}

// Some static type definitions we can exploit when generating Z3 expressions
static const IR::Type_Boolean BOOL_TYPE{};
static const IR::Type_String STRING_TYPE{};
static const IR::Type_Void VOID_TYPE{};
static const IR::Type_InfInt INT_TYPE{};
static const IR::Type_Bits P4_STD_BIT_TYPE{32, false};

struct ParamInfo {
    const IR::ParameterList params;
    const IR::Vector<IR::Argument> arguments;
    const IR::TypeParameters type_params;
    const IR::Vector<IR::Type> type_args;
};

struct TableProperties {
    cstring table_name;
    std::vector<const IR::KeyElement *> keys;
    std::vector<const IR::MethodCallExpression *> actions;
    const IR::MethodCallExpression *default_action = nullptr;
    struct Entry {
        const IR::ListExpression *keys;
        const IR::MethodCallExpression *action;
        bool is_const = false;
    };
    std::vector<Entry> entries;
    bool immutable = false;
};

class P4Z3Node : public ICastable {
 public:
    DECLARE_TYPEINFO(P4Z3Node);

 public:
    template <typename T>
    T *to_mut() {
        return to<T>();
    }

    virtual cstring get_static_type() const = 0;
    virtual cstring to_string() const = 0;
    friend inline std::ostream &operator<<(std::ostream &out, const P4Z3Node &type) {
        return out << type.to_string();
    }
};

using NameOrIndex = std::variant<cstring, z3::expr>;
// A saved address: evaluate the receiver, indices and slices once, then reuse it
// for assignments and copy-out. Members and slices are stored from root to leaf.
class MemberStruct {
 public:
    cstring main_member = nullptr;
    // Evaluated receiver without a variable name, e.g. a header returned by f() in f().isValid().
    P4Z3Instance *temporary = nullptr;
    std::vector<NameOrIndex> members;
    // Saved stack address for the nextIndex effect of extract(stack.next).
    std::shared_ptr<MemberStruct> next_stack;
    std::vector<Z3Slice> end_slices;

    bool has_index() const {
        return std::any_of(members.begin(), members.end(), [](const auto &member) {
            return std::holds_alternative<z3::expr>(member);
        });
    }

    cstring to_string() const {
        std::stringstream ret;
        ret << *this;
        return ret;
    }
    friend inline std::ostream &operator<<(std::ostream &out, const MemberStruct &member_struct) {
        out << (member_struct.temporary ? "<temporary>"_cs : member_struct.main_member);
        for (const auto &member : member_struct.members) {
            if (const auto *name = std::get_if<cstring>(&member))
                out << "." << *name;
            else
                out << "[" << std::get<z3::expr>(member) << "]";
        }
        for (const auto &end_slice : member_struct.end_slices) {
            out << end_slice;
        }
        return out;
    }
};

using CopyArgs = std::vector<std::pair<MemberStruct, cstring>>;

struct ParserError : public std::exception {
    const char *what() const noexcept override { return "Parserexception"; }
};

class P4Z3Instance : public P4Z3Node {
 public:
    DECLARE_TYPEINFO(P4Z3Instance, P4Z3Node);

 protected:
    const IR::Type *p4_type = nullptr;
    const P4State *allocation_owner = nullptr;

    template <typename T, typename... Args>
    friend T *allocate_instance(const P4State *state, Args &&...args);

 public:
    explicit P4Z3Instance(const IR::Type *p4_type) : p4_type(p4_type) {}
    virtual ~P4Z3Instance() = default;

    const IR::Type *get_p4_type() const { return p4_type; }
    /****** UNARY OPERANDS ******/
    virtual P4Z3Instance *operator-() const {
        P4C_UNIMPLEMENTED("- not implemented for %s", to_string());
    }
    virtual P4Z3Instance *operator~() const {
        P4C_UNIMPLEMENTED("~ not implemented for %s", to_string());
    }
    virtual P4Z3Instance *operator!() const {
        P4C_UNIMPLEMENTED("! not implemented for %s", to_string());
    }
    /****** BINARY OPERANDS ******/
    virtual P4Z3Instance *operator*(const P4Z3Instance & /*var*/) const {
        P4C_UNIMPLEMENTED("* not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator/(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("/ not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator%(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("% not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator+(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("+ not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operatorAddSat(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("|+| not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator-(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("- not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operatorSubSat(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("|-| not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator>>(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED(">> not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator<<(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("<< not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator==(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("== not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator!=(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("!= not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator<(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("< not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator<=(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("<= not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator>(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("> not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator>=(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED(">= not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator&&(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("&& not implemented for %s.", get_static_type());
    }
    virtual z3::expr operator||(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("|| not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator&(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("& not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator|(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("| not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *operator^(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("^ not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *concat(const P4Z3Instance & /*other*/) const {
        P4C_UNIMPLEMENTED("concat not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *cast_allocate(const IR::Type * /*dest_sort*/) const {
        P4C_UNIMPLEMENTED("cast_allocate not implemented for %s.", get_static_type());
    }
    /****** TERNARY OPERANDS ******/
    virtual P4Z3Instance *slice(const z3::expr & /*hi*/, const z3::expr & /*lo*/) const {
        P4C_UNIMPLEMENTED("slice not implemented for %s.", get_static_type());
    }
    /****** CUSTOM FUNCTIONS ******/
    virtual void merge(const z3::expr & /*cond*/, const P4Z3Instance & /*then_var*/) {
        P4C_UNIMPLEMENTED("Complex expression merge not implemented for %s.", get_static_type());
    }
    std::vector<std::pair<cstring, z3::expr>> get_z3_vars(cstring prefix = ""_cs) const {
        return get_z3_vars(prefix, nullptr);
    }
    virtual std::vector<std::pair<cstring, z3::expr>> get_z3_vars(
        cstring /*prefix*/, const z3::expr * /*valid*/) const {
        P4C_UNIMPLEMENTED("get_z3_vars not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *copy() const {
        P4C_UNIMPLEMENTED("Copy not implemented for %s.", get_static_type());
    }
    virtual void set_undefined() {
        P4C_UNIMPLEMENTED("set_undefined not implemented for %s.", get_static_type());
    }
    virtual P4Z3Instance *get_member(cstring /*member_name*/) const {
        P4C_UNIMPLEMENTED("get_member not implemented for %s.", get_static_type());
    }

    P4Z3Instance(const P4Z3Instance &other)
        : p4_type(other.p4_type), allocation_owner(other.allocation_owner) {}
};

void retain_instance(const P4State &state, std::unique_ptr<P4Z3Instance> instance);

// Interpreter pointers can alias across snapshots of a scope. Own each allocation
// once for the lifetime of its P4State, while the pointers in scopes remain borrowed.
template <typename T, typename... Args>
T *allocate_instance(const P4State *state, Args &&...args) {
    auto instance = std::make_unique<T>(std::forward<Args>(args)...);
    auto *result = instance.get();
    result->allocation_owner = state;
    if (state == nullptr) {
        // Standalone values transfer ownership to the caller.
        return instance.release();
    }
    retain_instance(*state, std::move(instance));
    return result;
}

using VarMap = ordered_map<cstring, std::pair<P4Z3Instance *, const IR::Type *>>;
using MainResult =
    ordered_map<cstring, std::pair<std::vector<std::pair<cstring, z3::expr>>, const IR::Type *>>;

}  // namespace P4::ToZ3

#endif  // TOZ3_COMMON_TYPE_BASE_H_
