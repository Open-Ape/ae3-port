"""Reading and writing IR text."""
import unittest

from gamebuild import ir

MODULE = '''source_filename = "a.cpp"
target triple = "x86_64-pc-linux-gnux32"
%struct.A = type { ptr, [2 x i32] }
$_ZN1AC2Ev = comdat any
@.str = private unnamed_addr constant [10 x i8] c"a@b, (c)\\0A\\00", align 1
@D_00630000 = external global [4 x i32], align 4
@table = internal constant [2 x ptr] [ptr @f, ptr @D_00630000], align 4
@"D_00630000+0x20" = external constant %struct.A, align 4
@g = dso_local alias void (ptr), ptr @f
define dso_local signext i8 @f(ptr noundef nonnull align 4 dereferenceable(8) %0, <4 x float> noundef %1) #0 comdat align 2 {
  %3 = alloca ptr, align 4
  ret i8 0
}
declare i32 @printf(ptr noundef, ...) #1
attributes #0 = { noinline nounwind }
!0 = !{i32 1, !"wchar_size", i32 4}
'''


class ModuleTest(unittest.TestCase):
    def test_parse_and_print_are_inverse(self):
        self.assertEqual(str(ir.parse(MODULE)), MODULE)

    def test_function(self):
        function = ir.parse(MODULE).functions[0]
        self.assertEqual((function.name, function.prefix, function.result), ("f", "dso_local signext", "i8"))
        self.assertEqual(function.type, "i8 (ptr, <4 x float>)")
        self.assertEqual([p.value for p in function.parameters], ["%0", "%1"])
        self.assertEqual(function.parameters[0].attributes, "noundef nonnull align 4 dereferenceable(8)")

    def test_declaration(self):
        function = ir.parse(MODULE).functions[1]
        self.assertIsNone(function.body)
        self.assertEqual(function.type, "i32 (ptr, ...)")

    def test_variables(self):
        text, data, table, offset = ir.parse(MODULE).globals
        self.assertEqual((text.type, text.value), ("[10 x i8]", 'c"a@b, (c)\\0A\\00"'))
        self.assertIsNone(data.value)
        self.assertEqual(table.value, "[ptr @f, ptr @D_00630000]")
        self.assertEqual(offset.name, "D_00630000+0x20")


class CallTest(unittest.TestCase):
    def check(self, line, **parts):
        call = ir.Call.parse(line)
        self.assertEqual(str(call), line)
        for name, value in parts.items():
            self.assertEqual(getattr(call, name), value)
        return call

    def test_plain(self):
        call = self.check("  %5 = call signext i8 @f(ptr noundef %1, i8 noundef zeroext 4) #4, !srcloc !5",
                          result="%5", words="signext", type="i8", callee="@f", suffix=" #4, !srcloc !5")
        self.assertEqual((call.arguments[1].type, call.arguments[1].attributes, call.arguments[1].value),
                         ("i8", "noundef zeroext", "4"))

    def test_variadic(self):
        self.check("  call i32 (ptr, ...) @printf(ptr noundef @.str, double noundef 1.000000e+00)", signature="(ptr, ...)")

    def test_pointer_and_constant(self):
        self.check("  %7 = call ptr %6(ptr noundef %1)", callee="%6")
        self.check("  call void inttoptr (i32 1024 to ptr)(i32 1)", callee="inttoptr (i32 1024 to ptr)")

    def test_structure_by_value(self):
        call = self.check("  call void @f(ptr dead_on_unwind writable sret(%struct.A) align 4 %1, "
                          "ptr noundef byval(%struct.A) align 16 %2)")
        self.assertEqual(call.arguments[0].value, "%1")

    def test_asm(self):
        call = self.check('  %3 = call { i128, i32 } asm sideeffect "lq $0,($2)\\0A\\09nop", "=r,=r,r,~{memory}"(ptr %1) #2')
        self.assertTrue(call.callee.startswith("asm sideeffect"))
        self.assertEqual(ir.ASM.match(call.callee)[3], "=r,=r,r,~{memory}")

    def test_no_call(self):
        self.assertIsNone(ir.Call.parse("  %3 = load i32, ptr @call, align 4"))


class NameTest(unittest.TestCase):
    def test_rename_skips_texts(self):
        text = 'call void asm "@a", "r"(ptr @a, ptr @"a b", ptr @c)'
        self.assertEqual(ir.rename(text, lambda name: "@X" if name in ("a", "a b") else None),
                         'call void asm "@a", "r"(ptr @X, ptr @X, ptr @c)')

    def test_label_name(self):
        self.assertEqual(ir.unquote('@"\\01func_00100000"'), "func_00100000")
        self.assertEqual(ir.quote("D_1+0x20"), '"D_1+0x20"')


if __name__ == "__main__":
    unittest.main()
