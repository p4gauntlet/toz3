#include "type_simple.h"

#include <algorithm>
#include <bit>
#include <vector>

#include "ir/id.h"
#include "lib/big_int.h"
#include "lib/exceptions.h"
#include "lib/stringify.h"
#include "state.h"
#include "toz3/common/type_base.h"
#include "toz3/common/type_complex.h"
#include "z3++.h"

namespace P4::ToZ3 {

z3::expr applyFunction(cstring name, const z3::expr_vector &inputs, const z3::sort &range) {
    if (inputs.empty()) {
        return inputs.ctx().constant(name.c_str(), range);
    }
    z3::sort_vector domain(inputs.ctx());
    for (const auto &input : inputs) {
        domain.push_back(input.get_sort());
    }
    return inputs.ctx().function(name.c_str(), domain, range)(inputs);
}

z3::expr zeroValue(const z3::expr &value) {
    auto &ctx = value.ctx();
    if (value.is_bool()) {
        return ctx.bool_val(false);
    }
    if (value.is_bv()) {
        return ctx.bv_val(0, value.get_sort().bv_size());
    }
    return value.is_int() ? ctx.int_val(0) : ctx.string_val("");
}

z3::expr pure_bv_cast(const z3::expr &expr, const z3::sort &dest_type, bool is_signed) {
    // Integer destinations encode the singleton bit<0>, since Z3 has no empty bitvectors.
    if (dest_type.is_int()) {
        return expr.ctx().int_val(0);
    }
    // TODO: Clean this up.
    uint64_t expr_size = 0;
    auto cast_expr = expr;
    if (expr.is_bv()) {
        expr_size = expr.get_sort().bv_size();
    } else if (expr.is_int()) {
        return z3::int2bv(dest_type.bv_size(), expr).simplify();
    } else if (expr.is_bool()) {
        auto *ctx = &expr.get_sort().ctx();
        expr_size = 1;
        cast_expr = z3::ite(expr, ctx->bv_val(1, 1), ctx->bv_val(0, 1));
    } else {
        BUG("Casting %s to a bit vector is not supported.", expr.to_string().c_str());
    }
    // At this point we are only dealing with expr bit vectors.
    auto dest_size = dest_type.bv_size();

    if (expr_size < dest_size) {
        // The target value is larger, extend with zeros or the sign.
        return is_signed ? z3::sext(cast_expr, dest_size - expr_size)
                         : z3::zext(cast_expr, dest_size - expr_size);
    }
    if (expr_size > dest_size) {
        // The target value is smaller, truncate everything on the right.
        return cast_expr.extract(dest_size - 1, 0);
    }
    // Nothing to do just return.
    return cast_expr;
}

z3::expr align_bitvectors(const P4Z3Instance *target, const z3::sort &bv_cast,
                          bool align_bv = false, cstring op = ""_cs) {
    if (const auto *target_int = target->to<Z3Int>()) {
        return pure_bv_cast(*target_int->get_val(), bv_cast);
    }
    if (const auto *target_expr = target->to<Z3Bitvector>()) {
        if (align_bv) {
            return pure_bv_cast(*target_expr->get_val(), bv_cast);
        }
        return *target_expr->get_val();
    }
    P4C_UNIMPLEMENTED("%s: Alignment not implemented for %s.", op, target->get_static_type());
}

/***
===============================================================================
Z3Bitvector
===============================================================================
***/
Z3Bitvector::Z3Bitvector(const P4State *state, const IR::Type *p4_type, const z3::expr &val,
                         bool is_signed)
    : NumericVal(state, p4_type, val), is_signed(is_signed) {
    if (p4_type->is<IR::Type_Bits>()) {
        width = p4_type->width_bits();
    } else if (const auto *tvb = p4_type->to<IR::Type_Varbits>()) {
        width = tvb->size;
    } else if (p4_type->is<IR::Type_Boolean>() || p4_type->is<IR::Type_String>()) {
        // What does a type string mean?
        width = 1;
    } else if (p4_type->is<IR::Type_MatchKind>()) {
        width = INT_WIDTH;
    } else {
        P4C_UNIMPLEMENTED("Unknown bit type %s", p4_type->node_type_name());
    }
    // Z3 has no zero-width bitvectors; bit<0> has the unique value integer zero.
    if (p4_type->is<IR::Type_Bits>() && width == 0) {
        this->val = state->get_z3_ctx()->int_val(0);
    }
}

/****** UNARY OPERANDS ******/

P4Z3Instance *Z3Bitvector::operator-() const {
    if (width == 0) {
        return copy();
    }
    return allocate_instance<Z3Bitvector>(state, state, p4_type, -val, is_signed);
}

P4Z3Instance *Z3Bitvector::operator~() const {
    if (width == 0) {
        return copy();
    }
    return allocate_instance<Z3Bitvector>(state, state, p4_type, ~val, is_signed);
}

P4Z3Instance *Z3Bitvector::operator!() const {
    return allocate_instance<Z3Bitvector>(state, state, p4_type, !val, is_signed);
}

/****** BINARY OPERANDS ******/

namespace {
z3::expr multiply(const z3::expr &left, const z3::expr &right) {
    // Normalize constant products before an enclosing expression distributes
    // them over additions. This matches the shifts produced by strength reduction.
    uint64_t factor = 0;
    if (left.is_numeral() && left.is_numeral_u64(factor) && std::has_single_bit(factor)) {
        return z3::shl(right, std::countr_zero(factor)).simplify();
    }
    if (right.is_numeral() && right.is_numeral_u64(factor) && std::has_single_bit(factor)) {
        return z3::shl(left, std::countr_zero(factor)).simplify();
    }
    return left * right;
}
}  // namespace

P4Z3Instance *Z3Bitvector::operator*(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "*"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, multiply(val, other_expr),
                                          is_signed);
}

