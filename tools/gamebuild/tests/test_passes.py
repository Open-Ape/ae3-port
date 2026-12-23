"""One test per pass: a small module goes in, and the lines that matter come out."""
import re
import unittest

from gamebuild import facts, frontend, ir, passes
from gamebuild.symbols import Symbols

SYMBOLS = Symbols({"memcpy": 0x00420000, "_ZN1AC1Ev": 0x00110000, "_ZN1AC2Ev": 0x00110100,
                   "_ZN1AD1Ev": 0x00110200, "_ZN1AD2Ev": 0x00110200}, {})


def run(text, name="a.c", exact=True, others=None):
    """The module after all passes, and the context with the notes."""
    module = ir.parse(text)
    program = facts.Program({name: facts.collect(module), **(others or {})}, SYMBOLS)
    context = passes.Context(name, program, exact)
    return passes.run(module, context), context


class AsmTest(unittest.TestCase):
    LINE = '%2 = call float asm "sll $0,$1,0", "=r,r,~{memory}"(i128 %0) #1, !srcloc !2'

    def test_statement_becomes_a_call(self):
        text, context = run(f"define float @func_00100000(i128 noundef %0) {{\n  {self.LINE}\n  ret float %2\n}}\n")
        key = passes.asm_key("sll $0,$1,0", "=r,r,~{memory},~{dirflag},~{fpsr},~{flags}", "float", ["i128"])
        self.assertRegex(text, f"  %2 = call float @ee_asm_{key}\\(i128 %gb.v\\d+\\)\n")
        self.assertIn(f"declare float @ee_asm_{key}(i128)", text)
        self.assertEqual(context.asm[key]["operands"], ["i128"])
        self.assertEqual(context.notes["func_00100000"], {"asm"})

    def test_key(self):
        import hashlib
        self.assertEqual(passes.asm_key("a", "b", "c", ["d", "e"]), hashlib.sha1(b"a\nb\nc\nd\ne").hexdigest()[:12])

    def test_memory_operand_keeps_its_type(self):
        _, context = run('define void @f(ptr %0) {\n  call void asm "sw $1,$0", "=*m,r"(ptr elementtype(i32) %0, i32 1)\n'
                         "  ret void\n}\n")
        self.assertEqual([a["operands"] for a in context.asm.values()], [["ptr elementtype(i32)", "i32"]])

    def test_several_results_and_narrow_operands(self):
        text, context = run('define void @f(i8 %0) {\n  %2 = call { i32, float } asm "x $0,$1,$2", "=r,=f,r"(i8 %0)\n'
                            "  %3 = extractvalue { i32, float } %2, 0\n  ret void\n}\n")
        key, = context.asm
        self.assertIn("  %gb.results.2 = alloca { i32, float }, align 16\n"
                      f"  call void @ee_asm_{key}_to(ptr %gb.results.2, i8 signext %gb.v1)\n"
                      "  %2 = load { i32, float }, ptr %gb.results.2, align 16\n", text)

    def test_letters_of_the_front_end(self):
        self.assertEqual(passes.final_constraints("=f,=&e,+r,*m,f,~{memory}"),
                         "=x,=&l,+r,*m,x,~{memory},~{dirflag},~{fpsr},~{flags}")
        self.assertEqual(passes.final_constraints(""), "~{dirflag},~{fpsr},~{flags}")

    def test_tie_is_restored(self):
        self.assertEqual(passes.untie("sll $0,$1,0#tie 0=0", "=r,r,~{memory}"), ("sll $0,$1,0", "=r,0,~{memory}"))
        self.assertEqual(passes.untie("a#tie 1=1", "=r,=x,*m,x"), ("a", "=r,=x,*m,1"))


    def test_names_of_data_count_by_their_address(self):
        """The decompilation may give data a name at any time; game/ee/ reads the address."""
        def key(name):
            _, context = run(f'define float @f() {{\n  %1 = call float asm "lui $0,%hi({name})", "=f"()\n  ret float %1\n}}\n')
            return [(k, a["template"]) for k, a in context.asm.items()]
        self.assertEqual(key("memcpy"), key("D_00420000"))
        self.assertEqual(key("memcpy")[0][1], "lui $0,%hi(D_00420000)")
        self.assertEqual(key("unknown")[0][1], "lui $0,%hi(unknown)")


