"""The calling convention: where values travel, what a definition says about itself, and how definitions and calls change."""
import unittest

from gamebuild import convention, facts, frontend, ir, passes, signatures
from gamebuild.symbols import Symbols

SYMBOLS = Symbols({}, {})
TYPES = """%struct.Int = type { i32 }
%struct.Float = type { float }
%struct.Wrapped = type { %struct.Float }
%struct.Two = type { i32, i32 }
%struct.Aligned = type { float, float }
%struct.Quad = type { i128 }
%struct.Vector = type { float, float, float, float }
%struct.Name = type { [2 x i128] }
%struct.Text = type { [4 x i8] }
%struct.Array = type { [1 x float] }
%union.Number = type { float }
%class.Empty = type { i8 }
"""


def build(text, name="a.cpp", others=None, old=False):
    """The module after all passes, and the context with the remarks. others: {name: IR} of other modules."""
    texts = {name: TYPES + text, **{n: TYPES + t for n, t in (others or {}).items()}}
    program = facts.Program({n: facts.collect(ir.parse(t), old) for n, t in texts.items()}, SYMBOLS)
    context = passes.Context(name, program, True, old)
    return passes.run(ir.parse(texts[name]), context), context


class ConventionTest(unittest.TestCase):
    def shape(self, kind, align=0):
        return convention.Types(ir.parse(TYPES)).shape(kind, align)

    def test_sizes(self):
        for kind, size, align in (("%struct.Name", 32, 16), ("{ i8, i64 }", 16, 8), ("<{ i8, i64 }>", 9, 1), ("[3 x i16]", 6, 2),
                                  ("{ i32, [3 x i8] }", 8, 4), ("<4 x float>", 16, 16), ("{ }", 0, 1)):
            shape = self.shape(kind)
            self.assertEqual((shape.size, shape.align), (size, align), kind)

    def test_structures(self):
        """Every line was checked with the original compiler, see docs/calling-convention.md."""
        for kind, align, argument, result, old in (
                ("%struct.Int", 4, "s", "s", "s"), ("%struct.Float", 4, "f", "f", "f"), ("%struct.Wrapped", 4, "f", "f", "f"),
                ("%struct.Two", 4, "s", "h", "s"), ("%struct.Aligned", 8, "s", "s", "s"), ("%struct.Quad", 16, "q", "q", "q"),
                ("%struct.Vector", 16, "r", "h", "h"), ("%struct.Name", 16, "r", "h", "h"), ("%struct.Text", 4, "s", "h", "s"),
                ("%struct.Array", 4, "s", "s", "s"), ("%union.Number", 4, "s", "s", "s"), ("%class.Empty", 1, "s", "s", "s")):
            shape = self.shape(kind, align)
            self.assertEqual((convention.structure_argument(shape), convention.structure_result(shape, False),
                              convention.structure_result(shape, True)), (argument, result, old), kind)

    def test_places(self):
        self.assertEqual([str(p) for p in convention.places("wfqfqllfw")],
                         ["a0", "f12", "a1", "f13", "a2", "a3", "t0", "f14", "t1"])
        # the ninth argument is in the first slot; 128 bits start at a multiple of 16
        self.assertEqual([str(p) for p in convention.places("wwwwwwwwwfqw")][8:], ["stack+0", "f12", "stack+16", "stack+32"])