P4Z3Instance *Z3Bitvector::operator/(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "/"_cs);
    if (is_signed) {
        return allocate_instance<Z3Bitvector>(state, state, p4_type, val / other_expr, is_signed);
    }
    return allocate_instance<Z3Bitvector>(state, state, p4_type, z3::udiv(val, other_expr),
                                          is_signed);
}

P4Z3Instance *Z3Bitvector::operator%(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "%"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, z3::urem(val, other_expr),
                                          is_signed);
}

P4Z3Instance *Z3Bitvector::operator+(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "+"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val + other_expr, is_signed);
}

P4Z3Instance *Z3Bitvector::operatorAddSat(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "|+|"_cs);
    auto no_overflow = z3::bvadd_no_overflow(val, other_expr, false);
    auto no_underflow = z3::bvadd_no_underflow(val, other_expr);
    auto sort = val.get_sort();
    auto *ctx = &sort.ctx();
    auto big_str = get_max_bv_val(sort.bv_size());
    z3::expr max_val = ctx->bv_val(big_str.c_str(), sort.bv_size());
    return allocate_instance<Z3Bitvector>(
        state, state, p4_type, z3::ite(no_underflow && no_overflow, val + other_expr, max_val),
        is_signed);
}

P4Z3Instance *Z3Bitvector::operator-(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "!="_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val - other_expr, is_signed);
}

P4Z3Instance *Z3Bitvector::operatorSubSat(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "|-|"_cs);
    auto no_overflow = z3::bvsub_no_overflow(val, other_expr);
    auto no_underflow = z3::bvsub_no_underflow(val, other_expr, false);
    auto sort = val.get_sort();
    auto *ctx = &sort.ctx();
    z3::expr min_val = ctx->bv_val(0, sort.bv_size());
    return allocate_instance<Z3Bitvector>(
        state, state, p4_type, z3::ite(no_underflow && no_overflow, val - other_expr, min_val),
        is_signed);
}