class RoomTest(unittest.TestCase):
    def test_variables_whose_address_goes_away(self):
        """%2 goes to a function, %3 into memory, %4 has 16 bytes already, %5 is only loaded and stored, %6 has as many as a number says."""
        text, _ = run("""%struct.Pair = type { i32, i32 }
define i32 @f(i32 %0, ptr %1) {
  %2 = alloca i32, align 4
  %3 = alloca %struct.Pair, align 4
  %4 = alloca [4 x i32], align 4
  %5 = alloca i32, align 4
  %6 = alloca i8, i32 %0, align 1
  %7 = alloca [5 x i32], align 4
  store i32 %0, ptr %2, align 4
  store ptr %3, ptr %1, align 4
  store i32 %0, ptr %5, align 4
  %8 = getelementptr inbounds [5 x i32], ptr %7, i32 0, i32 1
  call void @memcpy(ptr %2, ptr %4, ptr %6)
  %9 = load i32, ptr %5, align 4
  ret i32 %9
}
declare void @memcpy(ptr, ptr, ptr)
""")
        for line in ("%2 = alloca { i32, [12 x i8] }, align 16", "%3 = alloca { %struct.Pair, [8 x i8] }, align 16",
                     "%4 = alloca [4 x i32], align 16", "%5 = alloca i32, align 4", "%6 = alloca i8, i32 %gb.v1, align 1",
                     "%7 = alloca { [5 x i32], [12 x i8] }, align 16"):
            self.assertIn("  " + line + "\n", text)


class QuadwordTest(unittest.TestCase):
    """The PS2 clears the lowest four bits of an address of 16 bytes. The tests look at the lines for one access each."""

    def lines(self, body, before=""):
        text, _ = run(f"""{before}define void @f(ptr %0, ptr %1, i32 %2) {{
{body}
  ret void
}}
declare void @llvm.memcpy.p0.p0.i32(ptr, ptr, i32, i1)
declare void @llvm.memset.p0.i32(ptr, i8, i32, i1)
""")
        inside = text[text.index("define i64 @f("):text.index("  ret i64")] if "define i64 @f(" in text else text[text.index("define "):text.index("  ret ")]
        return re.sub(r"%gb\.even\d+", "%even", re.sub(r"%gb\.v\d+", "%arg", inside)), text

    def test_a_pointer_is_rounded_down(self):
        lines, text = self.lines("""  %4 = load i128, ptr %0, align 16
  store i128 %4, ptr %1, align 16""")
        self.assertEqual(lines.count("%even = call ptr @llvm.ptrmask.p0.i32(ptr %arg, i32 -16)"), 2)
        self.assertIn("  %4 = load i128, ptr %even, align 16\n", lines)
        self.assertIn("  store i128 %4, ptr %even, align 16\n", lines)
        self.assertIn("declare ptr @llvm.ptrmask.p0.i32(ptr, i32)\n", text)

    def test_members_share_the_rounding_of_their_structure(self):
        """The second member lies 16 bytes behind the first one: the structure's address is rounded, and the compiler sees that it is the same."""
        lines, _ = self.lines("""  %4 = getelementptr inbounds %struct.Two, ptr %0, i32 0, i32 1
  %5 = load <4 x float>, ptr %4, align 16
  store <4 x float> %5, ptr %0, align 16""", "%struct.Two = type { <4 x float>, <4 x float> }\n")
        self.assertEqual(lines.count("ptrmask.p0.i32(ptr %arg, i32 -16)"), 2)
        self.assertIn("  %even = getelementptr i8, ptr %even, i32 16\n  %5 = load <4 x float>, ptr %even, align 16\n", lines)

    def test_a_distance_that_is_no_multiple(self):
        """The sum is rounded and not the start; so is one with a number that the program calculates."""
        lines, _ = self.lines("""  %4 = getelementptr inbounds i8, ptr %0, i32 24
  %5 = load i128, ptr %4, align 16
  %6 = getelementptr inbounds [4 x float], ptr %1, i32 %2
  store i128 %5, ptr %6, align 16""")
        self.assertIn("ptrmask.p0.i32(ptr %4, i32 -16)", lines)
        self.assertIn("ptrmask.p0.i32(ptr %6, i32 -16)", lines)

    def test_what_is_known_stays(self):
        """A variable of the function is where it should be. An address beside a multiple of 16 in it is rounded while building."""
        lines, _ = self.lines("""  %4 = alloca [3 x <4 x float>], align 16
  %5 = getelementptr inbounds [3 x <4 x float>], ptr %4, i32 0, i32 2
  %6 = load <4 x float>, ptr %5, align 16
  store <4 x float> %6, ptr %4, align 16
  %7 = getelementptr inbounds i8, ptr %4, i32 20
  store <4 x float> %6, ptr %7, align 16""")
        self.assertNotIn("ptrmask", lines)
        self.assertIn("  %6 = load <4 x float>, ptr %5, align 16\n  store <4 x float> %6, ptr %4, align 16\n", lines)
        self.assertIn("  %even = getelementptr i8, ptr %4, i32 16\n  store <4 x float> %6, ptr %even, align 16\n", lines)

    def test_copies(self):
        """A structure of 32 bytes with vectors in it, 24 bytes that only happen to lie at such a place, and zeros"""
        lines, _ = self.lines("""  call void @llvm.memcpy.p0.p0.i32(ptr align 16 %0, ptr align 16 %1, i32 32, i1 false)
  call void @llvm.memcpy.p0.p0.i32(ptr align 16 %0, ptr align 8 %1, i32 24, i1 false)
  call void @llvm.memset.p0.i32(ptr align 16 %0, i8 0, i32 64, i1 false)""")
        self.assertEqual(lines.count("ptrmask"), 2)
        self.assertIn("@llvm.memcpy.p0.p0.i32(ptr align 16 %even, ptr align 16 %even, i32 32, i1 false)", lines)
        self.assertIn("@llvm.memcpy.p0.p0.i32(ptr align 1 %arg, ptr align 8 %arg, i32 24, i1 false)", lines)
        self.assertIn("@llvm.memset.p0.i32(ptr align 1 %arg, i8 0, i32 64, i1 false)", lines)

    def test_no_promise_for_what_is_smaller(self):
        lines, _ = self.lines("""  %4 = load float, ptr %0, align 16
  %5 = getelementptr inbounds i8, ptr %0, i32 16
  store ptr %1, ptr %5, align 16
  store i8 1, ptr %1, align 16
  %6 = alloca i64, align 16
  store i64 0, ptr %6, align 16""")
        self.assertNotIn("ptrmask", lines)
        self.assertIn("  %4 = load float, ptr %arg, align 4\n", lines)
        self.assertIn("  store ptr %arg, ptr %5, align 4\n", lines)
        self.assertIn("  store i8 1, ptr %arg, align 1\n", lines)
        self.assertIn("  store i64 0, ptr %6, align 16\n", lines)


