#ifndef TOZ3_COMMON_TYPE_COMPLEX_H_
#define TOZ3_COMMON_TYPE_COMPLEX_H_
#include <z3++.h>

#include <cstdint>
#include <cstdio>
#include <list>
#include <map>      // std::map
#include <string>   // std::to_string
#include <utility>  // std::pair
#include <vector>   // std::vector

#include "ir/ir.h"
#include "ir/vector.h"
#include "ir/visitor.h"
#include "lib/cstring.h"
#include "lib/exceptions.h"
#include "lib/ordered_map.h"
#include "toz3/common/type_base.h"
#include "type_simple.h"

namespace P4::ToZ3 {

class FunctionClass {
 private:
    std::map<cstring, P4Z3Function> member_functions;

 public:
    FunctionClass() = default;
    // Callbacks capture their receiver. Copies must rebuild them for the new object.
    FunctionClass(const FunctionClass &) = delete;
    FunctionClass &operator=(const FunctionClass &) = delete;
    FunctionClass(FunctionClass &&) = delete;
    FunctionClass &operator=(FunctionClass &&) = delete;
    virtual ~FunctionClass() = default;

    virtual FunOrMethod get_function(cstring name) const {
        auto it = member_functions.find(name);
        if (it != member_functions.end()) {
            return it->second;
        }
        BUG("Name %s not found in function map.", name);
    }
    virtual void add_function(cstring name, P4Z3Function function) {
        member_functions.emplace(name, function);
    }
};

class StructBase : public P4Z3Instance {
 public:
    DECLARE_TYPEINFO(StructBase, P4Z3Instance);

 protected:
    P4State *state;
    ordered_map<cstring, P4Z3Instance *> members;
    std::map<cstring, const IR::Type *> member_types;
    uint64_t width;
    z3::expr valid;
    cstring instance_name;
    void assign_member(cstring name, const P4Z3Instance *value);
    void initialize_validity(cstring input_name, unsigned *header_index,
                             const z3::expr_vector &inputs);

 public:
    StructBase(P4State *state, const IR::Type *type, cstring name, uint64_t member_id);

    uint64_t get_width() const { return width; }
    using P4Z3Instance::get_z3_vars;
    std::vector<std::pair<cstring, z3::expr>> get_z3_vars(
        cstring prefix, const z3::expr *valid_expr) const override;

    const P4Z3Instance *get_const_member(const cstring name) const {
        auto it = members.find(name);
        if (it != members.end()) {
            return it->second;
        }
        BUG("Name %s not found in member map.", name);
    }
    P4Z3Instance *get_member(const cstring name) const override {
        auto it = members.find(name);
        if (it != members.end()) {
            return it->second;
        }
        BUG("Name %s not found in member map.", name);
    }
    virtual const IR::Type *get_member_type(cstring name) const {
        auto it = member_types.find(name);
        if (it != member_types.end()) {
            return it->second;
        }
        BUG("Name %s not found in member type map of %s.", name, get_static_type());
    }

    virtual void update_member(cstring name, P4Z3Instance *val);
    void insert_member(cstring name, P4Z3Instance *val) { members.emplace(name, val); }
    const ordered_map<cstring, P4Z3Instance *> *get_member_map() const { return &members; }
    void set_undefined() override;
    virtual void propagate_validity(const z3::expr *valid_expr);
    void bind_function(const z3::expr_vector &inputs);
    virtual void bind(const z3::expr *bind_var, uint64_t offset);
    virtual void set_list(const std::vector<P4Z3Instance *> &input_list);
    virtual void set_list(const std::map<cstring, P4Z3Instance *> &input_map);

    // copy constructor
    StructBase(const StructBase &other);
    // overload = operator
    StructBase &operator=(const StructBase &other);
    void merge(const z3::expr &cond, const P4Z3Instance &then_expr) override;
    P4Z3Instance *cast_allocate(const IR::Type *dest_type) const override;
    z3::expr operator==(const P4Z3Instance &other) const override;
    z3::expr operator!=(const P4Z3Instance &other) const override;
};

class StructInstance : public StructBase {
 public:
    DECLARE_TYPEINFO(StructInstance, StructBase);

