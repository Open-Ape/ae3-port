"""Results of asm statements that fill 64 bits although the source takes them for an int."""
import unittest

from gamebuild import ir, passes
from gamebuild.tests.test_passes import run
from gamebuild.wide import last_instruction

PACK = 'call i32 asm "ppach $0,$$0,$1", "=r,r"(i128 %0) #1'
TURN = 'call i32 asm "nor $0,$$0,$1", "=r,r"(i32 %4) #1'
FLAG = 'call i32 asm "sltiu $0,$1,1", "=r,r"(i32 %6) #1'


class WideTest(unittest.TestCase):
    def pieces(self, text):
        module, context = run(text)
        return module, {key: (a["template"], a["result"], a["operands"]) for key, a in context.asm.items()}

    def test_through_a_variable_into_the_next_statement(self):
        _, asm = self.pieces(f"""define i32 @func_00100000(i128 %0) {{
  %2 = alloca i32, align 4
  %3 = {PACK}
  store i32 %3, ptr %2, align 4
  %4 = load i32, ptr %2, align 4
  %5 = {TURN}
  store i32 %5, ptr %2, align 4
  %6 = load i32, ptr %2, align 4
  %7 = {FLAG}
  ret i32 %7
}}
""")
        self.assertEqual(sorted(asm.values()), [("nor $0,$$0,$1", "i64", ["i64"]), ("ppach $0,$$0,$1", "i64", ["i128"]),
                                                ("sltiu $0,$1,1", "i32", ["i64"])])

    def test_comparison_in_c(self):
        text, _ = self.pieces(f"""define i1 @func_00100000(i128 %0) {{
  %2 = alloca i32, align 4
  store i32 0, ptr %2, align 4
  %3 = {PACK}
  store i32 %3, ptr %2, align 4
  %4 = load i32, ptr %2, align 4
  %5 = xor i32 %4, -1
  %6 = icmp ne i32 %5, 0
  ret i1 %6
}}
""")
        for line in ("store i64 0, ptr %gb.whole.2, align 8", "%gb.whole.5 = xor i64 %gb.whole.4, -1", "%6 = icmp ne i64 %gb.whole.5, 0"):
            self.assertIn(line, text)

    def test_result_of_an_inline_function(self):
        text, _ = self.pieces(f"""define internal i32 @bits(i128 %0) {{
  %2 = {PACK}
  ret i32 %2
}}
define i1 @func_00100000(i128 %0) {{
  %2 = call i32 @bits(i128 %0)
  %3 = icmp eq i32 %2, 0
  ret i1 %3
}}
""")
        self.assertIn("ret i64 %gb.whole.2", text)
        self.assertIn("%3 = icmp eq i64 %gb.whole.2, 0", text)

    def test_input_that_shares_the_register_of_the_result(self):
        _, asm = self.pieces(f"""define i32 @func_00100000(i128 %0) {{
  %2 = {PACK}
  %3 = call i32 asm "nor $0,$$0,$0\\0A\\09sltiu $0,$0,1", "=r,0"(i32 %2) #1
  ret i32 %3
}}
""")
        self.assertEqual(sorted(a[1:] for a in asm.values()), [("i64", ["i128"]), ("i64", ["i64"])])

    def test_a_number_of_32_bits_stays(self):
        _, asm = self.pieces("""define i32 @func_00100000(i32 %0, i32 %1) {
  %3 = call i32 asm "pmaxw $0,$1,$2", "=r,r,r"(i32 %0, i32 %1) #1
  %4 = call i32 asm "nor $0,$$0,$1", "=r,r"(i32 %3) #1
  ret i32 %4
}
""")
        self.assertEqual({a[1] for a in asm.values()}, {"i32"})

    def test_last_instruction(self):
        self.assertEqual(last_instruction("ppach $0,$$0,$1\\0A\\09nor $0,$$0,$0\\0A\\09sltiu $0,$0,1"), "sltiu")
        self.assertEqual(last_instruction("pceqw $1,$2,$$0\\0A\\09 ppach ${0},$$0,$1"), "ppach")
        self.assertIsNone(last_instruction(""))


if __name__ == "__main__":
    unittest.main()