class FloatTest(unittest.TestCase):
    BODY = """define float @f(float %0, i8 %1) {
  %3 = fadd float %0, 1.000000e+00
  %4 = fcmp ogt float %3, %0
  %5 = fcmp une float %3, %0
  %6 = uitofp i8 %1 to float
  %7 = fptosi float %6 to i32
  %8 = fpext float %6 to double
  %9 = fneg float %6
  ret float %3
}
"""

    def test_exact(self):
        text, _ = run(self.BODY)
        for line in ("%3 = call float @ee_add_s(float %gb.x0, float 1.000000e+00)",
                     "%4 = call zeroext i1 @ee_lt_s(float %gb.x0, float %3)",
                     "%gb.not.5 = call zeroext i1 @ee_eq_s(float %3, float %gb.x0)", "%5 = xor i1 %gb.not.5, true",
                     "%gb.int.6 = zext i8 %gb.v1 to i32", "%6 = call float @ee_cvt_s_w(i32 %gb.int.6)",
                     "%7 = call i32 @ee_cvt_w_s(float %6)", "%8 = call double @ee_cvt_d_s(float %6)",
                     "%9 = call float @ee_neg_s(float %6)"):
            self.assertIn("  " + line + "\n", text)

    def test_fast_keeps_arithmetic(self):
        text, _ = run(self.BODY, exact=False)
        self.assertIn("  %3 = fadd float %gb.x0, 1.000000e+00\n", text)
        self.assertIn("  %9 = fneg float %6\n", text)
        self.assertIn("@ee_lt_s(", text)
        self.assertIn("@ee_cvt_w_s(", text)

    def test_a_constant_is_the_second_factor(self):
        """The old compiler puts it there, and the PS2 has another last bit for 0.5 * x than for x * 0.5."""
        text, _ = run("define float @f(float %0, float %1) {\n  %3 = fmul float f0x3F000000, %0\n  %4 = fmul float %3, 5.120000e+02\n"
                      "  %5 = fmul float %1, %4\n  %6 = fsub float 1.000000e+00, %5\n  ret float %6\n}\n")
        for line in ("%3 = call float @ee_mul_s(float %gb.x0, float f0x3F000000)", "%4 = call float @ee_mul_s(float %3, float 5.120000e+02)",
                     "%5 = call float @ee_mul_s(float %gb.x1, float %4)", "%6 = call float @ee_sub_s(float 1.000000e+00, float %5)"):
            self.assertIn("  " + line + "\n", text)


