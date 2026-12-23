"""One test per rule: a piece of the old source, and what clang gets to see."""
import unittest

from gamebuild import textrules


class LongTest(unittest.TestCase):
    def test_long_becomes_long_long(self):
        self.assertEqual(textrules.long_is_64_bits("unsigned long a; long int b;"), "unsigned long long a; long long int b;")

    def test_long_long_and_long_double_stay(self):
        text = "long long a; unsigned long  long b; long double c;"
        self.assertEqual(textrules.long_is_64_bits(text), text)

    def test_numbers(self):
        self.assertEqual(textrules.long_is_64_bits("long a = 1L + 0xFFUL + 2lu;"), "long long a = 1LL + 0xFFULL + 2ULL;")
        self.assertEqual(textrules.long_is_64_bits("a < 2147483648; b < 2147483647; c < 0x80000000"),
                         "a < 2147483648LL; b < 2147483647; c < 0x80000000")

    def test_floating_numbers_stay(self):
        text = "double a = 1.0L + 4.5e-324L + 3000000000.0;"
        self.assertEqual(textrules.long_is_64_bits(text), text)

    def test_texts_and_comments_stay(self):
        text = 'char *a = "a long way"; /* long */ // long'
        self.assertEqual(textrules.long_is_64_bits(text), text)

    def test_library_type(self):
        self.assertEqual(textrules.long_is_a_type_of_its_own("unsigned long a; long int b; long long c; long double d;"),
                         "unsigned _BitInt(64) a; _BitInt(64) b; long long c; long double d;")
        self.assertEqual(textrules.long_is_a_type_of_its_own("f(1L);\n#if A > 1L"), "f(((_BitInt(64))1LL));\n#if A > 1LL")


class RegisterTest(unittest.TestCase):
    def test_pin_in_a_function(self):
        self.assertEqual(textrules.register_pins('void f(void) { register int n asm("t7") = 1; }'),
                         "void f(void) { int n = 1; }")

    def test_pin_with_typeof(self):
        self.assertEqual(textrules.register_pins('void f(void) { register __typeof__(a[0]) b __asm__("$5"); }'),
                         "void f(void) { __typeof__(a[0]) b; }")

    def test_constant_register(self):
        self.assertEqual(textrules.register_pins('void f(void) { register v4sf z asm("vf0"); }'),
                         "void f(void) { v4sf z = {0.0f, 0.0f, 0.0f, 1.0f}; }")

    def test_gp_never_changes(self):
        self.assertEqual(textrules.register_pins('void f(void) { register void *gp __asm__("$28"); }'),
                         "void f(void) { void *gp = (void *)0x00734070; }")

    def test_outside_of_functions(self):
        self.assertEqual(textrules.register_pins('/* VU constant register */\nregister v4sf z asm("vf0");'),
                         "/* VU constant register */\nstatic const v4sf z = {0.0f, 0.0f, 0.0f, 1.0f};")
        self.assertEqual(textrules.register_pins('extern "C" {\nregister Vec n asm("vf3");\n}'),
                         'extern "C" {\nstatic Vec n;\n}')

    def test_in_a_macro(self):
        self.assertEqual(textrules.register_pins('#define A(x) \\\n    register int t asm("t1") = x;'),
                         "#define A(x) \\\n    int t = x;")

    def test_constraints(self):
        self.assertEqual(textrules.asm_constraints('asm("add.s %0,%1,%1" : "=f"(a) : "f"(b) : "$f1", "t0", "memory");'),
                         'asm("add.s %0,%1,%1" : "=f"(a) : "f"(b) : "cc", "cc", "memory");')
        self.assertEqual(textrules.asm_constraints('asm("" : "+j"(a), "=&j"(b), "=l"(c));'),
                         'asm("" : "+f"(a), "=&f"(b), "=e"(c));')

    def test_register_names_elsewhere_stay(self):
        text = 'UPLOAD(p, "t7"); /* asm( */ asm("mfc0 %0," "$12" : "=r"(a));'
        self.assertEqual(textrules.asm_constraints(text), text)


class RegisterViewTest(unittest.TestCase):
    def test_low_word_of_a_wide_value(self):
        self.assertEqual(textrules.register_views(
            'register s64 wide asm("t7") = a == 0;\n/* its low word */\nregister s32 flag asm("t7");\nreturn flag;'),
            "s64 wide = a == 0;\n/* its low word */\ns32 &flag = *(s32 *)&wide;\nreturn flag;")

    def test_one_statement_between(self):
        self.assertEqual(textrules.register_views('register s64 a asm("$15");\na = low == 0;\nregister s32 b asm("$15");'),
                         "s64 a;\na = low == 0;\ns32 &b = *(s32 *)&a;")

    def test_wide_view_of_a_word(self):
        self.assertEqual(textrules.register_views('register s32 left asm("t1");\nregister u64 all asm("t1");\nleft = 5;'),
                         "long long left;\nu64 &all = *(u64 *)&left;\nleft = 5;")

    def test_other_registers_stay(self):
        for text in ('register s64 a asm("t7") = 1; register s32 b asm("t6");', 'register s64 a asm("t7"); f(); g(); register s32 b asm("t7");',
                     'register v4si a asm("t7"); register f32 b asm("t7");'):
            self.assertEqual(textrules.register_views(text), text)