namespace {
// Z3 shifts require equal operand widths. Clamp larger counts before narrowing
// them, so a count such as 256 cannot wrap to zero when shifting an 8-bit value.
z3::expr shift_count(const z3::expr &value, const P4Z3Instance &other) {
    const auto *numeric = other.to<NumericVal>();
    BUG_CHECK(numeric, "Non-numeric shift count");
    const auto &count = *numeric->get_val();
    const auto sort = value.get_sort();
    const auto width = sort.bv_size();
    auto &ctx = value.ctx();
    const auto limit = ctx.bv_val(width, width);
    if (count.is_int()) {
        return z3::ite(count >= ctx.int_val(width), limit, pure_bv_cast(count, sort)).simplify();
    }
    if (count.get_sort().bv_size() > width) {
        return z3::ite(z3::uge(count, ctx.bv_val(width, count.get_sort().bv_size())), limit,
                       pure_bv_cast(count, sort))
            .simplify();
    }
    return pure_bv_cast(count, sort);
}
}  // namespace

P4Z3Instance *Z3Bitvector::operator>>(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    const auto count = shift_count(val, other);
    const auto result = is_signed ? z3::ashr(val, count) : z3::lshr(val, count);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, result.simplify(), is_signed);
}

P4Z3Instance *Z3Bitvector::operator<<(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    return allocate_instance<Z3Bitvector>(
        state, state, p4_type, z3::shl(val, shift_count(val, other)).simplify(), is_signed);
}

z3::expr Z3Bitvector::operator==(const P4Z3Instance &other) const {
    // Explicit dispatch avoids C++20's reversed comparison candidates for symbolic equality.
    if (other.is<EnumBase>()) {
        return other.operator==(*this);
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "=="_cs);
    // Mismatched bit vectors evaluate to false.
    // TODO: Check if this is allowed and clean this up.
    if (val.get_sort().is_bv() && other_expr.get_sort().is_bv() &&
        val.get_sort().bv_size() != other_expr.get_sort().bv_size()) {
        return state->get_z3_ctx()->bool_val(false);
    }
    return val == other_expr;
}

z3::expr Z3Bitvector::operator!=(const P4Z3Instance &other) const { return !(*this == other); }

z3::expr Z3Bitvector::operator<(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "<"_cs);
    if (is_signed) {
        return val < other_expr;
    }
    return z3::ult(val, other_expr);
}

z3::expr Z3Bitvector::operator<=(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "<="_cs);
    if (is_signed) {
        return val <= other_expr;
    }
    return z3::ule(val, other_expr);
}

z3::expr Z3Bitvector::operator>(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, ">"_cs);
    if (is_signed) {
        return val > other_expr;
    }
    return z3::ugt(val, other_expr);
}

z3::expr Z3Bitvector::operator>=(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, ">="_cs);
    if (is_signed) {
        return val >= other_expr;
    }
    return z3::uge(val, other_expr);
}

z3::expr Z3Bitvector::operator&&(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "&&"_cs);
    return val && other_expr;
}

z3::expr Z3Bitvector::operator||(const P4Z3Instance &other) const {
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "||"_cs);
    return val || other_expr;
}

P4Z3Instance *Z3Bitvector::operator&(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "&"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val & other_expr, is_signed);
}

P4Z3Instance *Z3Bitvector::operator|(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "|"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val | other_expr, is_signed);
}

P4Z3Instance *Z3Bitvector::operator^(const P4Z3Instance &other) const {
    if (width == 0) {
        return copy();
    }
    auto other_expr = align_bitvectors(&other, val.get_sort(), false, "^"_cs);
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val ^ other_expr, is_signed);
}