class OldCompilerTest(unittest.TestCase):
    def body(self, change, *lines):
        module = ir.parse("define void @f(i32 %0) {\n" + "\n".join("  " + line for line in lines) + "\n  ret void\n}\n")
        change(module, passes.Context("a.cpp", None, True))
        return [line.strip() for line in module.functions[0].body[:-1]]

    def test_local_arrays_lie_at_multiples_of_16(self):
        """0020E958 has `u8 data[0x210]` and writes vectors into it."""
        self.assertEqual(self.body(passes.aligned_locals, "%2 = alloca [528 x i8], align 1", "%3 = alloca %struct.Pair, align 4",
                                   "%4 = alloca i32, align 4", "%5 = alloca [4 x <4 x float>], align 16"),
                         ["%2 = alloca [528 x i8], align 16", "%3 = alloca %struct.Pair, align 16", "%4 = alloca i32, align 4",
                          "%5 = alloca [4 x <4 x float>], align 16"])

    def test_size_of_a_new_array_is_only_a_product(self):
        lines = ["%2 = call { i32, i1 } @llvm.umul.with.overflow.i32(i32 %0, i32 48)", "%3 = extractvalue { i32, i1 } %2, 1",
                 "%4 = extractvalue { i32, i1 } %2, 0", "%5 = select i1 %3, i32 -1, i32 %4"]
        self.assertEqual(self.body(passes.array_sizes, *lines, "%6 = call ptr @_Znaj(i32 %5)")[3], "%5 = add i32 %4, 0")
        self.assertEqual(self.body(passes.array_sizes, *lines, "%6 = call ptr @g(i32 %5)")[3], lines[3])

    def test_undeclared_function_of_the_compiler(self):
        with self.assertRaises(ValueError):
            self.body(passes.built_in, "%2 = call i32 @sqrtf(double 2.0)")

    def test_start_up_code_is_reported(self):
        _, context = run("@llvm.global_ctors = appending global [1 x { i32, ptr, ptr }] [{ i32, ptr, ptr } { i32 65535, ptr @f, ptr null }]\n"
                         "define internal void @f() {\n  ret void\n}\n")
        self.assertEqual([entry[2] for entry in context.data], ["start-up code, left out"])


class UnsetTest(unittest.TestCase):
    def test_variable_that_is_only_read(self):
        """The first is never set, the second is, the third is a vector whose other lanes do not matter."""
        first = "  store {} {}, ptr %{}, align 4, !annotation !5\n"
        module = ir.parse("define i32 @f(i32 %0) {\n  %2 = alloca i32, align 4\n  %3 = alloca i32, align 4\n"
                          "  %4 = alloca <4 x float>, align 16\n" + first.format("i32", "0", 2) + first.format("i32", "0", 3)
                          + "  store <4 x float> zeroinitializer, ptr %4, align 16, !annotation !5\n"
                          "  store i32 %0, ptr %3, align 4\n  %5 = load i32, ptr %2, align 4\n  %6 = load i32, ptr %3, align 4\n"
                          "  %7 = load <4 x float>, ptr %4, align 16\n  ret i32 %5\n}\n")
        context = passes.Context("a.c", None, True)
        passes.unset_variables(module, context)
        self.assertEqual(context.unset, [["f", "i32"]])


class DivisionTest(unittest.TestCase):
    TEXT = ("define i32 @f(i32 %0, i32 %1) {\n  %3 = sdiv i32 %0, %1\n  %4 = urem i32 %3, %1\n  %5 = sdiv i32 %4, 10\n"
            "  ret i32 %5\n}\n")

    def test_unchecked_division(self):
        module = ir.parse(self.TEXT)
        context = passes.Context("a.c", None, True, False, True)
        passes.divisions(module, context)
        self.assertEqual(module.functions[0].body[:3], ["  %3 = call i32 @ee_div_w(i32 %0, i32 %1)",
                                                        "  %4 = call i32 @ee_remu_w(i32 %3, i32 %1)", "  %5 = sdiv i32 %4, 10"])

    def test_checked_division_stays(self):
        self.assertIn("sdiv i32 %3, %4".split(" ")[0], run(self.TEXT)[0])
        self.assertNotIn("ee_div", run(self.TEXT)[0])


