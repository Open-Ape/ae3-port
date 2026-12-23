"""Pointers to member functions: the old compiler's form in constants, calls, conversions and comparisons."""
import unittest

from gamebuild import ir, members

CALL = """
define i32 @call(ptr %0, ptr %1) {
  %3 = load { i32, i32 }, ptr %1, align 4
  %4 = extractvalue { i32, i32 } %3, 1
  %5 = getelementptr inbounds i8, ptr %0, i32 %4
  %6 = extractvalue { i32, i32 } %3, 0
  %7 = and i32 %6, 1
  %8 = icmp ne i32 %7, 0
  br i1 %8, label %9, label %14

9:                                                ; preds = %2
  %10 = load ptr, ptr %5, align 4
  %11 = sub i32 %6, 1
  %12 = getelementptr i8, ptr %10, i32 %11, !nosanitize !2
  %13 = load ptr, ptr %12, align 4, !nosanitize !2
  br label %16

14:                                               ; preds = %2
  %15 = inttoptr i32 %6 to ptr
  br label %16

16:                                               ; preds = %14, %9
  %17 = phi ptr [ %13, %9 ], [ %15, %14 ]
  %18 = call i32 %17(ptr %5)
  ret i32 %18
}
"""


class Context:
    def __init__(self, source):
        self.source, self.notes = source, []

    def note(self, function, text):
        self.notes.append((function.name, text))


def run(text, source="a.cpp"):
    module, context = ir.parse(text), Context(source)
    members.member_pointers(module, context)
    return module, context.notes


class MemberPointerTest(unittest.TestCase):
    def body(self, *lines, source="a.cpp"):
        return run("define void @f(ptr %0) {\n" + "\n".join("  " + line for line in lines) + "\n  ret void\n}\n", source)[0].functions[0].body

    def test_constants(self):
        """Table entries 0 and 1 of a class, an ordinary function, a base class 8 bytes further on: as x040921 writes them."""
        module, _ = run("@t = global [4 x { i32, i32 }] [{ i32, i32 } { i32 1, i32 0 }, { i32, i32 } { i32 5, i32 8 }, "
                        "{ i32, i32 } { i32 ptrtoint (ptr @_ZN1X1nEv to i32), i32 8 }, { i32, i32 } zeroinitializer], align 4\n")
        self.assertEqual(module.globals[0].value, "[{ i32, i32 } { i32 0, i32 1 }, { i32, i32 } { i32 4, i32 17 }, "
                         "{ i32, i32 } { i32 ptrtoint (ptr @_ZN1X1nEv to i32), i32 16 }, { i32, i32 } zeroinitializer]")

    def test_call(self):
        module, notes = run(CALL)
        body = module.functions[0].body
        for line in ("  %gb.second.4 = extractvalue { i32, i32 } %3, 1", "  %4 = ashr i32 %gb.second.4, 1",
                     "  %5 = getelementptr inbounds i8, ptr %0, i32 %4", "  %7 = and i32 %gb.second.4, 1",
                     "  %11 = and i32 %6, -4", "  %15 = inttoptr i32 %6 to ptr"):
            self.assertIn(line, body)
        self.assertEqual(notes, [("call", "member pointer")])

    def test_to_a_base_class(self):
        body = self.body("%2 = load { i32, i32 }, ptr %0, align 4", "%3 = extractvalue { i32, i32 } %2, 1", "%4 = add nsw i32 %3, 8",
                         "%5 = insertvalue { i32, i32 } %2, i32 %4, 1", "store { i32, i32 } %5, ptr %0, align 4")
        self.assertIn("  %4 = add nsw i32 %3, 16", body)

    def test_comparison_stays(self):
        lines = ["%2 = load { i32, i32 }, ptr %0, align 4", "%3 = extractvalue { i32, i32 } %2, 0", "%4 = icmp ne i32 %3, 0"]
        self.assertEqual(self.body(*lines)[:3], ["  " + line for line in lines])

    def test_unknown_use_is_an_error(self):
        with self.assertRaises(ValueError):
            self.body("%2 = load { i32, i32 }, ptr %0, align 4", "%3 = extractvalue { i32, i32 } %2, 1", "%4 = mul i32 %3, 3")

    def test_other_pairs_stay(self):
        """Two results of an asm statement have the same type, and C has no such pointers."""
        asm = ['%2 = call { i32, i32 } asm sideeffect "syscall", "=r,=r"()', "%3 = extractvalue { i32, i32 } %2, 1", "%4 = mul i32 %3, 3"]
        self.assertEqual(self.body(*asm)[:3], ["  " + line for line in asm])
        text = ["store { i32, i32 } { i32 5, i32 0 }, ptr %0, align 4"]
        self.assertEqual(self.body(*text, source="a.c")[:1], ["  " + text[0]])


if __name__ == "__main__":
    unittest.main()