P4Z3Instance *Z3Bitvector::concat(const P4Z3Instance &other) const {
    const z3::expr *other_expr = nullptr;
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        if (width == 0) {
            return other_val->cast_allocate(bitType(other_val->width));
        }
        if (other_val->width == 0) {
            return cast_allocate(bitType(width));
        }
        other_expr = other_val->get_val();
        if (p4_type->is<IR::Type_String>() && other_val->get_p4_type()->is<IR::Type_String>()) {
            return allocate_instance<Z3Bitvector>(state, state, p4_type,
                                                  z3::concat(val, *other_expr));
        }
        const auto *concat_type =
            bitType(uint64_t{other_expr->get_sort().bv_size()} + val.get_sort().bv_size());

        return allocate_instance<Z3Bitvector>(state, state, concat_type,
                                              z3::concat(val, *other_expr), is_signed);
    }
    P4C_UNIMPLEMENTED("concat not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Bitvector::cast_allocate(const IR::Type *dest_type) const {
    if (const auto *tn = dest_type->to<IR::Type_Name>()) {
        dest_type = state->resolve_type(tn);
    }
    if (dest_type->equiv(*p4_type)) {
        // Nothing to do, return a copy.
        return this->copy();
    }
    if (const auto *tb = dest_type->to<IR::Type_Bits>()) {
        auto *ctx = &val.get_sort().ctx();
        if (tb->size == 0) {
            return allocate_instance<Z3Bitvector>(state, state, dest_type, ctx->int_val(0));
        }
        auto dest_sort = ctx->bv_sort(tb->size);
        return allocate_instance<Z3Bitvector>(
            state, state, dest_type, pure_bv_cast(val, dest_sort, is_signed), tb->isSigned);
    }
    // TODO: Merge with Bits
    if (const auto *tvb = dest_type->to<IR::Type_Varbits>()) {
        auto *ctx = &val.get_sort().ctx();
        auto dest_sort = ctx->bv_sort(tvb->size);
        return allocate_instance<Z3Bitvector>(state, state, dest_type,
                                              pure_bv_cast(val, dest_sort, is_signed));
    }
    if (dest_type->is<IR::Type_InfInt>()) {
        // TODO: Clean this up and add some checks
        auto *ctx = &val.get_sort().ctx();
        auto dec_str = val.get_decimal_string(0);
        auto int_expr = ctx->int_val(dec_str.c_str());
        return allocate_instance<Z3Int>(state, state, int_expr);
    }
    if (dest_type->is<IR::Type_Boolean>()) {
        auto *ctx = &val.get_sort().ctx();
        auto dest_sort = ctx->bool_sort();
        if (val.is_bool()) {
            // nothing to do just return a new object
            return allocate_instance<Z3Bitvector>(state, state, &BOOL_TYPE, val);
        }
        if (val.is_bv()) {
            z3::expr bool_res = val > 0;
            return allocate_instance<Z3Bitvector>(state, state, &BOOL_TYPE, val > 0);
        }
    }
    if (const auto *te = dest_type->to<IR::Type_Enum>()) {
        auto new_enum = *state->find_var(te->name.name)->to<EnumInstance>();
        return new_enum.instantiate(*this);
    }
    if (const auto *te = dest_type->to<IR::Type_Error>()) {
        auto new_enum = *state->find_var(te->name.name)->to<ErrorInstance>();
        return new_enum.instantiate(*this);
    }
    if (const auto *te = dest_type->to<IR::Type_SerEnum>()) {
        auto new_enum = *state->find_var(te->name.name)->to<SerEnumInstance>();
        return new_enum.instantiate(*this);
    }
    P4C_UNIMPLEMENTED("cast to %s not implemented for %s.", dest_type->node_type_name(),
                      get_static_type());
}

/****** TERNARY OPERANDS ******/
P4Z3Instance *Z3Bitvector::slice(const z3::expr &hi, const z3::expr &lo) const {
    // We have to use int here because Type_Bits uses int
    auto hi_int = hi.simplify().get_numeral_int();
    auto lo_int = lo.simplify().get_numeral_int();
    const auto *slice_type = IR::Type_Bits::get(hi_int - lo_int + 1, false);
    return allocate_instance<Z3Bitvector>(state, state, slice_type,
                                          val.extract(hi_int, lo_int).simplify(), is_signed);
}