class PromiseTest(unittest.TestCase):
    def test_words_go(self):
        self.assertEqual(frontend.PROMISE.sub(
            "", "  %5 = call noalias ptr @f(ptr noundef nonnull align 4 dereferenceable(8) %1, ptr noundef byval(%A) align 16 %2)\n"
            "  %6 = load i8, ptr %5, align 1, !range !5, !noundef !6\n"),
            "  %5 = call ptr @f(ptr align 4 %1, ptr byval(%A) align 16 %2)\n  %6 = load i8, ptr %5, align 1\n")


class ExceptionTest(unittest.TestCase):
    def test_invoke_becomes_a_call(self):
        text, _ = run("""define i32 @f() personality ptr @__gxx_personality_v0 {
  %1 = invoke i32 @func_00100000()
          to label %2 unwind label %3

2:                                                ; preds = %0
  br label %5

3:                                                ; preds = %0
  %4 = landingpad { ptr, i32 }
          catch ptr null
  br label %5

5:                                                ; preds = %3, %2
  %6 = phi i32 [ %1, %2 ], [ 0, %3 ]
  ret i32 %6
}
""")
        self.assertIn("  %gb.v1 = call i64 @c_00100000()\n  %1 = trunc i64 %gb.v1 to i32\n  br label %2\n", text)
        self.assertIn("  %6 = phi i32 [ %1, %2 ]\n", text)
        self.assertNotIn("landingpad", text)
        self.assertNotIn("personality", text)


