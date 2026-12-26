#include <gtest/gtest.h>

#include <string>

#include "frontends/common/parseInput.h"
#include "interpreter_state.h"
#include "toz3/common/create_z3.h"
#include "toz3/common/state.h"
#include "toz3/common/visitor_interpret.h"

namespace P4::ToZ3 {
namespace {
TEST(CallableScope, GlobalAndLocalActionsUseTheirOwnDeclarations) {
    InterpreterTestState interpreter;
    const auto *program = parseP4String(R"(
        action g(inout bit<8> b) { b = ~b; }
        action f(inout bit<8> b) { g(b); }
        control C(out bit<8> x, out bit<8> y, out bit<8> z) {
            action g(inout bit<8> b) { b = 0x99; }
            action local(inout bit<8> b) { g(b); }
            apply {
                x = 0x0f;
                f(x);
                y = 0;
                local(y);
                z = y;
                .g(z);
            }
        }
        control Stage(out bit<8> x, out bit<8> y, out bit<8> z);
        package Top(Stage c);
        Top(C()) main;
    )");
    ASSERT_NE(program, nullptr);
    interpreter.visitor.visit(program);
    const auto summary =
        gen_state_from_instance(&interpreter.visitor, get_main_decl(&interpreter.state));
    const auto &outputs = summary.at("c"_cs).first;
    EXPECT_EQ(outputs.at(0).second.simplify().get_numeral_uint(), 0xf0U);
    EXPECT_EQ(outputs.at(1).second.simplify().get_numeral_uint(), 0x99U);
    EXPECT_EQ(outputs.at(2).second.simplify().get_numeral_uint(), 0x66U);
}

class ReceiverTest : public ::testing::Test, protected InterpreterTestState {
 protected:
    ReceiverTest() { state.push_scope(); }
    void evaluate(const char *source) {
        const auto *program = parseP4String(source);
        ASSERT_NE(program, nullptr);
        visitor.visit(program);
        const auto *control = state.get_type("C"_cs)->to<IR::P4Control>();
        ASSERT_NE(control, nullptr);
        for (const auto *local : control->controlLocals) {
            visitor.visit(local);
        }
        visitor.visit(control->body);
    }
    unsigned value(cstring name) {
        return state.get_var(name)->to<NumericVal>()->get_val()->simplify().get_numeral_uint();
    }
};

TEST_F(ReceiverTest, ReturnedHeaderReceiverEvaluatesFunctionExactlyOnce) {
    evaluate(R"(
        header H { bit<8> x; }
        H f(inout bit<8> count) {
            count += 1;
            H h;
            h.setValid();
            return h;
        }
        control C() { bit<8> calls = 0; bool valid = f(calls).isValid(); apply {} }
    )");
    EXPECT_EQ(value("calls"_cs), 1U);
    EXPECT_TRUE(state.get_var("valid"_cs)->to<NumericVal>()->get_val()->simplify().is_true());
}

TEST_F(ReceiverTest, HeaderValidityReceiverEffectsArePreservedInLoops) {
    evaluate(R"(
        header H { bit<8> x; }
        H f(inout bit<8> count) {
            count += 1;
            H h;
            h.setValid();
            return h;
        }
        control C() {
            bit<8> calls = 0;
            apply {
                for (bit<8> i = 0; calls < 2; i += 1) {
                    bool valid = f(calls).isValid();
                }
            }
        }
    )");
    EXPECT_EQ(value("calls"_cs), 2U);
    EXPECT_TRUE(state.get_termination_condition().simplify().is_true());
}

TEST_F(ReceiverTest, CompoundAssignmentSavesIndexAndOldValueBeforeRightSide) {
    evaluate(R"(
        bit<8> next(inout bit<8> i) { bit<8> old = i; i += 1; return old; }
        bit<8> rhs(inout bit<8> value) { value = 99; return 5; }
        void run(inout bit<8>[2] v, inout bit<8> i) {
            v[next(i)] += rhs(v[0]);
        }
        control C() { bit<8> index = 0; bit<8>[2] values = { 3, 7 }; apply {} }
    )");
    const IR::MethodCallExpression call(
        new IR::PathExpression("run"_cs),
        new IR::Vector<IR::Argument>{new IR::Argument(new IR::PathExpression("values"_cs)),
                                     new IR::Argument(new IR::PathExpression("index"_cs))});
    visitor.visit(&call);
    EXPECT_EQ(value("index"_cs), 1U);
    const auto *array = state.get_var<StackInstance>("values"_cs);
    EXPECT_EQ(array->get_member("0"_cs)->to<NumericVal>()->get_val()->simplify().get_numeral_uint(),
              8U);
    EXPECT_EQ(array->get_member("1"_cs)->to<NumericVal>()->get_val()->simplify().get_numeral_uint(),
              7U);
}

TEST_F(ReceiverTest, NamedArgumentsEvaluateInCallSiteOrder) {
    evaluate(R"(
        bit<8> next(inout bit<8> i) { bit<8> old = i; i += 1; return old; }
        void capture(inout bit<8> z, in bit<8> first, in bit<8> second) {
            z = (first << 4) + second;
        }
        void run(inout bit<8> z, inout bit<8> i) {
            capture(z = z, second = next(i), first = next(i));
        }
        control C() { bit<8> calls = 0; bit<8> result = 0; apply {} }
    )");
    const IR::MethodCallExpression call(
        new IR::PathExpression("run"_cs),
        {new IR::PathExpression("result"_cs), new IR::PathExpression("calls"_cs)});
    visitor.visit(&call);
    EXPECT_EQ(value("calls"_cs), 2U);
    EXPECT_EQ(value("result"_cs), 16U);
}

TEST_F(ReceiverTest, NestedSymbolicDestinationsPreserveOtherElementsAndSliceBits) {
    evaluate(R"(
        struct Row { bit<8>[2] fields; }
        void set(inout Row[2] rows, in bit<1> row, in bit<1> column) {
            rows[row].fields[column][7:2][3:1] = 3w5;
        }
        control C() {
            Row[2] rows = { { { 1, 2 } }, { { 3, 4 } } };
            bit<1> row;
            bit<1> column;
            apply {}
        }
    )");
    state.update_var("row"_cs, state.gen_instance("row"_cs, IR::Type_Bits::get(1)));
    state.update_var("column"_cs, state.gen_instance("column"_cs, IR::Type_Bits::get(1)));
    const IR::MethodCallExpression call(
        new IR::PathExpression("set"_cs),
        {new IR::PathExpression("rows"_cs), new IR::PathExpression("row"_cs),
         new IR::PathExpression("column"_cs)});
    visitor.visit(&call);
    const auto row = *state.get_var<NumericVal>("row"_cs)->get_val();
    const auto column = *state.get_var<NumericVal>("column"_cs)->get_val();
    const auto *rows = state.get_var<StackInstance>("rows"_cs);
    for (unsigned i = 0; i < 2; ++i) {
        const auto *fields = rows->get_member(cstring(std::to_string(i)))->get_member("fields"_cs);
        for (unsigned j = 0; j < 2; ++j) {
            const auto actual =
                *fields->get_member(cstring(std::to_string(j)))->to<NumericVal>()->get_val();
            const unsigned before = 1 + 2 * i + j;
            // Nested slices select bits 5:3 of the original element.
            const auto expected =
                z3::ite(row == ctx.bv_val(i, 1) && column == ctx.bv_val(j, 1),
                        ctx.bv_val(before | (5U << 3U), 8), ctx.bv_val(before, 8));
            z3::solver solver(ctx);
            solver.add(actual != expected);
            EXPECT_EQ(solver.check(), z3::unsat);
        }
    }
}

TEST_F(ReceiverTest, SymbolicMethodReceiverMutatesOnlyTheSelectedHeader) {
    evaluate(R"(
        header H { bit<8> x; }
        control C() {
            H[2] headers;
            bit<1> index;
            apply { headers[index].setValid(); }
        }
    )");
    const auto index = *state.get_var<NumericVal>("index"_cs)->get_val();
    const auto *headers = state.get_var<StackInstance>("headers"_cs);
    for (unsigned i = 0; i < 2; ++i) {
        const auto valid =
            *headers->get_member(cstring(std::to_string(i)))->to<HeaderInstance>()->get_valid();
        z3::solver solver(ctx);
        solver.add(valid != (index == ctx.bv_val(i, 1)));
        EXPECT_EQ(solver.check(), z3::unsat);
    }
}

TEST_F(ReceiverTest, DefaultHeaderDiffersFromDefaultFieldInitializer) {
    evaluate(R"(
        header H { bit<8> x; }
        enum E { A, B }
        enum bit<8> Z { A = 2, B = 3 }
        control C() {
        H invalid = ...;
        H valid = { ... };
        H partial = { 7, ... };
        H[2] stack = ...;
        E e = ...;
        Z z = ...; apply {} }
    )");
    EXPECT_TRUE(state.get_var<HeaderInstance>("invalid"_cs)->get_valid()->is_false());
    const auto *valid = state.get_var<HeaderInstance>("valid"_cs);
    EXPECT_TRUE(valid->get_valid()->is_true());
    EXPECT_EQ(valid->get_member("x"_cs)->to<NumericVal>()->get_val()->get_numeral_uint(), 0U);
    EXPECT_EQ(state.get_var<HeaderInstance>("partial"_cs)
                  ->get_member("x"_cs)
                  ->to<NumericVal>()
                  ->get_val()
                  ->get_numeral_uint(),
              7U);
    const auto *stack = state.get_var<StackInstance>("stack"_cs);
    EXPECT_TRUE(stack->get_member("0"_cs)->to<HeaderInstance>()->get_valid()->is_false());
    EXPECT_TRUE(stack->get_member("1"_cs)->to<HeaderInstance>()->get_valid()->is_false());
    EXPECT_EQ(state.get_var<EnumInstance>("e"_cs)->get_val()->get_numeral_uint(), 0U);
    EXPECT_EQ(state.get_var<SerEnumInstance>("z"_cs)->get_val()->get_numeral_uint(), 0U);
}

TEST_F(ReceiverTest, SizeMethodDoesNotEvaluateItsReceiver) {
    evaluate(R"(
        header H { bit<7> x; varbit<9> y; }
        H f(inout bit<8> count) { count += 1; H h; return h; }
        control C() { bit<8> calls = 0;
        const int minimum = f(calls).minSizeInBits();
        const int maximum = f(calls).maxSizeInBytes();
        H[0] empty;
        const int element = empty[0].maxSizeInBits(); apply {} }
    )");
    EXPECT_EQ(value("calls"_cs), 0U);
    EXPECT_EQ(value("minimum"_cs), 7U);
    EXPECT_EQ(value("maximum"_cs), 2U);
    EXPECT_EQ(value("element"_cs), 16U);
}

TEST_F(ReceiverTest, ZeroWidthValuesRemainZeroAcrossArithmeticAndBinding) {
    evaluate(R"(
        enum bit<0> E { Z = 0 }
        header H { bit<0> empty; bit<8> field; }
        control C() {
        bit<0> a = 7;
        bit<0> b = a + (bit<0>) 255;
        bit<8> c = (bit<8>) b;
        H h; apply {} }
    )");
    EXPECT_EQ(value("a"_cs), 0U);
    state.get_var("a"_cs)->set_undefined();
    EXPECT_EQ(value("a"_cs), 0U);
    EXPECT_EQ(value("b"_cs), 0U);
    EXPECT_EQ(value("c"_cs), 0U);
    const auto *enumeration = state.get_var<SerEnumInstance>("E"_cs);
    EXPECT_EQ(enumeration->get_val()->get_numeral_uint(), 0U);
    auto *header = state.get_var<HeaderInstance>("h"_cs)->copy();
    header->bind(nullptr, 0);
    EXPECT_EQ(header->get_width(), 8U);
    EXPECT_EQ(header->get_member("empty"_cs)->to<NumericVal>()->get_val()->get_numeral_uint(), 0U);
}

TEST_F(ReceiverTest, ForInArrayIteratesOverASnapshotWithoutAliasingElements) {
    evaluate(R"(
        void run(inout bit<8>[2] values, inout bit<8> sum) {
            for (bit<8> value in values) {
                sum += value;
                values[1] = 99;
                value = 0;
            }
        }
        control C() { bit<8>[2] values = { 3, 7 }; bit<8> sum = 0; apply {} }
    )");
    const IR::MethodCallExpression call(
        new IR::PathExpression("run"_cs),
        {new IR::PathExpression("values"_cs), new IR::PathExpression("sum"_cs)});
    visitor.visit(&call);
    EXPECT_EQ(value("sum"_cs), 10U);
    const auto *array = state.get_var<StackInstance>("values"_cs);
    EXPECT_EQ(array->get_member("0"_cs)->to<NumericVal>()->get_val()->simplify().get_numeral_uint(),
              3U);
    EXPECT_EQ(array->get_member("1"_cs)->to<NumericVal>()->get_val()->simplify().get_numeral_uint(),
              99U);
}

TEST_F(ReceiverTest, MatchKindsFromSeparateDeclarationsHaveDistinctValues) {
    evaluate(R"(
        match_kind { exact, ternary }
        match_kind { range }
        control C() { apply {} }
    )");
    const auto *exact = state.get_var<NumericVal>("exact"_cs);
    const auto *ternary = state.get_var<NumericVal>("ternary"_cs);
    const auto *range = state.get_var<NumericVal>("range"_cs);
    EXPECT_TRUE((*exact->get_val() != *ternary->get_val()).simplify().is_true());
    EXPECT_TRUE((*exact->get_val() != *range->get_val()).simplify().is_true());
    EXPECT_TRUE((*ternary->get_val() != *range->get_val()).simplify().is_true());
}

}  // namespace
}  // namespace P4::ToZ3