class SignatureTest(unittest.TestCase):
    def describe(self, text):
        module = ir.parse(TYPES + text)
        return signatures.describe(module.functions[0], convention.Types(module), False)

    def test_arguments_and_unused_ones(self):
        self.assertEqual(self.describe("""define zeroext i8 @f(ptr %0, <4 x float> %1, float %2) {
  %4 = alloca ptr, align 4
  %5 = alloca <4 x float>, align 16
  store ptr %0, ptr %4, align 4
  store <4 x float> %1, ptr %5, align 16
  %6 = load ptr, ptr %4, align 4
  %7 = load i8, ptr %6, align 1
  ret i8 %7
}
""")[0], "pQF>w8")

    def test_first_and_last_call(self):
        self.assertEqual(self.describe("""define void @f(ptr %0, i32 %1) {
  %3 = alloca ptr, align 4
  store ptr %0, ptr %3, align 4
  %4 = load ptr, ptr %3, align 4
  %5 = call i32 @g(ptr %4, i32 7)
  ret void
}
"""), ["pW>v+?", [["g", "pw>w", ["a0"]]], "g"])

    def test_calls_behind_branches(self):
        """Both ways to %7 are free of calls, so the registers are untouched there, but not behind the call in %7."""
        described = self.describe("""define void @f(ptr %0, i32 %1) {
  %3 = alloca ptr, align 4
  store ptr %0, ptr %3, align 4
  %4 = icmp eq i32 %1, 0
  br i1 %4, label %5, label %7
5:                                                ; preds = %2
  store i32 0, ptr %0, align 4
  br label %7
7:                                                ; preds = %5, %2
  call void @g()
  %8 = icmp eq i32 %1, 1
  br i1 %8, label %9, label %10
9:                                                ; preds = %7
  call void @h()
  br label %10
10:                                               ; preds = %9, %7
  ret void
}
""")
        self.assertEqual(described[1], [["g", ">v", []]])

    def test_a_loop_comes_back_with_other_registers(self):
        body = ["  br label %1", "1:", "  %2 = load i32, ptr %0, align 4", "  call void @g()", "  br label %1"]
        self.assertEqual(signatures.undisturbed(body), {0})

    def test_narrow_result_that_goes_back(self):
        self.assertEqual(self.describe("define i32 @f() {\n  %1 = call zeroext i8 @g()\n  %2 = zext i8 %1 to i32\n"
                                       "  ret i32 %2\n}\n")[2], "g")

    def test_registers_that_go_through(self):
        """f passes one of two arguments to g, so the second one is an argument of f too; h returns through f."""
        self.assertEqual(signatures.resolve({
            "f": ["p>v+?", [["g", "p>v", ["a0"]]], 256], "g": ["pq>v", [], None], 256: [">w", [], None]}),
            {"f": "px>v+w", "g": "pq>v", 256: ">w"})

    def test_128_bits_behind_an_int(self):
        self.assertEqual(signatures.resolve({"f": ["pw>w", [["g", "pw>w", ["a0", "a1"]]], "g"], "g": ["pq>q", [], None]}),
                         {"f": "px>w+q", "g": "pq>q"})

    def test_readable(self):
        self.assertEqual(signatures.readable("hPqfr>h"), (["a0:result", "a1:unused", "a2:128", "f12", "a3:copy"], "v0"))

    def test_readable_result_of_the_last_call(self):
        """A caller finds what the last called function left, so that is what game.json says."""
        for text, result in {"p>v+w": "v0", "p>v+f": "f0", "p>v+q": "v0:128", "p>w+q": "v0:128", "p>v+?": "v0", "p>v": ""}.items():
            self.assertEqual(signatures.readable(text), (["a0"], result))


