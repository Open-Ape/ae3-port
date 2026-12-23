"""Arithmetic with constants. The expected numbers come from Sony's compiler (x040921)."""
import re
import struct
import unittest

from gamebuild import folding, frontend, textrules


def single(text):
    return folding.write(folding.read(text, "float"), "float")


class LiteralTest(unittest.TestCase):
    def rule(self, text):
        return textrules.exact_literals(text)

    def test_nearest_number_in_hexadecimal(self):
        for text, bits in {"0.1f": 1036831949, "0.3f": 1050253722, "59.94f": 1114620559, "3.14159265f": 1078530011}.items():
            new = self.rule(text)
            self.assertRegex(new, r"^0x1\.[0-9a-f]+p[+-]\d+f$")
            self.assertEqual(struct.pack("<f", float.fromhex(new[:-1])), struct.pack("<I", bits), text)
        self.assertEqual(float.fromhex(self.rule("0.1")), 0.1)
        self.assertEqual(self.rule("x = 1e-3;"), "x = 0x1.0624dd2f1a9fcp-10;")

    def test_exact_numbers_and_other_words_stay(self):
        for text in ("1.0f", "0.5", "3.e2f", "100", "0x1.8p3", "0x10", "v1.x", "f0.y", '"0.1f"', "// 0.1f", "1e9", "a.b1.5"):
            self.assertEqual(self.rule(text), text)


class ConstantTest(unittest.TestCase):
    def fold(self, *lines):
        text = "\n".join(["define float @f(float %0) {", *("  " + line for line in lines), "}"])
        return folding.plain_arithmetic(text).split("\n")[1:-1]

    def call(self, name, result, types, arguments, operation, more='metadata !"round.towardzero", '):
        return f'%{name} = call {result} @llvm.experimental.constrained.{operation}.{types}({arguments}, {more}metadata !"fpexcept.ignore") #2'

    def test_division_is_cut_off(self):
        """1.0f / 3.0f"""
        self.assertEqual(self.fold(self.call(1, "float", "f32", "float 1.000000e+00, float 3.000000e+00", "fdiv"), "ret float %1"),
                         ["  ret float f0x3EAAAAAA"])

    def test_chain_and_sign(self):
        """-(float)(1.0 / 3.0 * 2.0)"""
        self.assertEqual(self.fold(
            self.call(1, "double", "f64", "double 1.000000e+00, double 3.000000e+00", "fdiv"),
            self.call(2, "double", "f64", "double %1, double 2.000000e+00", "fmul"),
            self.call(3, "float", "f32.f64", "double %2", "fptrunc"), "%4 = fneg float %3", "ret float %4"), ["  ret float f0xBF2AAAAA"])

    def test_short_decimal_is_the_nearest_float(self):
        """(double)0.1f"""
        self.assertEqual(self.fold(self.call(1, "double", "f64.f32", "float 1.000000e-01", "fpext", ""), "ret double %1"),
                         ["  ret double f0x3FB99999A0000000"])

    def test_too_large(self):
        self.assertEqual(self.fold(self.call(1, "float", "f32", "float f0x7F7FC99E, float 1.000000e+01", "fmul"), "ret float %1"),
                         ["  ret float f0x7FFFFFFF"])

        self.assertEqual(self.fold(self.call(1, "double", "f64", "double 1.000000e+300, double 1.000000e+10", "fmul"), "ret double %1"),
                         ["  ret double f0x7FF0000000000000"])

    def test_sum_with_a_very_small_number(self):
        """1.0f - 2^-81 is cut off to the next smaller float, 1.0f - 1e-30f is 1.0f: the C library's sqrtf depends on it."""
        for small, bits in (("3.944305e-31", "3F800000"), ("4.135903e-25", "3F7FFFFF"), ("1.000000e-30", "3F800000")):
            self.assertEqual(self.fold(self.call(1, "float", "f32", f"float 1.000000e+00, float {small}", "fsub"), "ret float %1"),
                             [f"  ret float f0x{bits}"])

    def test_other_operations_are_ordinary(self):
        self.assertEqual(self.fold(
            self.call(2, "float", "f32", "float %0, float 2.000000e+00", "fadd"), self.call(3, "double", "f64.f32", "float %2", "fpext", ""),
            self.call(4, "i32", "i32.f32", "float %2", "fptosi", ""), self.call(5, "float", "f32.i32", "i32 %4", "sitofp"),
            self.call(6, "i1", "f32", 'float %5, float %2, metadata !"olt"', "fcmp", "")),
            ["  %2 = fadd float %0, 2.000000e+00", "  %3 = fpext float %2 to double", "  %4 = fptosi float %2 to i32",
             "  %5 = sitofp i32 %4 to float", "  %6 = fcmp olt float %5, %2"])

    def test_integers_and_conditions(self):
        """(unsigned)(double)0 and 0.5 < 1.0 are constants; a number that does not fit is left to the processor."""
        self.assertEqual(self.fold(self.call(1, "double", "f64.i32", "i32 0", "sitofp"), self.call(2, "i32", "i32.f64", "double %1", "fptoui", ""),
                                   "ret i32 %2"), ["  ret i32 0"])
        self.assertEqual(self.fold(self.call(1, "i1", "f64", 'double 5.000000e-01, double 1.000000e+00, metadata !"olt"', "fcmp", ""),
                                   "ret i1 %1"), ["  ret i1 true"])
        self.assertEqual(self.fold(self.call(1, "i32", "i32.f32", "float 3.000000e+09", "fptosi", ""), "ret i32 %1"),
                         ["  %1 = fptosi float 3.000000e+09 to i32", "  ret i32 %1"])

    def test_unknown_operation_is_an_error(self):
        with self.assertRaises(ValueError):
            self.fold(self.call(1, "float", "f32", "float %0", "sin"))

    def test_marks_go(self):
        self.assertEqual(folding.plain_arithmetic("attributes #0 = { noinline strictfp nounwind }"), "attributes #0 = { noinline nounwind }")

    def test_the_whole_way(self):
        """The front end gives the numbers of the original for a table, a division and a double that becomes a float."""
        text = frontend_text("static const float t[] = {1.0f / 3.0f, 0.7, 0.1f};\nfloat f(int i) { return t[i] + 1.0f / 59.94f; }\n"
                             "float g(void) { return 0.1; }\n")
        self.assertIn("[float f0x3EAAAAAA, float f0x3F333333, float 1.000000e-01]", text)
        self.assertRegex(text, r"fadd float %\d+, f0x3C88AB85")
        self.assertIn("ret float f0x3DCCCCCC", text)
        self.assertNotIn("constrained", text)