Z3Bitvector *Z3Bitvector::copy() const {
    return allocate_instance<Z3Bitvector>(state, state, p4_type, val, is_signed);
}

namespace {
z3::expr mergeValues(const z3::expr &cond, const z3::expr &thenValue, const z3::expr &elseValue) {
    if (cond.is_false() || z3::eq(thenValue, elseValue)) {
        return elseValue;
    }
    if (cond.is_true()) {
        return thenValue;
    }
    if (!thenValue.is_bv()) {
        return z3::ite(cond, thenValue, elseValue);
    }
    if (thenValue.decl().decl_kind() != Z3_OP_BADD && elseValue.decl().decl_kind() != Z3_OP_BADD) {
        return z3::ite(cond, thenValue, elseValue);
    }
    const auto left = thenValue.simplify();
    const auto right = elseValue.simplify();
    std::vector<z3::expr> leftTerms;
    std::vector<z3::expr> rightTerms;
    auto terms = [](const z3::expr &value, std::vector<z3::expr> &result) {
        if (value.decl().decl_kind() == Z3_OP_BADD) {
            for (unsigned idx = 0; idx < value.num_args(); ++idx) {
                result.push_back(value.arg(idx));
            }
        } else {
            result.push_back(value);
        }
    };
    terms(left, leftTerms);
    terms(right, rightTerms);
    auto common = left.ctx().bv_val(0, left.get_sort().bv_size());
    bool factored = false;
    for (auto it = leftTerms.begin(); it != leftTerms.end();) {
        auto match = std::find_if(rightTerms.begin(), rightTerms.end(),
                                  [&](const z3::expr &value) { return z3::eq(*it, value); });
        if (match == rightTerms.end()) {
            ++it;
        } else {
            common = common + *it;
            it = leftTerms.erase(it);
            rightTerms.erase(match);
            factored = true;
        }
    }
    if (!factored) {
        return z3::ite(cond, left, right);
    }
    auto leftRest = left.ctx().bv_val(0, left.get_sort().bv_size());
    auto rightRest = leftRest;
    for (const auto &value : leftTerms) {
        leftRest = leftRest + value;
    }
    for (const auto &value : rightTerms) {
        rightRest = rightRest + value;
    }
    return (common + z3::ite(cond, leftRest, rightRest)).simplify();
}
}  // namespace

void Z3Bitvector::merge(const z3::expr &cond, const P4Z3Instance &then_expr) {
    if (const auto *then_expr_var = then_expr.to<Z3Bitvector>()) {
        val = mergeValues(cond, then_expr_var->val, val);
    } else if (const auto *then_expr_var = then_expr.to<Z3Int>()) {
        val = mergeValues(cond, pure_bv_cast(*then_expr_var->get_val(), val.get_sort()), val);
    } else {
        P4C_UNIMPLEMENTED("Z3Bitvector: Merge with %s of type %s not supported.",
                          then_expr.to_string(), then_expr.get_static_type());
    }
}

/***
===============================================================================
Z3Int
===============================================================================
***/

Z3Int::Z3Int(const P4State *state, const z3::expr &val) : NumericVal(state, &INT_TYPE, val) {}
Z3Int::Z3Int(const P4State *state, const big_int &int_val)
    : NumericVal(state, &INT_TYPE,
                 state->get_z3_ctx()->int_val(Util::toString(int_val, 0, false).c_str())) {}

Z3Int::Z3Int(const P4State *state, int64_t int_val)
    : NumericVal(state, &INT_TYPE, state->get_z3_ctx()->int_val(int_val)) {}

Z3Int::Z3Int(const P4State *state)
    : NumericVal(state, &INT_TYPE, state->get_z3_ctx()->int_val(0)) {}

Z3Int *Z3Int::copy() const { return allocate_instance<Z3Int>(state, state, val); }