class DefinitionTest(unittest.TestCase):
    def test_places_of_arguments(self):
        text, _ = build("""define i32 @func_00100000(i32 %0, float %1, <4 x float> %2) {
  %4 = add i32 %0, 1
  %5 = call i32 @func_00100100(<4 x float> %2)
  ret i32 %4
}
""")
        self.assertIn("define i64 @f_00100000(i64 %gb.a0, i64 %gb.a1, float %gb.x0, <4 x float> %gb.x1) {\n3:\n", text)
        self.assertIn("trunc i64 %gb.a0 to i32", text)
        self.assertRegex(text, r"%gb.v\d+ = sext i32 %4 to i64\n  ret i64 %gb.v\d+")

    def test_a_structure_by_address_is_copied(self):
        text, _ = build("""define void @func_00100000(ptr byval(%struct.Name) align 16 %0) {
  store i32 1, ptr %0, align 4
  ret void
}
""")
        self.assertRegex(text, r"(%gb.v\d+) = alloca %struct.Name, align 16\n  (%gb.v\d+) = inttoptr i64 %gb.a0 to ptr\n"
                               r"  call void @llvm.memcpy.p0.p0.i32\(ptr align 16 \1, ptr align 1 \2, i32 32, i1 false\)\n"
                               r"  store i32 1, ptr \1, align 4")

    def test_results(self):
        body = "%struct.{0}) align {1} %0) {{\n  ret void\n}}\n"
        for kind, align, head, back in (("Int", 4, "define i64 @f_00100000()", "ret i64 "), ("Float", 4, "define float @f_00100000()",
                                        "ret float "), ("Two", 4, "define i64 @f_00100000(i64 %gb.a0)", "ret i64 %gb.a0")):
            text, _ = build("define void @func_00100000(ptr sret(" + body.format(kind, align))
            self.assertIn(head, text)
            self.assertIn(back, text)

    def test_bool(self):
        text, _ = build("""define zeroext i1 @func_00100000(i1 zeroext %0) {
  %2 = alloca i8, align 1
  %3 = zext i1 %0 to i8
  store i8 %3, ptr %2, align 1
  %4 = load i8, ptr %2, align 1
  %5 = icmp ne i8 %4, 0
  ret i1 %5
}
""")
        self.assertIn("  %3 = or i8 %gb.v1, 0\n", text)  # the byte as it came, not 0 or 1
        self.assertRegex(text, r"zext i1 %5 to i64\n  ret i64")


