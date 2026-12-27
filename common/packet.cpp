#include "packet.h"

#include "exceptions.h"
#include "frontends/p4/coreLibrary.h"
#include "state.h"
#include "type_inference.h"
#include "visitor_interpret.h"

namespace P4::ToZ3 {
namespace {

constexpr int PACKET_LENGTH_WIDTH = 32;
constexpr int BITS_PER_BYTE = 8;
P4Z3Instance *extractPacket(Z3Visitor *visitor, const IR::Method *method);

z3::expr packet_id(P4State *state) {
    return *state->get_var("$packet_id"_cs)->to<NumericVal>()->get_val();
}

z3::expr cursor(P4State *state) {
    return *state->get_var("$packet_cursor"_cs)->to<NumericVal>()->get_val();
}

z3::expr packet_length(P4State *state) {
    auto &ctx = *state->get_z3_ctx();
    return ctx.function("packet_length", ctx.string_sort(),
                        ctx.bv_sort(PACKET_LENGTH_WIDTH))(packet_id(state));
}

z3::expr packet_read(P4State *state, unsigned width, const z3::expr *variable_size = nullptr) {
    auto &ctx = *state->get_z3_ctx();
    if (width == 0) {
        return ctx.int_val(0);
    }
    // The read depends on packet position, not the temporary's name or the number of visits.
    // Aggregate lookahead and its bitvector lowering therefore share the same value.
    const auto name = "packet_read_" + std::to_string(width);
    if (variable_size != nullptr) {
        return ctx.function((name + "_varbit").c_str(), ctx.string_sort(), ctx.int_sort(),
                            ctx.int_sort(),
                            ctx.bv_sort(width))(packet_id(state), cursor(state), *variable_size);
    }
    return ctx.function(name.c_str(), ctx.string_sort(), ctx.int_sort(), ctx.bv_sort(width))(
        packet_id(state), cursor(state));
}

void reject_packet_operation(Z3Visitor *visitor, const z3::expr &condition, cstring error) {
    auto *state = visitor->get_state();
    // A failed packet operation has not assigned its out argument. Preserve that destination
    // while the parser exit machinery copies back the enclosing parsers' outputs.
    const auto outputs = state->get_copy_out_args();
    state->set_copy_out_args({});
    visitor->reject_parser(condition, error);
    state->set_copy_out_args(outputs);
}

void check_packet_read(Z3Visitor *visitor, const z3::expr &bits) {
    auto *state = visitor->get_state();
    reject_packet_operation(
        visitor, cursor(state) + bits > z3::bv2int(packet_length(state), false) * BITS_PER_BYTE,
        "PacketTooShort"_cs);
}

z3::expr argument(P4State *state, const IR::Method *method, unsigned index) {
    z3::params normalization(*state->get_z3_ctx());
    normalization.set("mul2concat", true);
    // Normalize read sizes before merging paths so strength reduction builds the same cursor
    // and packet-read arguments on both sides of a comparison.
    return state->get_var(method->getParameters()->getParameter(index)->name)
        ->to<ValContainer>()
        ->get_val()
        ->simplify(normalization);
}

// P4 emits the valid headers of a struct, union or stack in member order.
// This gives an aggregate emit and its expansion the same observable effects.
z3::expr emitHeaders(const StructBase &value, z3::expr history) {
    const auto *header = value.to<HeaderInstance>();
    if (header == nullptr) {
        for (const auto &member : *value.get_member_map()) {
            history = emitHeaders(*member.second->checkedTo<StructBase>(), history);
        }
        return history;
    }
    const auto &valid = *header->get_valid();
    if (valid.is_false() || header->get_width() == 0) {
        return history;
    }
    auto &ctx = history.ctx();
    z3::expr_vector fields(ctx);
    // get_z3_vars flattens nested fields and puts header validity first.
    // Guard the whole emission once, so invalid data never enters the history.
    const auto enabled = ctx.bool_val(true);
    const auto values = header->get_z3_vars(""_cs, &enabled);
    for (size_t i = 1; i < values.size(); ++i) {
        const auto &field = values[i].second;
        if (field.is_bool()) {
            fields.push_back(pure_bv_cast(field, ctx.bv_sort(1)));
        } else if (field.is_bv()) {
            fields.push_back(field);
        }
    }
    if (fields.empty()) {
        return history;
    }
    const auto bits = z3::concat(fields);
    const auto append =
        ctx.function("packet_emit", history.get_sort(), bits.get_sort(), history.get_sort());
    return z3::ite(valid, append(history, bits), history);
}

}  // namespace

P4Z3Instance *execute_packet_method(Z3Visitor *visitor, const IR::Method *method,
                                    const IR::Type_Extern *receiver) {
    auto *state = visitor->get_state();
    auto &ctx = *state->get_z3_ctx();
    const auto &core = P4CoreLibrary::instance();
    if (receiver->name == core.packetOut.name) {
        BUG_CHECK(method->name == core.packetOut.emit.name, "Unknown packet_out method %1%",
                  method);
        const auto name = method->getParameters()->getParameter(0)->name;
        const auto *value = state->get_var(name)->checkedTo<StructBase>();
        state->set_extern_history(emitHeaders(*value, state->extern_history()));
        return allocate_instance<VoidResult>(state);
    }
    const auto *return_type = state->resolve_type(method->type->returnType);
    if (method->name == core.packetIn.length.name) {
        return allocate_instance<Z3Bitvector>(state, state, IR::Type_Bits::get(PACKET_LENGTH_WIDTH),
                                              packet_length(state));
    }
    if (method->name == core.packetIn.advance.name) {
        const auto bits = z3::bv2int(argument(state, method, 0), false);
        check_packet_read(visitor, bits);
        if (!state->has_exited()) {
            state->update_var(
                "$packet_cursor"_cs,
                allocate_instance<Z3Int>(state, state, (cursor(state) + bits).simplify()));
        }
        return allocate_instance<VoidResult>(state);
    }
    if (method->name == core.packetIn.lookahead.name) {
        const auto width = serialized_size(*state, return_type, false).convert_to<unsigned>();
        check_packet_read(visitor, ctx.int_val(width));
        auto *result = state->gen_instance(cstring(UNDEF_LABEL), return_type);
        if (state->has_exited()) {
            return result;
        }
        const auto input = packet_read(state, width);
        if (auto *aggregate = result->to_mut<StructBase>()) {
            const auto valid = ctx.bool_val(true);
            aggregate->propagate_validity(&valid);
            aggregate->bind(&input, width);
            return aggregate;
        }
        return Z3Bitvector(state, bitType(width), input).cast_allocate(return_type);
    }
    if (method->name == core.packetIn.extract.name) {
        return extractPacket(visitor, method);
    }
    throw UnsupportedFeatureError("Unsupported packet_in method " + method->name.name);
}

namespace {
P4Z3Instance *extractPacket(Z3Visitor *visitor, const IR::Method *method) {
    auto *state = visitor->get_state();
    auto &ctx = *state->get_z3_ctx();
    const auto *parameter = method->getParameters()->getParameter(0);
    const auto *header_type = state->resolve_type(parameter->type);
    auto bits =
        ctx.int_val(Util::toString(serialized_size(*state, header_type, false), 0, false).c_str());
    const bool variable = method->getParameters()->size() == 2;
    if (variable) {
        bits = bits + z3::bv2int(argument(state, method, 1), false);
    }
    check_packet_read(visitor, bits);
    if (state->has_exited()) {
        return allocate_instance<VoidResult>(state);
    }
    if (variable) {
        const auto maximum = serialized_size(*state, header_type, true);
        reject_packet_operation(visitor,
                                bits > ctx.int_val(Util::toString(maximum, 0, false).c_str()),
                                "HeaderTooShort"_cs);
    }
    if (state->has_exited()) {
        return allocate_instance<VoidResult>(state);
    }
    auto *result = state->gen_instance(cstring(UNDEF_LABEL), header_type)->to_mut<StructBase>();
    CHECK_NULL(result);
    const auto valid = ctx.bool_val(true);
    result->propagate_validity(&valid);
    if (result->get_width() != 0U) {
        const auto input = packet_read(state, result->get_width(), variable ? &bits : nullptr);
        result->bind(&input, result->get_width());
    }
    state->update_var(parameter->name, result);
    state->update_var("$packet_cursor"_cs,
                      allocate_instance<Z3Int>(state, state, (cursor(state) + bits).simplify()));
    return allocate_instance<VoidResult>(state);
}
}  // namespace

}  // namespace P4::ToZ3
