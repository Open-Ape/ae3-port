"""The order of work in assignments: order.py. The IR is what clang writes for the C text above it."""
import re
import unittest

from gamebuild import ir, order, passes

CALL = "  %1 = call i32 @g()\n"


class Program:
    """No function has a PS2 address."""

    def address(self, name, source):
        return None


def arranged(lines, more=""):
    """The body of a function after the pass."""
    module = ir.parse(f"%struct.S = type {{ i32, i32 }}\ndefine void @f() {{\n{lines}  ret void\n}}\n{more}")
    context = passes.Context("a.c", Program(), False)
    order.old_order(module, context)
    return "\n".join(module.functions[0].body[:-1]) + "\n"


class OrderTest(unittest.TestCase):
    def test_member(self):
        """D->b = g();"""
        self.assertEqual(arranged(CALL + "  %2 = load ptr, ptr @D, align 4\n  %3 = getelementptr inbounds nuw %struct.S, ptr %2, i32 0, i32 1\n"
                                         "  store i32 %1, ptr %3, align 4\n"),
                         "  %gb.moved.2 = load ptr, ptr @D, align 4\n"
                         "  %gb.moved.3 = getelementptr inbounds nuw %struct.S, ptr %gb.moved.2, i32 0, i32 1\n"
                         "  %gb.moved.1 = call i32 @g()\n  store i32 %gb.moved.1, ptr %gb.moved.3, align 4\n")

    def test_element(self):
        """array[h()] = g(3);  The argument of g belongs to the right side."""
        text = arranged("  %1 = load i32, ptr @a, align 4\n  %2 = call i32 @g(i32 %1)\n  %3 = call i32 @h()\n"
                        "  %4 = getelementptr inbounds [10 x i32], ptr @array, i32 0, i32 %3\n  store i32 %2, ptr %4, align 4\n")
        self.assertLess(text.index("@h()"), text.index("load i32"))

    def test_only_a_call(self):
        """*h() = g();  and  *h() = g() + 1;"""
        place = "  %3 = call ptr @h()\n"
        same = CALL + place + "  store i32 %1, ptr %3, align 4\n"
        self.assertEqual(arranged(same), same)
        text = arranged(CALL + "  %2 = add nsw i32 %1, 1\n" + place + "  store i32 %2, ptr %3, align 4\n")
        self.assertLess(text.index("@h()"), text.index("@g()"))

    def test_structure(self):
        """h()->n = name();"""
        text = arranged("  %1 = alloca %struct.S, align 4\n  call void @name(ptr sret(%struct.S) align 4 %1)\n  %2 = call ptr @h()\n"
                        "  %3 = getelementptr inbounds nuw %struct.S, ptr %2, i32 0, i32 1\n"
                        "  call void @llvm.memcpy.p0.p0.i32(ptr align 4 %3, ptr align 4 %1, i32 8, i1 false)\n")
        self.assertLess(text.index("@h()"), text.index("@name("))
        self.assertLess(text.index("alloca"), text.index("@h()"))

    def test_operators(self):
        """h()->a += g();  and  *h() = make();  with an operator= of the class"""
        text = arranged(CALL + "  %2 = call ptr @h()\n  %3 = getelementptr inbounds nuw %struct.S, ptr %2, i32 0, i32 0\n"
                               "  %4 = load i32, ptr %3, align 4\n  %5 = add nsw i32 %4, %1\n  store i32 %5, ptr %3, align 4\n")
        self.assertLess(text.index("@h()"), text.index("@g()"))
        self.assertLess(text.index("@g()"), text.index("= load"))  # the old value is read after the call
        text = arranged("  %1 = alloca %struct.S, align 4\n  call void @make(ptr sret(%struct.S) align 4 %1)\n  %2 = call ptr @h()\n"
                        "  %3 = call ptr @_ZN1CaSERKS_(ptr %2, ptr %1)\n")
        self.assertLess(text.index("@h()"), text.index("@make("))

    def test_new(self):
        """*h() = new T;"""
        text = arranged("  %1 = call ptr @_Znwj(i32 8)\n  call void @_ZN1TC1Ev(ptr %1)\n  %2 = call ptr @h()\n  store ptr %1, ptr %2, align 4\n")
        self.assertLess(text.index("@h()"), text.index("@_Znwj"))

    def test_place_with_a_structure(self):
        """h(name())->b = g();  and  *h(T(1)) = new T(g());  What h gets has to be made before h is called."""
        text = arranged("  %1 = alloca %struct.S, align 4\n" + CALL.replace("%1", "%2") +
                        "  call void @name(ptr sret(%struct.S) align 4 %1)\n  %3 = call ptr @h(ptr %1)\n"
                        "  %4 = getelementptr inbounds nuw %struct.S, ptr %3, i32 0, i32 1\n  store i32 %2, ptr %4, align 4\n")
        self.assertEqual(re.findall(r"@(\w+)", text), ["name", "h", "g"])
        text = arranged("  %1 = alloca %struct.S, align 4\n  %2 = call ptr @_Znwj(i32 8)\n  %3 = call i32 @g()\n"
                        "  call void @_ZN1TC1Ei(ptr %2, i32 %3)\n  call void @_ZN1TC1Ei(ptr %1, i32 1)\n  %4 = call ptr @h(ptr %1)\n"
                        "  store ptr %2, ptr %4, align 4\n")
        self.assertEqual(re.findall(r"@(\w+)", text), ["_ZN1TC1Ei", "h", "_Znwj", "g", "_ZN1TC1Ei"])

    def test_this(self):
        """x = 1; this->a = g(this->b);  `this` was loaded at the start of the function, and nothing may move across the 1."""
        text = arranged("  %1 = load ptr, ptr %9, align 4\n  store i32 1, ptr @x, align 4\n"
                        "  %2 = getelementptr inbounds nuw %struct.S, ptr %1, i32 0, i32 1\n  %3 = load i32, ptr %2, align 4\n"
                        "  %4 = call i32 @g(i32 %3)\n  %5 = load ptr, ptr @D, align 4\n"
                        "  %6 = getelementptr inbounds nuw %struct.S, ptr %5, i32 0, i32 0\n  store i32 %4, ptr %6, align 4\n")
        self.assertLess(text.index("store i32 1"), text.index("ptr @D"))
        self.assertLess(text.index("ptr @D"), text.index("@g("))

    def test_arguments(self):
        """f(g(), small(1), h(), small(2)): the two inline functions first, the last of them before the other."""
        small = "define internal i32 @small(i32 %0) {\n  ret i32 %0\n}\n"
        text = arranged("  %1 = call i32 @g()\n  %2 = call i32 @small(i32 1)\n  %3 = call i32 @h()\n  %4 = call i32 @small(i32 2)\n"
                        "  call void @e(i32 %1, i32 %2, i32 %3, i32 %4)\n", small)
        self.assertEqual([text.index(x) for x in ("small(i32 2)", "small(i32 1)", "@g()", "@h()", "@e(")],
                         sorted(text.index(x) for x in ("small(i32 2)", "small(i32 1)", "@g()", "@h()", "@e(")))
        self.assertIn("@e(i32 %gb.moved.1, i32 %gb.moved.2, i32 %gb.moved.3, i32 %gb.moved.4)", text)

    def test_new_among_the_arguments(self):
        """f(g(), new T);  with an operator new of the class. The constructor belongs to the same argument."""
        text = arranged("  %1 = call i32 @g()\n  %2 = call ptr @_ZN1TnwEj(i32 8)\n  call void @_ZN1TC1Ev(ptr %2)\n  call void @e(i32 %1, ptr %2)\n",
                        "define internal ptr @_ZN1TnwEj(i32 %0) {\n  ret ptr null\n}\n")
        places = [text.index(x) for x in ("nwEj(", "C1Ev(", "@g()", "@e(")]
        self.assertEqual(places, sorted(places))

    def test_place_before_all_arguments(self):
        """D->a = e(g(), name(3));  First the place, then name, then g."""
        text = arranged("  %1 = alloca %struct.S, align 4\n  %2 = call i32 @g()\n  call void @name(ptr sret(%struct.S) align 4 %1, i32 3)\n"
                        "  %3 = call i32 @e(i32 %2, ptr %1)\n  %4 = load ptr, ptr @D, align 4\n"
                        "  %5 = getelementptr %struct.S, ptr %4, i32 0, i32 0\n  store i32 %3, ptr %5, align 4\n",
                        "define internal void @name(ptr sret(%struct.S) %0, i32 %1) {\n  ret void\n}\n")
        places = [text.index(x) for x in ("ptr @D", "@name(", "@g()", "@e(")]
        self.assertEqual(places, sorted(places))

    def test_value_from_another_block(self):
        """f(a ? b : c, small(1), g()):  The phi has to stay at the top of its block."""
        small = "define internal i32 @small(i32 %0) {\n  ret i32 %0\n}\n"
        text = arranged("  br label %1\n1:\n  %2 = phi i32 [ 1, %0 ]\n  %3 = call i32 @g()\n  %4 = call i32 @small(i32 1)\n"
                        "  call void @e(i32 %2, i32 %3, i32 %4)\n", small)
        self.assertIn("1:\n  %2 = phi i32 [ 1, %0 ]\n  %gb.moved.4 = call i32 @small", text)

    def test_nested_arguments(self):
        """e(g(), k(h(), small(1))): k comes first because of small, but its own arguments stay as they are."""
        small = "define internal i32 @small(i32 %0) {\n  ret i32 %0\n}\n"
        text = arranged("  %1 = call i32 @g()\n  %2 = call i32 @h()\n  %3 = call i32 @small(i32 1)\n  %4 = call i32 @k(i32 %2, i32 %3)\n"
                        "  call void @e(i32 %1, i32 %4)\n", small)
        places = [text.index(x) for x in ("@h()", "@small(", "@k(", "@g()", "@e(")]
        self.assertEqual(places, sorted(places))

    def test_no_change_while_an_object_is_alive(self):
        """T t; f(g(), small(1));  Here the old compiler cannot make a jump of the call, because t is destroyed after it."""
        small = "define internal i32 @small(i32 %0) {\n  ret i32 %0\n}\n"
        text = "  %1 = alloca %struct.S, align 4\n  call void @_ZN1TC1Ev(ptr %1)\n  %2 = call i32 @g()\n  %3 = call i32 @small(i32 1)\n" \
               "  call void @e(i32 %2, i32 %3)\n  call void @_ZN1TD1Ev(ptr %1)\n"
        self.assertEqual(arranged(text, small), text)
        shorter = "".join(line + "\n" for line in text.split("\n") if line and "TC1Ev" not in line)  # a temporary object is no reason
        self.assertNotEqual(arranged(shorter, small), shorter)

    def test_variable_among_the_arguments(self):
        """T t(1); f(&t, small(2)); use(&t);  The constructor of t belongs to another statement."""
        small = "define internal i32 @small(i32 %0) {\n  ret i32 %0\n}\n"
        text = "  %1 = alloca %struct.S, align 4\n  call void @_ZN1TC1Ei(ptr %1, i32 1)\n  %2 = call i32 @small(i32 2)\n" \
               "  call void @e(ptr %1, i32 %2)\n  call void @use(ptr %1)\n"
        self.assertEqual(arranged(text, small), text)

    def test_argument_in_memory(self):
        """f(g(), name(3)) with an inline function that returns a structure"""
        small = "define internal void @name(ptr sret(%struct.S) %0, i32 %1) {\n  ret void\n}\n"
        text = arranged("  %1 = alloca %struct.S, align 4\n  %2 = call i32 @g()\n  call void @name(ptr sret(%struct.S) align 4 %1, i32 3)\n"
                        "  call void @e(i32 %2, ptr %1)\n", small)
        self.assertLess(text.index("@name("), text.index("@g()"))

    def test_other_statements_stay(self):
        """S s; x = g(); f(&s, small(x));  s was made ready long before the call, and x = g() is no part of its arguments."""
        same = ("  %1 = alloca %struct.S, align 4\n  call void @llvm.memset.p0.i32(ptr align 4 %1, i8 0, i32 8, i1 false)\n"
                "  %2 = call i32 @g()\n  store i32 %2, ptr @x, align 4\n  %3 = load i32, ptr @x, align 4\n"
                "  %4 = call i32 @small(i32 %3)\n  call void @use(ptr %1, i32 %4)\n")
        self.assertEqual(arranged(same, "define linkonce_odr i32 @small(i32 %0) {\n  ret i32 %0\n}\n"), same)
        # int n = g(); f(n, small(1));  n is used once, but it is a variable, and its statement comes first.
        same = ("  %1 = alloca i32, align 4\n  %2 = call i32 @g()\n  store i32 %2, ptr %1, align 4\n  %3 = load i32, ptr %1, align 4\n"
                "  %4 = call i32 @small(i32 1)\n  call void @use(i32 %3, i32 %4)\n")
        text = arranged(same, "define linkonce_odr i32 @small(i32 %0) {\n  ret i32 %0\n}\n")
        self.assertLess(text.index("store"), text.index("@small("))
        # s = name(); fill(&s); h()->n = s;  What fills s first is no part of the assignment.
        same = ("  %1 = alloca %struct.S, align 4\n  call void @name(ptr sret(%struct.S) align 4 %1)\n  call void @fill(ptr %1)\n"
                "  %2 = call ptr @h()\n  call void @llvm.memcpy.p0.p0.i32(ptr align 4 %2, ptr align 4 %1, i32 8, i1 false)\n")
        self.assertEqual(arranged(same), same)

    def test_check(self):
        """A structure that is used before it is filled is a mistake of the pass."""
        fill, use = "  call void @name(ptr sret(%struct.S) align 4 %1)", "  %2 = call i32 @h(ptr %1)"
        room = "  %1 = alloca %struct.S, align 4"
        order.check([room, use, "  %3 = call i32 @g()"], [room, "  %3 = call i32 @g()", use])
        with self.assertRaises(ValueError):
            order.check([room, fill, use], [room, use, fill])

    def test_left_alone(self):
        """x = g(); D->b = x;  D->b = x;  and a place that needs the result of the call"""
        for text in (CALL + "  store i32 %1, ptr %9, align 4\n  %2 = load i32, ptr %9, align 4\n  %3 = load ptr, ptr @D, align 4\n"
                     "  %4 = getelementptr inbounds nuw %struct.S, ptr %3, i32 0, i32 1\n  store i32 %2, ptr %4, align 4\n",
                     CALL + "  %2 = load ptr, ptr @D, align 4\n  %3 = getelementptr inbounds [9 x i32], ptr %2, i32 0, i32 %1\n"
                     "  store i32 %1, ptr %3, align 4\n"):
            self.assertEqual(arranged(text), text)


if __name__ == "__main__":
    unittest.main()