class CallTest(unittest.TestCase):
    def test_two_views_of_128_bits(self):
        text, context = build("""define void @func_00100000(i128 %0) {
  call void @func_00100100(i128 %0, float 1.0)
  ret void
}
declare void @func_00100100(i128, float)
""", others={"b.cpp": "define void @func_00100100(<4 x float> %0, float %1) {\n  %3 = fadd float %1, 1.0\n"
                      "  %4 = extractelement <4 x float> %0, i32 0\n  ret void\n}\n"})
        self.assertRegex(text, r"insertelement <4 x float> %gb.v\d+, float 1.0, i32 0\n"
                               r"  %gb.v\d+ = call { i64, <4 x float> } @c_00100100\(i64 %gb.v\d+, <4 x float> %gb.v\d+\)")
        self.assertEqual((context.calls, context.counts["the same view"]), ([], 1))

    def test_missing_argument(self):
        other = {"b.cpp": "define void @func_00100100(i32 %0, float %1) {\n  %3 = add i32 %0, 1\n  %4 = fadd float %1, 1.0\n"
                          "  ret void\n}\n"}
        text, context = build("define void @func_00100000() {\n  call void @func_00100200()\n"
                              "  call void @func_00100100(i32 5)\n  ret void\n}\n", others=other)
        self.assertIn("call { i64, <4 x float> } @c_00100100(i64 5, float 0.0)", text)
        self.assertEqual(context.calls, [["func_00100000", "func_00100100", "an argument is not passed, it is 0", "f12"]])

    def test_own_arguments_go_on(self):
        other = {"b.cpp": "define void @func_00100100(ptr %0, i32 %1) {\n  %3 = load i32, ptr %0\n  %4 = add i32 %1, 1\n  ret void\n}\n"}
        text, context = build("define void @func_00100000(ptr %0) {\n  call void @func_00100100()\n  ret void\n}\n", others=other)
        self.assertIn("define { i64, <4 x float> } @f_00100000(i64 %gb.a0, i64 %gb.a1) {", text)
        self.assertIn("call { i64, <4 x float> } @c_00100100(i64 %gb.a0, i64 %gb.a1)", text)
        self.assertEqual({c[2] for c in context.calls}, {"an argument is not passed, the function's own goes on"})

    def test_pointer_without_arguments(self):
        text, context = build("define void @func_00100000(ptr %0) {\n  %2 = load ptr, ptr %0, align 4\n  call void %2()\n"
                              "  store i32 0, ptr %0, align 4\n  ret void\n}\n")
        self.assertIn("call { i64, <4 x float> } %2(i64 %gb.a0)", text)
        self.assertEqual(context.calls[0][2], "a call through a pointer passes nothing, the function's own arguments go on")

    def test_pointer_with_too_few_arguments(self):
        """`(self->*step)()` in a function that got flags as its second argument: the called function finds them in a1."""
        text, _ = build("define void @func_00100000(ptr %0, i32 %1, float %2) {\n  %4 = load ptr, ptr %0, align 4\n"
                        "  call void %4(ptr %0)\n  call void %4(ptr %0)\n  ret void\n}\n")
        first, second = [line for line in text.split("\n") if " %4(" in line]
        self.assertRegex(first, r"%4\(i64 %gb\.a0, i64 %gb\.a1, float %gb\.x0\)")
        self.assertRegex(second, r"%4\(i64 %gb\.a0\)")  # the first call has used the registers

    def test_an_argument_goes_on_as_the_whole_register(self):
        """00281180 says `s32 arg1` and hands a vector on. Bits 32 to 63 of the register belong to it as well: with the sign of
        the int in their place the vector would lose its second number."""
        other = {"b.cpp": "define void @func_00100100(ptr %0, <4 x float> %1) {\n  %3 = fadd <4 x float> %1, %1\n"
                          "  store <4 x float> %3, ptr %0, align 16\n  ret void\n}\n"}
        text, _ = build("""define void @func_00100000(ptr %0, i32 %1) {
  %3 = alloca i32, align 4
  %4 = alloca i32, align 4
  store i32 0, ptr %4, align 4, !annotation !5
  store i32 %1, ptr %3, align 4
  %5 = load i32, ptr %3, align 4
  store i32 %5, ptr %4, align 4
  %6 = load i32, ptr %4, align 4
  call void @func_00100100(ptr %0, i32 %6)
  ret void
}
""", others=other)
        self.assertIn("@f_00100000(i64 %gb.a0, i64 %gb.a1, float %gb.x0, <4 x float> %gb.x1)", text)
        self.assertRegex(text, r"@c_00100100\(i64 %gb.a0, i64 %gb.a1, float 0.0, <4 x float> %gb.x1\)")

    def test_a_variable_that_others_may_change(self):
        """`g(&x); h(x);`: h gets what g has written, not the argument."""
        text, _ = build("define void @func_00100000(i32 %0) {\n  %2 = alloca i32, align 4\n  store i32 %0, ptr %2, align 4\n"
                        "  call void @func_00100100(ptr %2)\n  %3 = load i32, ptr %2, align 4\n  call void @func_00100200(i32 %3)\n"
                        "  ret void\n}\n")
        self.assertRegex(text, r"(%gb.v\d+) = sext i32 %3 to i64\n  %gb.v\d+ = call .*@c_00100200\(i64 \1\)")

    def test_a_result_goes_on_as_the_whole_register(self):
        """g(f()) and return f()"""
        text, _ = build("define i32 @func_00100000() {\n  %1 = call i32 @func_00100100()\n  %2 = call i32 @func_00100200(i32 %1)\n"
                        "  ret i32 %2\n}\n")
        self.assertRegex(text, r"(%gb.v\d+) = call i64 @c_00100100\(\)[\s\S]*(%gb.v\d+) = call i64 @c_00100200\(i64 \1\)[\s\S]*ret i64 \2\n")

    def test_a_number_made_from_an_argument_is_not_the_register(self):
        """Half of a long, or a short that became an int."""
        text, _ = build("define void @func_00100000(i64 %0, i16 signext %1) {\n  %3 = trunc i64 %0 to i32\n  %4 = sext i16 %1 to i32\n"
                        "  call void @func_00100100(i32 %3, i32 %4)\n  ret void\n}\n")
        self.assertRegex(text, r"@c_00100100\(i64 %gb.v\d+, i64 %gb.v\d+\)")

    def test_narrow_result_keeps_the_register(self):
        text, _ = build("define ptr @func_00100000() {\n  %1 = call zeroext i8 @func_00100100()\n  %2 = zext i8 %1 to i32\n"
                        "  %3 = inttoptr i32 %2 to ptr\n  ret ptr %3\n}\n")
        self.assertRegex(text, r"(%gb.v\d+) = call i64 @c_00100100\(\)\n  %1 = trunc i64 \1 to i8\n  %2 = trunc i64 \1 to i32")

    def test_result_of_the_last_call(self):
        other = {"b.cpp": "define i32 @func_00100100(ptr %0) {\n  %2 = load i32, ptr %0\n  ret i32 %2\n}\n",
                 "c.cpp": "define void @func_00100000(ptr %0) {\n  %2 = call i32 @func_00100100(ptr %0)\n  ret void\n}\n"}
        text, context = build("define i32 @func_00100200(ptr %0) {\n  %2 = call i32 @func_00100000(ptr %0)\n  %3 = add i32 %2, 1\n"
                              "  ret i32 %3\n}\n", others=other)
        self.assertRegex(text, r"call { i64, <4 x float> } @c_00100000\(i64 %gb.a0\)")
        self.assertEqual(context.calls[0][2], "the function declares no result; the one of the function it calls last is used")
        text, _ = build(other["c.cpp"], name="c.cpp", others={"b.cpp": other["b.cpp"]})
        self.assertIn("define { i64, <4 x float> } @f_00100000(i64 %gb.a0)", text)

    def test_result_of_a_function_without_one(self):
        other = {"b.cpp": "define void @func_00100100() {\n  ret void\n}\n"}
        text, context = build("define i32 @func_00100000() {\n  %1 = call i32 @func_00100100()\n  %2 = add i32 %1, 1\n"
                              "  ret i32 %2\n}\n", others=other)
        self.assertRegex(text, r"(%gb.v\d+) = call { i64, <4 x float> } @c_00100100\(\)\n(  .*\n)+  %1 = trunc i64 %gb.v\d+ to i32\n")
        text, _ = build(other["b.cpp"], name="b.cpp")
        self.assertIn("define { i64, <4 x float> } @f_00100100() {\n0:\n  ret { i64, <4 x float> } zeroinitializer", text)
        self.assertEqual(context.calls[0][2], "uses the result of a function that returns nothing")

    def test_result_of_a_function_that_returns_nothing(self):
        """x = f(); return g(1);  g returns nothing and calls nothing, so v0 still holds what f has left."""
        text, _ = build("define i32 @func_00100000() {\n  %1 = call i32 @func_00100200()\n  %2 = call i32 @func_00100300(i32 1)\n  ret i32 %2\n}\n",
                        others={"b.c": "define i32 @func_00100200() {\n  ret i32 5\n}\ndefine void @func_00100300(i32 %0) {\n  ret void\n}\n"})
        self.assertRegex(text, r"@c_00100200\(\)\n(?:.*\n)*  store .*, ptr %gb.left, align 16\n(?:.*\n)*.*@c_00100300\(.*\n"
                               r"  (%gb.v\d+) = load { i64, <4 x float> }, ptr %gb.left, align 16\n(?:.*\n)*  ret ")

    def test_own_arguments_go_on_after_an_inline_function(self):
        """f(self, flags) { if (idle(self)) return; self->step(); }  The old compiler has idle() in f, so flags is still in a1."""
        text, _ = build("define void @func_00100000(ptr %0, i32 %1) {\n  %3 = call i32 @idle(ptr %0)\n  %4 = load ptr, ptr %0, align 4\n"
                        "  call void %4(ptr %0)\n  ret void\n}\n"
                        "define internal i32 @idle(ptr %0) {\n  %2 = load i32, ptr %0, align 4\n  ret i32 %2\n}\n")
        self.assertRegex(text, r"call .*%4\(i64 %gb.a0, i64 %gb.a1\)")

    def test_result_of_64_bits_in_a_variable(self):
        """s32 a = f(); g(a);  f returns 64 bits, and g wants them."""
        text, _ = build("define void @func_00100000() {\n  %1 = alloca i32, align 4\n  %2 = call i32 @func_00100200()\n"
                        "  store i32 %2, ptr %1, align 4\n  %3 = load i32, ptr %1, align 4\n  call void @func_00100300(i32 %3)\n  ret void\n}\n",
                        others={"b.c": "define i64 @func_00100200() {\n  ret i64 5\n}\ndefine void @func_00100300(i64 %0) {\n"
                                       "  %2 = add i64 %0, 1\n  ret void\n}\n"})
        self.assertRegex(text, r"store i64 (%gb.v\d+), ptr %gb.kept.2, align 8\n(?:.*\n)*  (%gb.v\d+) = load i64, ptr %gb.kept.2, align 8\n"
                               r"(?:.*\n)*  (?:%gb.v\d+ = )?call .*@c_00100300\(i64 \2\)")

    def test_structures_in_a_call(self):
        text, _ = build("define void @func_00100000(ptr %0) {\n"
                        "  call void @func_00100100(ptr sret(%struct.Int) align 4 %0, ptr byval(%struct.Float) align 4 %0, "
                        "ptr byval(%struct.Two) align 4 %0)\n  store i32 0, ptr %0, align 4\n  ret void\n}\n")
        self.assertRegex(text, r"(%gb.v\d+) = load float, ptr (%gb.v\d+), align 1\n  (%gb.v\d+) = load i64, ptr \2, align 1\n"
                               r"  (%gb.v\d+) = call { i64, <4 x float> } @c_00100100\(i64 \3, float \1\)\n(?:  .*\n)*?"
                           r"  (%gb.v\d+) = trunc i64 %gb.v\d+ to i32\n  store i32 \5, ptr \2, align 1")

    def test_more_than_eight_arguments(self):
        text, _ = build("define void @func_00100000(i128 %0) {\n  call void @func_00100100(" +
                        ", ".join(f"i32 {i}" for i in range(9)) + ", i128 %0)\n  ret void\n}\n")
        self.assertRegex(text, r"@c_00100100\(i64 0, i64 1, i64 2, i64 3, i64 4, i64 5, i64 6, i64 7, i64 8, i64 0, "
                               r"i64 %gb.v\d+, i64 %gb.v\d+\)")

    def test_variable_arguments(self):
        text, _ = build("define void @func_00100000(ptr %0, ...) {\n  %2 = alloca ptr, align 4\n"
                        "  call void @llvm.va_start.p0(ptr %2)\n  %3 = va_arg ptr %2, double\n"
                        "  call void @llvm.va_end.p0(ptr %2)\n  ret void\n}\n"
                        "define void @func_00100100(ptr %0) {\n"
                        "  call void (ptr, ...) @func_00100000(ptr %0, double 2.0, i32 3)\n  ret void\n}\n")
        self.assertIn("define { i64, <4 x float> } @f_00100000(i64 %gb.a0, ...) {", text)
        self.assertIn("call void @gb_va_slots(ptr %gb.list, ptr %gb.slots, i32 32)", text)
        self.assertRegex(text, r"%3 = load double, ptr %gb.va\d+, align 8")
        self.assertRegex(text, r"call { i64, <4 x float> } @c_00100000\(i64 %gb.a0, i64 %gb.v\d+, i64 3\)")


class HiddenResultTest(unittest.TestCase):
    TEXT = TYPES + """define void @f(ptr %0) {
  call void @g(ptr sret(%struct.Int) align 4 %0)
  call void %1(ptr sret(%struct.Int) align 4 %0)
  call void %2(ptr sret(%struct.Int) align 4 %0)
  ret void
}
declare void @g(ptr sret(%struct.Int) align 4)
"""
    OTHER = """define void @f(ptr %0) {
  call void @g(ptr sret(%struct.Int) align 4 %0)
  %3 = call i64 %1()
  call void %2(ptr sret(%struct.Int) align 4 %0)
  ret void
}
declare void @g(ptr sret(%struct.Int) align 4)
"""

    def test_marks(self):
        self.assertEqual(frontend.doubtful_results(self.TEXT), {"%struct.Int"})
        lines = frontend.mark_hidden(self.TEXT, self.OTHER).split("\n")
        self.assertEqual([('"hidden"' in line) for line in lines if "sret" in line], [True, False, True, True])

    def test_large_structures_need_no_second_look(self):
        self.assertEqual(frontend.doubtful_results(self.TEXT.replace("Int", "Two")), set())


if __name__ == "__main__":
    unittest.main()