void Z3Int::merge(const z3::expr &cond, const P4Z3Instance &then_expr) {
    if (const auto *then_expr_var = then_expr.to<Z3Int>()) {
        if (cond.is_false() || z3::eq(val, then_expr_var->val)) {
            return;
        }
        val = cond.is_true() ? then_expr_var->val : z3::ite(cond, then_expr_var->val, val);
    } else if (const auto *then_expr_var = then_expr.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, then_expr_var->get_val()->get_sort());
        val = z3::ite(cond, *then_expr_var->get_val(), cast_val);
    } else {
        BUG("Unsupported merge class: %s", &then_expr);
    }
}

P4Z3Instance *Z3Int::operator-() const { return allocate_instance<Z3Int>(state, state, -val); }

/****** BINARY OPERANDS ******/

P4Z3Instance *Z3Int::operator*(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return allocate_instance<Z3Int>(state, state, val * other_int->val);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              multiply(cast_val, *other_val->get_val()));
    }
    P4C_UNIMPLEMENTED("* not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator/(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return allocate_instance<Z3Int>(state, state, val / other_int->val);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              z3::udiv(cast_val, *other_val->get_val()));
    }
    P4C_UNIMPLEMENTED("/ not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator%(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return allocate_instance<Z3Int>(state, state, val % other_int->val);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              z3::urem(cast_val, *other_val->get_val()));
    }
    P4C_UNIMPLEMENTED("% not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator+(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return allocate_instance<Z3Int>(state, state, val + other_int->val);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              cast_val + *other_val->get_val());
    }
    P4C_UNIMPLEMENTED("+ not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operatorAddSat(const P4Z3Instance &other) const {
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        auto no_overflow = z3::bvadd_no_overflow(cast_val, *other_val->get_val(), false);
        auto no_underflow = z3::bvadd_no_underflow(cast_val, *other_val->get_val());
        auto sort = cast_val.get_sort();
        cstring big_str = get_max_bv_val(sort.bv_size());
        auto max_val = state->get_z3_ctx()->bv_val(big_str.c_str(), sort.bv_size());
        return allocate_instance<Z3Bitvector>(
            state, state, other_val->get_p4_type(),
            z3::ite(no_underflow && no_overflow, cast_val + *other_val->get_val(), max_val));
    }
    P4C_UNIMPLEMENTED("|+| not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator-(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return allocate_instance<Z3Int>(state, state, val - other_int->val);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              cast_val - *other_val->get_val());
    }
    P4C_UNIMPLEMENTED("- not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operatorSubSat(const P4Z3Instance & /*other*/) const {
    P4C_UNIMPLEMENTED("|-| not implemented for %s.", get_static_type());
}

P4Z3Instance *Z3Int::operator>>(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        auto left = val.simplify().get_decimal_string(0);
        auto big_int_left = big_int(left);
        // Big int does not support huge shifts
        auto right = other_int->val.simplify().get_numeral_int64();
        auto result = big_int_left >> right;
        return allocate_instance<Z3Int>(state, state, result);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        z3::expr cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              z3::lshr(cast_val, *other_val->get_val()));
    }
    P4C_UNIMPLEMENTED(">> not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator<<(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        auto left = val.simplify().get_decimal_string(0);
        auto big_int_left = big_int(left);
        // Big int does not support huge shifts
        auto right = other_int->val.simplify().get_numeral_uint64();
        auto result = big_int_left << right;
        return allocate_instance<Z3Int>(state, state, result);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        z3::expr cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              z3::shl(cast_val, *other_val->get_val()));
    }
    P4C_UNIMPLEMENTED("<< not implemented for %s.", other.get_static_type());
}

z3::expr Z3Int::operator==(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return val == other_int->val;
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        return pure_bv_cast(val, other_val->get_val()->get_sort()) == *other_val->get_val();
    }
    P4C_UNIMPLEMENTED("== not implemented for %s.", other.get_static_type());
}

z3::expr Z3Int::operator!=(const P4Z3Instance &other) const { return !(*this == other); }