 private:
    using StructBase::StructBase;

 public:
    StructInstance(P4State *state, const IR::Type_StructLike *type, cstring name,
                   uint64_t member_id);
    StructInstance *copy() const override;
    cstring get_static_type() const override { return "StructInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "StructInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    // copy constructor
    StructInstance(const StructInstance &other);
    // overload = operator
    StructInstance &operator=(const StructInstance &other);
};

class HeaderInstance : public StructInstance, public FunctionClass {
 public:
    DECLARE_TYPEINFO(HeaderInstance, StructInstance);

 private:
    using StructInstance::StructInstance;
    // HeaderUnionInstances are friend classes because they need direct var
    // access outside the API
    friend HeaderUnionInstance;

 private:
    HeaderUnionInstance *parent_union = nullptr;

 public:
    HeaderInstance(P4State *state, const IR::Type_Header *type, cstring name, uint64_t member_id);
    void set_valid(const z3::expr &valid_val);
    const z3::expr *get_valid() const;
    void setValid(EvaluationContext *visitor, const IR::Vector<IR::Argument> *args);
    void setInvalid(EvaluationContext *visitor, const IR::Vector<IR::Argument> *args);
    void isValid(EvaluationContext *visitor, const IR::Vector<IR::Argument> *args);
    void propagate_validity(const z3::expr *valid_expr) override;
    void bind(const z3::expr *bind_var, uint64_t offset) override;
    void set_list(const std::vector<P4Z3Instance *> &input_list) override;
    void set_list(const std::map<cstring, P4Z3Instance *> &input_map) override;
    void bind_to_union(HeaderUnionInstance *union_parent);
    HeaderUnionInstance *get_parent_union() const { return parent_union; }

