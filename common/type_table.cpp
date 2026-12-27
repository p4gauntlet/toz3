#include <z3++.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "evaluation_context.h"
#include "frontends/p4/coreLibrary.h"
#include "ir/ir.h"
#include "ir/vector.h"
#include "lib/cstring.h"
#include "lib/exceptions.h"
#include "lib/iterator_range.h"
#include "state.h"
#include "toz3/common/type_base.h"
#include "toz3/common/type_simple.h"
#include "toz3/common/util.h"
#include "type_complex.h"

namespace P4::ToZ3 {
namespace {
const IR::MethodCallExpression *actionCall(const IR::Expression *expression) {
    if (const auto *call = expression->to<IR::MethodCallExpression>()) {
        return call;
    }
    if (expression->is<IR::PathExpression>()) {
        return new IR::MethodCallExpression(expression);
    }
    P4C_UNIMPLEMENTED("Unsupported action %s of type %s", expression, expression->node_type_name());
}

const IR::P4Action *resolveAction(P4State *state, const IR::MethodCallExpression *call) {
    const auto *path = call->method->checkedTo<IR::PathExpression>()->path;
    const auto resolved = state->resolve_callable(*path, *call->arguments);
    return resolved.declaration->checkedTo<IR::P4Action>();
}

TableProperties tableProperties(P4State *state, const IR::P4Table *table, cstring path) {
    TableProperties properties;
    properties.table_name = path;
    properties.immutable = table->hasAnnotation(IR::Annotation::hiddenAnnotation);
    if (const auto *key = table->getKey()) {
        for (const auto *element : key->keyElements) {
            properties.keys.push_back(element);
        }
    }
    if (const auto *actions = table->getActionList()) {
        // A pass may reorder the action list. Use the unqualified names because
        // LocalizeAllActions moves global actions into the enclosing control.
        std::vector<std::pair<cstring, const IR::MethodCallExpression *>> choices;
        for (const auto *action : actions->actionList) {
            if (!action->hasAnnotation(IR::Annotation::defaultOnlyAnnotation)) {
                const auto *call = actionCall(action->expression);
                const auto *decl = resolveAction(state, call);
                choices.emplace_back(infer_name(decl, decl->name.name), call);
            }
        }
        std::stable_sort(choices.begin(), choices.end(),
                         [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &choice : choices) {
            properties.actions.push_back(choice.second);
        }
    }
    if (const auto *action = table->getDefaultAction()) {
        properties.default_action = actionCall(action);
    }
    if (const auto *entries = table->getEntries()) {
        const auto *property =
            table->properties->getProperty(IR::TableProperties::entriesPropertyName);
        properties.immutable |= property->isConstant;
        for (const auto *entry : entries->entries) {
            properties.entries.push_back(
                {entry->getKeys(), actionCall(entry->getAction()), entry->isConst});
        }
    }
    return properties;
}

// The action list supplies the data-plane arguments. The selected entry supplies
// the remaining arguments, which can differ even for two entries with the same action.
const IR::MethodCallExpression *bindAction(P4State *state, const IR::MethodCallExpression *call,
                                           cstring prefix, const z3::expr_vector &key) {
    const auto *params = resolveAction(state, call)->getParameters();
    const auto supplied = call->arguments->size();
    if (supplied == params->size()) {
        return call;
    }
    auto *args = call->arguments->clone();
    for (size_t i = supplied; i < params->size(); ++i) {
        const auto *param = params->getParameter(i);
        BUG_CHECK(param->direction == IR::Direction::None, "Missing argument for %1%", param);
        const auto arg = prefix + "." + std::to_string(i - supplied);
        state->declare_var(arg, state->gen_result(arg, param->type, key), param->type);
        args->push_back(new IR::Argument(param->name, new IR::PathExpression(arg)));
    }
    return new IR::MethodCallExpression(call->method, args);
}

z3::expr matchesEntry(EvaluationContext *visitor, P4State *state,
                      const std::vector<const P4Z3Instance *> &keys,
                      const IR::ListExpression *entry_keys) {
    z3::expr match = state->get_z3_ctx()->bool_val(true);
    for (size_t idx = 0; idx < keys.size(); ++idx) {
        const auto *key_eval = keys.at(idx);
        const auto *c_key = entry_keys->components.at(idx);
        if (c_key->is<IR::DefaultExpression>()) {
            continue;
        }
        if (const auto *range = c_key->to<IR::Range>()) {
            visitor->evaluate(range->left);
            const auto *min = state->copy_expr_result();
            visitor->evaluate(range->right);
            const auto *max = state->get_expr_result();
            match = match && (*min <= *key_eval && *key_eval <= *max);
        } else if (const auto *mask_expr = c_key->to<IR::Mask>()) {
            visitor->evaluate(mask_expr->left);
            const auto *val = state->copy_expr_result();
            visitor->evaluate(mask_expr->right);
            const auto *mask = state->get_expr_result();
            match = match && (*(*key_eval & *mask) == *(*val & *mask));
        } else {
            visitor->evaluate(c_key);
            match = match && (*key_eval == *state->get_expr_result());
        }
    }
    return match;
}
}  // namespace

P4TableInstance::P4TableInstance(P4State *state, const IR::P4Table *table, cstring path)
    : P4TableInstance(state, table, state->get_z3_ctx()->bool_val(false),
                      tableProperties(state, table, path)) {}

P4TableInstance::P4TableInstance(P4State *state, const IR::StatOrDecl *decl, const z3::expr &hit,
                                 TableProperties table_props)
    : P4Declaration(decl), state(state), hit(hit), table_props(std::move(table_props)) {
    members.insert({"action_run"_cs, this});
    members.insert({"hit"_cs, allocate_instance<Z3Bitvector>(state, state, &BOOL_TYPE, hit)});
    members.insert({"miss"_cs, allocate_instance<Z3Bitvector>(state, state, &BOOL_TYPE, !hit)});
    cstring apply_str = "apply"_cs;
    if (const auto *table = decl->to<IR::P4Table>()) {
        apply_str = mangle_name(apply_str, table->getApplyParameters()->size());
    }
    add_function(apply_str, [this](EvaluationContext *visitor,
                                   const IR::Vector<IR::Argument> *args) { apply(visitor, args); });
}

void P4TableInstance::apply(EvaluationContext *visitor, const IR::Vector<IR::Argument> *args) {
    auto &ctx = *state->get_z3_ctx();
    const auto *table = get_decl()->checkedTo<IR::P4Table>();
    const auto *params = table->getApplyParameters();
    const auto *type_params = table->getApplyMethodType()->getTypeParameters();
    const ParamInfo param_info = {*params, *args, *type_params, {}};
    state->copy_in(visitor, param_info);

    // Key expressions may have side effects, and the action may modify a key field.
    std::vector<const P4Z3Instance *> values;
    z3::expr_vector key(ctx);
    for (const auto *element : table_props.keys) {
        visitor->evaluate(element->expression);
        const auto *value = state->copy_expr_result();
        values.push_back(value);
        key.push_back(*value->checkedTo<ValContainer>()->get_val());
    }

    std::vector<std::pair<z3::expr, VarMap>> action_vars;
    std::map<cstring, z3::expr> actions;
    bool all_exited = true;
    // Use the same guards for action_run and the effects of executing each action.
    enum class Lookup { Hit, Miss };
    const auto run = [&](const IR::MethodCallExpression *call, const z3::expr &cond,
                         Lookup lookup) {
        if (cond.is_false()) {
            return;
        }
        const auto name =
            call != nullptr ? call->method->toString() : P4CoreLibrary::instance().noAction.name;
        const auto [it, inserted] = actions.emplace(name, cond);
        if (!inserted) {
            it->second = it->second || cond;
        }
        if (call == nullptr) {
            all_exited = false;
            return;
        }
        auto old_vars = state->clone_vars();
        state->push_forward_cond(cond);
        visitor->evaluate(call);
        state->pop_forward_cond();
        if (!state->has_exited()) {
            all_exited = false;
            if (lookup == Lookup::Miss) {
                // Merge the hit branches into the state left by the default action.
                return;
            }
            action_vars.emplace_back(cond, state->get_vars());
        }
        state->set_exit(false);
        state->restore_vars(old_vars);
    };

    const auto prefix = "$table."_cs + table_props.table_name;
    auto matched = ctx.bool_val(false);
    for (const auto &entry : table_props.entries) {
        auto match = matchesEntry(visitor, state, values, entry.keys);
        if (!table_props.immutable && !entry.is_const) {
            // The control plane can replace the initial contents of a mutable table.
            match = match && ctx.bool_const((prefix + ".initial").c_str());
        }
        run(entry.action, (match && !matched).simplify(), Lookup::Hit);
        matched = matched || match;
    }

    const auto count = table_props.actions.size();
    if (!table_props.immutable && !key.empty() && count != 0) {
        // The same table and key select the same action across applications and
        // compiler snapshots. Codes outside the action list denote a miss.
        const auto width = std::bit_width(count);
        const auto choice = applyFunction(prefix + ".action", key, ctx.bv_sort(width));
        for (size_t i = 0; i < count; ++i) {
            const auto cond = !matched && choice == ctx.bv_val(i, width);
            const auto label = prefix + ".arg." + std::to_string(i);
            run(bindAction(state, table_props.actions[i], label, key), cond, Lookup::Hit);
        }
        matched = matched || z3::ult(choice, ctx.bv_val(count, width));
    }
    const auto new_hit = matched.simplify();
    // All misses use the same default arguments, independent of the key.
    const auto *fallback = table_props.default_action;
    if (fallback != nullptr) {
        fallback = bindAction(state, fallback, prefix + ".default", z3::expr_vector(ctx));
    }
    run(fallback, (!new_hit).simplify(), Lookup::Miss);
    state->set_exit(all_exited);
    for (auto &branch : Util::iterator_range(action_vars).reverse()) {
        state->merge_vars(branch.first, branch.second);
    }
    auto *result =
        allocate_instance<P4TableInstance>(state, state, get_decl(), new_hit, table_props);
    result->action_matches = std::move(actions);
    state->set_expr_result(result);
    state->copy_out();
}
}  // namespace P4::ToZ3