z3::expr Z3Int::operator<(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return val < other_int->val;
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        return *other_val > *this;
    }
    P4C_UNIMPLEMENTED("< not implemented for %s.", other.get_static_type());
}

z3::expr Z3Int::operator<=(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return val <= other_int->val;
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        return *other_val >= *this;
    }
    P4C_UNIMPLEMENTED("<= not implemented for %s.", other.get_static_type());
}

z3::expr Z3Int::operator>(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return val > other_int->val;
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        return *other_val < *this;
    }
    P4C_UNIMPLEMENTED("> not implemented for %s.", other.get_static_type());
}

z3::expr Z3Int::operator>=(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        return val >= other_int->val;
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        return *other_val <= *this;
    }
    P4C_UNIMPLEMENTED(">= not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator&(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        auto left = big_int(val.simplify().get_decimal_string(0));
        auto right = big_int(other_int->val.simplify().get_decimal_string(0));
        auto result = left & right;
        return allocate_instance<Z3Int>(state, state, result);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              cast_val & *other_val->get_val());
    }
    P4C_UNIMPLEMENTED("& not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator|(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        auto left = big_int(val.simplify().get_decimal_string(0));
        auto right = big_int(other_int->val.simplify().get_decimal_string(0));
        auto result = left | right;
        return allocate_instance<Z3Int>(state, state, result);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              cast_val | *other_val->get_val());
    }
    P4C_UNIMPLEMENTED("| not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::operator^(const P4Z3Instance &other) const {
    if (const auto *other_int = other.to<Z3Int>()) {
        auto left = big_int(val.simplify().get_decimal_string(0));
        auto right = big_int(other_int->val.simplify().get_decimal_string(0));
        auto result = left ^ right;
        return allocate_instance<Z3Int>(state, state, result);
    }
    if (const auto *other_val = other.to<Z3Bitvector>()) {
        auto cast_val = pure_bv_cast(val, other_val->get_val()->get_sort());
        return allocate_instance<Z3Bitvector>(state, state, other_val->get_p4_type(),
                                              cast_val ^ *other_val->get_val());
    }
    P4C_UNIMPLEMENTED("^ not implemented for %s.", other.get_static_type());
}

P4Z3Instance *Z3Int::cast_allocate(const IR::Type *dest_type) const {
    if (const auto *tn = dest_type->to<IR::Type_Name>()) {
        dest_type = state->resolve_type(tn);
    }
    if (const auto *tb = dest_type->to<IR::Type_Bits>()) {
        if (tb->size == 0) {
            return allocate_instance<Z3Bitvector>(state, state, dest_type,
                                                  state->get_z3_ctx()->int_val(0));
        }
        // TODO: Resolve this
        auto dest_sort = state->get_z3_ctx()->bv_sort(tb->size);
        return allocate_instance<Z3Bitvector>(state, state, tb, pure_bv_cast(val, dest_sort),
                                              tb->isSigned);
    }
    if (const auto *tb = dest_type->to<IR::Type_Boolean>()) {
        return allocate_instance<Z3Bitvector>(state, state, tb, val != 0);
    }
    if (const auto *te = dest_type->to<IR::Type_Enum>()) {
        auto new_enum = *state->find_var(te->name.name)->to<EnumInstance>();
        return new_enum.instantiate(*this);
    }
    if (const auto *te = dest_type->to<IR::Type_Error>()) {
        auto new_enum = *state->find_var(te->name.name)->to<ErrorInstance>();
        return new_enum.instantiate(*this);
    }
    if (const auto *te = dest_type->to<IR::Type_SerEnum>()) {
        auto new_enum = *state->find_var(te->name.name)->to<SerEnumInstance>();
        return new_enum.instantiate(*this);
    }
    if (dest_type->is<IR::Type_InfInt>()) {
        // nothing to do, return a copy
        return this->copy();
    }
    P4C_UNIMPLEMENTED("cast not implemented for %s to type %s.", get_static_type(),
                      dest_type->node_type_name());
}

}  // namespace P4::ToZ3