def frontend_text(text, language="c"):
    """IR of a source without headers."""
    import pathlib
    import tempfile
    from gamebuild.sources import Source
    with tempfile.TemporaryDirectory() as folder:
        result, errors, _ = frontend.to_ir(Source(f"src/a/a.{language}", language, ()), text, (), pathlib.Path(folder))
    if result is None:
        raise AssertionError(errors)
    return re.sub(r"^;.*\n", "", result, flags=re.M)


class DestructorTest(unittest.TestCase):
    def test_the_table_of_the_class_is_written(self):
        """struct C : B has an empty destructor: the original writes C's table before it calls B's destructor."""
        text = frontend_text("struct B { virtual ~B(); };\nstruct C : B { virtual ~C(); };\nC::~C() {}\n", "cpp")
        body = text.split("@_ZN1CD2Ev(", 1)[1].split("\n}")[0]
        self.assertRegex(body, r"store ptr getelementptr .*@_ZTV1C[\s\S]*call void @_ZN1BD2Ev")


class PlacementNewTest(unittest.TestCase):
    POOL = ("extern \"C\" void *take(void *);\ntypedef __SIZE_TYPE__ size_t;\n"
            "inline void *operator new(size_t, void *pool) throw() { return take(pool); }\n"
            "struct R { int a; R(int n) : a(n) {} };\nR *make(void *pool) { return new (pool) R(3); }\n")

    def test_own_function_is_called(self):
        """clang skips a function with these parameters, whatever stands in it."""
        self.assertRegex(frontend_text(self.POOL, "cpp"), r"call .*ptr @take\(ptr %\d+\)")


if __name__ == "__main__":
    unittest.main()