class NameTest(unittest.TestCase):
    def test_function_and_call(self):
        text, _ = run("define internal i32 @func_00100000(i64 %0) comdat {\n  call void @func_00100040(i64 %0)\n  ret i32 0\n}\n"
                      "declare void @func_00100040(i64)\n")
        self.assertIn("define i64 @f_00100000(i64 %gb.a0) {", text)
        self.assertIn("call { i64, <4 x float> } @c_00100040(i64 %gb.a0)", text)
        self.assertIn("declare { i64, <4 x float> } @c_00100040(i64)", text)

    def test_address_of_a_function_is_the_original_one(self):
        text, _ = run("define void @f(ptr %0) {\n  store ptr @func_00100040, ptr %0, align 4\n"
                      "  call void @g(ptr @func_00100040)\n  ret void\n}\n"
                      "declare void @func_00100040()\ndeclare void @g(ptr)\n")
        self.assertIn("store ptr getelementptr (i8, ptr @ps2, i32 1048640), ptr %gb.v1, align 4", text)
        self.assertIn("ptrtoint ptr getelementptr (i8, ptr @ps2, i32 1048640) to i64", text)

    def test_data_with_an_address_is_not_defined(self):
        text, _ = run('@D_00630000 = global i32 5, align 4\n@"D_00630000+0x10" = external global i32, align 4\n'
                      "define i32 @f() {\n  %1 = load i32, ptr @D_00630000, align 4\n"
                      '  %2 = load i32, ptr @"D_00630000+0x10", align 4\n  ret i32 %1\n}\n')
        self.assertIn("load i32, ptr getelementptr (i8, ptr @ps2, i32 6488064), align 4", text)
        self.assertIn("load i32, ptr getelementptr (i8, ptr @ps2, i32 6488080), align 4", text)
        self.assertNotIn("D_00630000", text)

    def test_without_an_address_things_stay_inside(self):
        text, context = run("@.str = private unnamed_addr constant [2 x i8] c\"a\\00\", align 1\n"
                            "define linkonce_odr dso_local void @_ZN1BD2Ev(ptr %0) unnamed_addr comdat align 2 {\n  ret void\n}\n")
        self.assertIn("define internal { i64, <4 x float> } @_ZN1BD2Ev(i64 %gb.a0) unnamed_addr align 2 {", text)
        self.assertIn('@.str = internal constant [2 x i8] c"a\\00", align 1', text)
        self.assertEqual(context.data, [[".str", "[2 x i8]", "constant"]])

    def test_a_name_that_another_module_shares(self):
        other = {"functions": [["helper", "strong", "void ()", "x", None]], "variables": [], "uses": [], "uses_data": [], "equations": []}
        text, _ = run("define internal void @helper() {\n  ret void\n}\n", others={"b.c": other})
        self.assertIn("define internal { i64, <4 x float> } @helper()", text)
        text, _ = run("define dso_local void @helper() {\n  ret void\n}\n")
        self.assertIn("define { i64, <4 x float> } @helper()", text)

    def test_only_the_owner_defines(self):
        other = {"functions": [["func_00100000", "strong", "void ()", "mark", None]], "variables": [], "uses": [], "uses_data": [],
                 "equations": []}
        text, _ = run("define weak void @func_00100000() {\n  ret void\n}\n", others={"b.c": other})
        self.assertNotIn("define", text)

    def test_constructor_copies(self):
        text, _ = run("define void @_ZN1AC2Ev(ptr %0) {\n  ret void\n}\n"
                      "define void @_ZN1AC1Ev(ptr %0) {\n  call void @_ZN1AC2Ev(ptr %0)\n  ret void\n}\n", name="a.cpp")
        self.assertRegex(text, r"@f_00110000\(i64 %gb.a0\) \{\n1:\n(  .*\n)*  %gb.v\d+ = call { i64, <4 x float> } @f_00110100\(i64 ")

    def test_two_forms_at_one_address(self):
        """D1 only calls D2, and both are the function at 00110200: the body goes there, not a function that calls itself."""
        source = ("define void @_ZN1AD2Ev(ptr %0) {\n  store i32 7, ptr %0, align 4\n  ret void\n}\n"
                  "define void @_ZN1AD1Ev(ptr %0) {\n  call void @_ZN1AD2Ev(ptr %0)\n  ret void\n}\n"
                  "define void @func_00100000(ptr %0) {\n  call void @_ZN1AD1Ev(ptr %0)\n  ret void\n}\n")
        for words in ("", "linkonce_odr "):
            text, _ = run(source.replace("define ", "define " + words), name="a.cpp")
            body = text.split("@f_00110200(i64 %gb.a0)")[1].split("}\n")[0]
            self.assertIn("store i32 7", body)
            self.assertNotIn("f_00110200", body)
            self.assertEqual(text.count("define "), 2)
            self.assertIn("@c_00110200(i64 ", text.split("@f_00100000(i64 %gb.a0)")[1])

    def test_alias(self):
        text, _ = run("@func_00100000 = alias void (ptr), ptr @_ZN1AC2Ev\ndefine void @_ZN1AC2Ev(ptr %0) {\n  ret void\n}\n")
        self.assertIn("@f_00100000 = alias void (ptr), ptr @f_00110100\n", text)

    def test_equation_of_names(self):
        text, _ = run('module asm(target_cpu: "x86-64")\n    "_ZTV1B = D_00630010 - 8"\n@_ZTV1B = external constant { [3 x ptr] }\n'
                      "define ptr @f() {\n  ret ptr getelementptr inbounds ({ [3 x ptr] }, ptr @_ZTV1B, i32 0, i32 0, i32 2)\n}\n")
        self.assertIn("ptr getelementptr (i8, ptr @ps2, i32 6488072), i32 0, i32 0, i32 2)", text)
        self.assertNotIn("module asm", text)

    def test_own_function_with_a_name_of_the_instructions(self):
        text, _ = run("define internal float @ee_min_s(float %0) {\n  ret float %0\n}\n"
                      "define float @f(float %0) {\n  %2 = call float @ee_min_s(float %0)\n  ret float %2\n}\n")
        self.assertIn("call float @own.ee_min_s(float %gb.x0)", text)


class EmptyStatementTest(unittest.TestCase):
    def test_statements_without_text(self):
        """asm("" : : "r"(x));  asm("" : "=r"(y) : "0"(x));  and one with another type, which stays"""
        module = ir.parse("define i32 @f(i32 %0) {\n  call void asm sideeffect \"\", \"r,~{memory}\"(i32 %0)\n"
                          "  %2 = call i32 asm \"\", \"=r,0\"(i32 %0)\n  %3 = call i64 asm \"\", \"=r,0\"(i32 %0)\n  ret i32 %2\n}\n")
        context = passes.Context("a.c", None, True)
        passes.asm_statements(module, context)
        self.assertEqual(module.functions[0].body[0], "  %2 = select i1 true, i32 %0, i32 %0")
        self.assertRegex(module.functions[0].body[1], r"  %3 = call i64 @ee_asm_\w+\(i32 %0\)")
        self.assertEqual(len(context.asm), 1)


class AttributeTest(unittest.TestCase):
    def test_marks_of_the_unoptimised_build_go(self):
        text, _ = run('define void @f() #0 {\n  ret void\n}\nattributes #0 = { noinline nounwind uwtable "a"="b" }\n')
        self.assertIn('attributes #0 = { nounwind noredzone "probe-stack"="inline-asm" "a"="b" }', text)


if __name__ == "__main__":
    unittest.main()