    cstring get_static_type() const override { return "HeaderInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "HeaderInstance(";
        ret += "valid: " + valid.to_string() + ", ";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    // copy constructor
    HeaderInstance *copy() const override;
    HeaderInstance(const HeaderInstance &other);
    // overload = operator
    HeaderInstance &operator=(const HeaderInstance &other);
    z3::expr operator==(const P4Z3Instance &other) const override;
    z3::expr operator!=(const P4Z3Instance &other) const override;
};

class IndexableInstance : public StructBase {
 public:
    DECLARE_TYPEINFO(IndexableInstance, StructBase);

 private:
    using StructBase::StructBase;

 public:
    virtual P4Z3Instance *get_member(const z3::expr &index) const = 0;
    virtual size_t get_int_size() const = 0;
};

class StackInstance : public IndexableInstance, public FunctionClass {
 public:
    DECLARE_TYPEINFO(StackInstance, IndexableInstance);

 private:
    mutable Z3Int nextIndex;
    mutable Z3Int lastIndex;
    mutable Z3Int size;
    size_t int_size;
    const IR::Type *elem_type;

 public:
    explicit StackInstance(P4State *state, const IR::Type_Array *type, cstring name,
                           uint64_t member_id);

    P4Z3Instance *get_member(const z3::expr &index) const override;
    P4Z3Instance *get_member(cstring name) const override;
    const IR::Type *get_member_type(cstring name) const override;
    void update_member(cstring name, P4Z3Instance *val) override;
    using StructBase::get_z3_vars;
    std::vector<std::pair<cstring, z3::expr>> get_z3_vars(
        cstring prefix, const z3::expr *valid_expr) const override;
    cstring get_static_type() const override { return "StackInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "StackInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    size_t get_int_size() const override { return int_size; }
    // Bounds use the internal integer index; the P4 nextIndex member remains bit<32>.
    const z3::expr &get_next_index() const { return *nextIndex.get_val(); }
    void push_front(EvaluationContext *, const IR::Vector<IR::Argument> *);
    void pop_front(EvaluationContext *, const IR::Vector<IR::Argument> *);
    void advance_next();
    void merge(const z3::expr &cond, const P4Z3Instance &then_expr) override;

    // copy constructor
    StackInstance *copy() const override;
    StackInstance(const StackInstance &other);
    // overload = operator
    StackInstance &operator=(const StackInstance &other);
};

class TupleInstance : public IndexableInstance {
 public:
    DECLARE_TYPEINFO(TupleInstance, IndexableInstance);

 public:
    TupleInstance(P4State *state, const IR::Type_Tuple *type, cstring name, uint64_t member_id);

    cstring get_static_type() const override { return "TupleInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "TupleInstance(";
        ret += ")";
        return ret;
    }
    TupleInstance *copy() const override;
    size_t get_int_size() const override { return members.size(); }
    P4Z3Instance *get_member(const z3::expr &index) const override;
};

class HeaderUnionInstance : public StructBase, public FunctionClass {
 public:
    DECLARE_TYPEINFO(HeaderUnionInstance, StructBase);

 private:
    z3::expr get_valid() const;

 public:
    explicit HeaderUnionInstance(P4State *state, const IR::Type_HeaderUnion *type, cstring name,
                                 uint64_t member_id);

    cstring get_static_type() const override { return "HeaderUnionInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "HeaderUnionInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    void update_validity(const HeaderInstance *child, const z3::expr &valid_val);
    void invalidate_fields(const z3::expr &condition);
    void update_member(cstring name, P4Z3Instance *value) override;
    void isValid(EvaluationContext *visitor, const IR::Vector<IR::Argument> *args);
    HeaderUnionInstance *copy() const override;
    // copy constructor
    HeaderUnionInstance(const HeaderUnionInstance &other);
    // overload = operator
    HeaderUnionInstance &operator=(const HeaderUnionInstance &other);
};

class EnumBase : public StructBase, public ValContainer {
 public:
    DECLARE_TYPEINFO(EnumBase, StructBase, ValContainer);

 private:
    using StructBase::StructBase;

 protected:
    const IR::Type_Bits *member_type = &P4_STD_BIT_TYPE;

 public:
    EnumBase(P4State *state, const IR::Type *type, cstring name, uint64_t member_id);
    using StructBase::get_z3_vars;
    std::vector<std::pair<cstring, z3::expr>> get_z3_vars(
        cstring prefix, const z3::expr *valid_expr) const override;
    cstring get_static_type() const override { return "EnumBase"_cs; }
    cstring to_string() const override {
        std::string ret = "EnumBase(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    void set_undefined() override;
    void add_enum_member(cstring error_name);
    void bind(const z3::expr *bind_var, uint64_t offset) override;
    void merge(const z3::expr &cond, const P4Z3Instance &then_expr) override;
    z3::expr operator==(const P4Z3Instance &other) const override;
    z3::expr operator!=(const P4Z3Instance &other) const override;
    P4Z3Instance *operator&(const P4Z3Instance &other) const override;
    P4Z3Instance *operator|(const P4Z3Instance &other) const override;
    void set_enum_val(const z3::expr &enum_input);
    EnumBase(const EnumBase &other);
    virtual EnumBase *instantiate(const NumericVal &enum_val) const = 0;

    // overload = operator
};

class EnumInstance : public EnumBase {
 public:
    DECLARE_TYPEINFO(EnumInstance, EnumBase);

 public:
    EnumInstance(P4State *state, const IR::Type_Enum *type, cstring name, uint64_t member_id);
    cstring get_static_type() const override { return "EnumInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "EnumInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    // copy constructor
    EnumInstance *copy() const override;
    EnumInstance(const EnumInstance &other);
    // overload = operator
    EnumInstance &operator=(const EnumInstance &other);
    EnumInstance *instantiate(const NumericVal &enum_val) const override;
};

class ErrorInstance : public EnumBase {
 public:
    DECLARE_TYPEINFO(ErrorInstance, EnumBase);

 public:
    ErrorInstance(P4State *state, const IR::Type_Error *type, cstring name, uint64_t member_id);
    cstring get_static_type() const override { return "ErrorInstance"_cs; }
    ErrorInstance *copy() const override;

    cstring to_string() const override {
        std::string ret = "ErrorInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    ErrorInstance *instantiate(const NumericVal &enum_val) const override;
};

class SerEnumInstance : public EnumBase {
 public:
    DECLARE_TYPEINFO(SerEnumInstance, EnumBase);

 public:
    SerEnumInstance(P4State *state, const ordered_map<cstring, P4Z3Instance *> &input_members,
                    const IR::Type_SerEnum *type, cstring name, uint64_t member_id);
    cstring get_static_type() const override { return "SerEnumInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "SerSerEnumInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    // TODO: SerEnumInstance is static, so no copy allowed
    SerEnumInstance *copy() const override;
    SerEnumInstance *instantiate(const NumericVal &enum_val) const override;
    P4Z3Instance *cast_allocate(const IR::Type *dest_type) const override;
    P4Z3Instance *operator&(const P4Z3Instance &other) const override;
    P4Z3Instance *operator|(const P4Z3Instance &other) const override;
};

class ListInstance : public StructBase {
 public:
    DECLARE_TYPEINFO(ListInstance, StructBase);

 private:
    bool isLabelled = false;

 public:
    explicit ListInstance(P4State *state, const std::vector<P4Z3Instance *> &val_list,
                          const IR::Type *type);
    explicit ListInstance(P4State *state, const IR::Type_List *list_type, cstring name,
                          uint64_t member_id);
    explicit ListInstance(P4State *state, const std::map<cstring, P4Z3Instance *> &val_map,
                          const IR::Type *type_list);
    cstring get_static_type() const override { return "ListInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "ListInstance(";
        bool first = true;
        for (auto tuple : members) {
            if (!first) {
                ret += ", ";
            }
            ret += tuple.first + ": " + tuple.second->to_string();
            first = false;
        }
        ret += ")";
        return ret;
    }
    P4Z3Instance *cast_allocate(const IR::Type *dest_type) const override;
    ListInstance *copy() const override;
    std::vector<P4Z3Instance *> get_val_list() const;
    std::map<cstring, P4Z3Instance *> get_val_map() const;

    z3::expr operator==(const P4Z3Instance &other) const override;
    z3::expr operator!=(const P4Z3Instance &other) const override;

    bool hasLabels() const { return isLabelled; }
};

class ControlInstance : public P4Z3Instance, public FunctionClass {
 public:
    DECLARE_TYPEINFO(ControlInstance, P4Z3Instance);

 private:
    P4State *state;
    VarMap resolved_const_args;
    const cstring instance_path;

 public:
    // For C.apply(...), the caller determines the path when it invokes C.
    ControlInstance(P4State *state, const IR::Type *decl)
        : ControlInstance(state, decl, {}, cstring()) {}
    explicit ControlInstance(P4State *state, const IR::Type *decl, const VarMap &input_const_args,
                             cstring path);
    // Merge is a no-op here.
    void merge(const z3::expr & /*cond*/, const P4Z3Instance & /*then_expr*/) override{};
    ControlInstance *copy() const override {
        return allocate_instance<ControlInstance>(state, state, p4_type, resolved_const_args,
                                                  instance_path);
    }

    void apply(EvaluationContext *, const IR::Vector<IR::Argument> *);

    cstring get_static_type() const override { return "ControlInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "ControlInstance(";
        return ret + p4_type->toString() + ")";
    }
    P4Z3Instance *cast_allocate(const IR::Type *dest_type) const override;
};

class P4Declaration : public P4Z3Instance {
 public:
    DECLARE_TYPEINFO(P4Declaration, P4Z3Instance);

 private:
    // A wrapper class for declarations
 private:
    const IR::StatOrDecl *decl;

 public:
    // constructor
    // TODO: This is a declaration, not an object. Distinguish!
    explicit P4Declaration(const IR::StatOrDecl *decl) : P4Z3Instance(nullptr), decl(decl) {}
    // Merge is a no-op here.
    void merge(const z3::expr & /*cond*/, const P4Z3Instance & /*then_expr*/) override{};
    // TODO: This is a little pointless....
    P4Declaration *copy() const override {
        return allocate_instance<P4Declaration>(allocation_owner, decl);
    }

    cstring get_static_type() const override { return "P4Declaration"_cs; }
    cstring to_string() const override {
        std::string ret = "P4Declaration(";
        return ret + decl->toString() + ")";
    }
    const IR::StatOrDecl *get_decl() const { return decl; }
};

class P4TableInstance : public P4Declaration, public FunctionClass {
 public:
    DECLARE_TYPEINFO(P4TableInstance, P4Declaration);

 private:
    // A wrapper class for table declarations
 private:
    P4State *state;
    ordered_map<cstring, P4Z3Instance *> members;

 public:
    z3::expr hit;
    TableProperties table_props;
    std::vector<const P4Z3Instance *> evaluated_keys;
    // constructor
    explicit P4TableInstance(P4State *state, const IR::P4Table *p4t);
    explicit P4TableInstance(P4State *state, const IR::StatOrDecl *decl, const z3::expr &hit,
                             TableProperties table_props);
    // Merge is a no-op here.
    void merge(const z3::expr & /*cond*/, const P4Z3Instance & /*then_expr*/) override {}

    P4TableInstance *copy() const override {
        auto *result =
            allocate_instance<P4TableInstance>(state, state, get_decl(), hit, table_props);
        result->evaluated_keys = evaluated_keys;
        return result;
    }

    P4Z3Instance *get_member(cstring name) const override {
        auto it = members.find(name);
        if (it != members.end()) {
            return it->second;
        }
        BUG("Name %s not found in member map.", name);
    }
    void apply(EvaluationContext *, const IR::Vector<IR::Argument> *);

    cstring get_static_type() const override { return "P4TableInstance"_cs; }
    cstring to_string() const override {
        std::string ret = "P4TableInstance(";
        return ret + get_decl()->toString() + ")";
    }
    z3::expr produce_const_match(EvaluationContext *visitor,
                                 std::vector<const P4Z3Instance *> *evaluated_keys,
                                 const IR::ListExpression *entry_keys) const;
};

class ExternInstance : public P4Z3Instance {
 public:
    DECLARE_TYPEINFO(ExternInstance, P4Z3Instance);

 private:
    z3::expr handle;

 public:
    ExternInstance(const IR::Type_Extern *type, const z3::expr &handle)
        : P4Z3Instance(type), handle(handle) {}
    const z3::expr &get_handle() const { return handle; }
    const IR::Type_Extern *type() const { return p4_type->checkedTo<IR::Type_Extern>(); }
    void merge(const z3::expr &cond, const P4Z3Instance &then_expr) override {
        const auto &other = then_expr.checkedTo<ExternInstance>()->handle;
        if (!z3::eq(handle, other)) {
            handle = z3::ite(cond, other, handle);
        }
    }
    cstring get_static_type() const override { return "ExternInstance"_cs; }
    cstring to_string() const override { return handle.to_string(); }
    ExternInstance *copy() const override {
        return allocate_instance<ExternInstance>(allocation_owner, *this);
    }
    P4Z3Instance *cast_allocate(const IR::Type *) const override { return copy(); }
};

}  // namespace P4::ToZ3

#endif  // TOZ3_COMMON_TYPE_COMPLEX_H_