class OperatorTest(unittest.TestCase):
    def test_minimum_and_maximum(self):
        self.assertEqual(textrules.minimum_and_maximum("a = b <? c; d = e >? f;"),
                         "a = b <<__ee_mn<< c; d = e  <<__ee_mx<< f;")

    def test_with_assignment(self):
        self.assertEqual(textrules.minimum_and_maximum("a->b <?= c + 1;"), "a->b = a->b <<__ee_mn<< (c + 1);")

    def test_member_access_and_texts_stay(self):
        text = 'x = p->a > 1 ? p->b : 2; puts("<?");'
        self.assertEqual(textrules.minimum_and_maximum(text), text)

    def test_placement_new_with_a_body_of_its_own(self):
        self.assertEqual(textrules.placement_new("void *operator new(size_t, void *pool) throw() { return take(pool); }"),
                         "void *operator new(size_t, const void *pool__) throw() { void *pool = (void *)pool__; return take(pool); }")
        for text in ("inline void *operator new(size_t, void *p) { return p; }", "void *operator new(size_t n, void *at)\n{\n    return at;\n}",
                     "void *operator new(size_t, void *p, int) { return p; }", "void *operator new(size_t, void *);"):
            self.assertEqual(textrules.placement_new(text), text)

    def test_reference_casts(self):
        for old, new in {"*this = (const NameArg &)n;": "*this = *(const NameArg *)&n;", "f((const Pair<int, A> &) *p, (Name const&)q->name)":
                         "f(*(const Pair<int, A> *) &*p, *(Name const*)&q->name)", "return (const struct A &)(a[1]);": "return *(const struct A *)&(a[1]);",
                         "(const u128 volatile &)x": "*(const u128 volatile *)&x"}.items():
            self.assertEqual(textrules.reference_casts(old), new)
        for text in ("void f(const Name &);", "void f (const Name &) const;", "A(const A &) : b(1) {}", "bool operator()(const Key &) const {", "void (*g)(const A &);",
                     "h((Name &)x)", "// (const A &)x", "Name (const A &) throw();"):
            self.assertEqual(textrules.reference_casts(text), text)

    def test_open_bases(self):
        text = "struct A { int a; bool b; };\nstruct B : A { bool c; };\nclass C : public N::D<A>, virtual E {};\nclass E\n{ int x; };\n"
        self.assertEqual(textrules.open_bases(text), text.replace("struct A {", "struct A : public __ee_open<struct A> {")
                         .replace("class E\n{", "class E : public __ee_open<struct E>\n{"))
        for text in ("struct A { int a; };", "struct A { A() : b(1) {} };", "template<class T> struct A { T a; }; struct B : A<int> { int b; };"):
            self.assertEqual(textrules.open_bases(text), text)

    def test_empty_destructors(self):
        for old, new in {"C::~C() {}": "C::~C() {;}", "virtual ~B() throw() { }": "virtual ~B() throw() {; }",
                         "A::~A()\n{\n    /* nothing */\n}": "A::~A()\n{;\n    /* nothing */\n}",
                         "~D() { f(); }": "~D() { f(); }", "~E();": "~E();", "// ~F() {}": "// ~F() {}"}.items():
            self.assertEqual(textrules.empty_destructors(old), new)

    def test_extern_templates(self):
        self.assertEqual(textrules.extern_templates("extern template\n void f(int);\nint a;"), "\n\nint a;")

    def test_word_mode(self):
        self.assertEqual(textrules.word_mode("typedef int w __attribute__((mode(word))); int word;"),
                         "typedef int w __attribute__((__mode__(__DI__))); int word;")

    def test_arguments_in_slots(self):
        line = "#define va_start(ap, last) (ap = ((va_list)__builtin_next_arg(last) - (__builtin_args_info(2) < 8 ? 8 : 0)))"
        self.assertEqual(textrules.arguments_in_slots(line), "#define va_start(ap, last) EE_VA_START_SLOTS(ap, last)")


class TiedOperandTest(unittest.TestCase):
    def test_note_and_letter(self):
        self.assertEqual(textrules.tied_operands('asm("sll %0,%1,0" : "=r"(f) : "0"(v));'),
                         'asm("sll %0,%1,0"  "#tie 0=0": "=r"(f) : "r"(v));')

    def test_vector_output(self):
        self.assertEqual(textrules.tied_operands('asm volatile("a" "b" : "=f"(f), "=r"(g) : "m"(p), "0"(v) : "cc");'),
                         'asm volatile("a" "b"  "#tie 1=0": "=f"(f), "=r"(g) : "m"(p), "f"(v) : "cc");')

    def test_others_stay(self):
        text = 'asm("" : "=r"(f) : "r"(v)); asm("nop"); extern int a asm("b");'
        self.assertEqual(textrules.tied_operands(text), text)


class ApplyTest(unittest.TestCase):
    def test_names_of_the_rules(self):
        text, used = textrules.apply('void f(void) { register long n asm("t7"); }', "c")
        self.assertEqual((text, used), ("void f(void) { long long n; }", ["long_is_64_bits", "register_pins"]))

    def test_lines_keep_their_numbers(self):
        text = 'extern template void f<\n long>(long);\nregister unsigned\nlong n asm("t7");\n'
        for library in (False, True):
            self.assertEqual(textrules.apply(text, "cpp", library)[0].count("\n"), text.count("\n"))


if __name__ == "__main__":
    unittest.main()
