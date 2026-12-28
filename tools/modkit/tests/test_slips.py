"""What build says about the commonest slips in C and C++: one sentence for each, with the line and a way out."""
import re
import shutil
import unittest
from unittest import mock

from modkit import building

from .made_up import CLANG, Case

A_TYPE = "Whole numbers are s32 (or s8, s16, s64, and without a sign u8, u16, u32, u64), numbers with a fraction f32, and a text is const char *."
IN_BYTES = ("A void * is only an address: the compiler does not know what lies there. Say it yourself, with the distance in bytes: "
            "*(f32 *)((u8 *)player + 0x10) is an f32 that begins 16 bytes further on. Or take a header file of the game that describes it, if there is one.")
NO_RETURN = "gives something back, and here it can end without a return. Whoever has called it goes on with a random number then."
IN_A_LOG = "%d is for a whole number, %f for one with a fraction, and %s for a text."
FOR_PRINTF = ("A mod has no window in which printf could write. "
              'ae3_log writes into the log, and numbers go into it as with printf: ae3_log("%d chips", chips);')
LATER, JUMP = "AE3_WRAP(s64, later, (s64 time)) { %s }", "AE3_WRAP(void, Player_jump, (void *player, f32 power))\n{\n    %s\n    AE3_NEXT(Player_jump)(player, power);\n}"


def step(*lines):
    """The first one of them is line 3 of the file."""
    return "AE3_ON(step, (void)) {\n" + "".join(f"    {line}\n" for line in lines) + "}"


@unittest.skipUnless(CLANG, "clang is not installed")
class Slips(Case):
    def one_sentence_for_each(self, slips, kinds=("c", "cpp"), stops=True, marks=False, head=""):
        """Builds one mod with a file for each of them. slips: (source, line, what is said about it). marks: with the line of the source that the compiler shows."""
        files = {f"source/{kind}{number}.{kind}": head + '#include "ae3_mod.h"\n' + slip[0] for number, slip in enumerate(slips) for kind in kinds}
        folder = self.make_mod("slips", files, discs=["us"])
        with mock.patch.object(building.agree, "together", return_value=[]):  # nearly all of them take the same moment, and one mod cannot do that
            printed, code = self.run_kit("build", "slips")
        shutil.rmtree(folder)
        said = {}
        for one in re.split(r"\n(?=source/)", printed.rpartition("\n")[0]):
            one = one if marks else re.sub(r"(?m)^ +\d* \| .*$", "", one)
            said.setdefault(re.split("[,:]", one)[0], []).append(" ".join(one.split()))
        for number, (source, line, sentence) in enumerate(slips):
            for kind in kinds:
                path = f"source/{kind}{number}.{kind}"
                with self.subTest(source, path=path):
                    self.assertEqual(said.get(path), [f"{path}, line {line}: {sentence}"])
        end = f"slips is not built: {len(files)} mistakes." if stops else "slips is built for the American version: code/"
        self.assertEqual((printed.split("\n")[-1][:len(end)], code), (end, 1 if stops else 0))

    def test_slips(self):
        """What everybody does at some time. The compiler has up to four sentences for each of them, and none that helps. In C++ it has others than in C."""
        hello = 'ae3_log("hello")'
        for source, expected in (
                (f"AE3_ON(step, (void) {{ {hello}; }}", '''
source/{}, line 2: The bracket behind AE3_ON is never closed. It looks like this: AE3_ON(step, (void)) {{ ... }}'''),
                (f"AE3_ON(step (void)) {{ {hello}; }}", '''
source/{}, line 2: The bracket behind AE3_ON has fewer parts than it needs. Is there a comma behind each of them? It looks like this: AE3_ON(step, (void)) {{ ... }}'''),
                ("AE3_ON(step, void, void) { }", '''
source/{}, line 2: The bracket behind AE3_ON has more parts than it needs. Is there a comma behind each of them? It looks like this: AE3_ON(step, (void)) {{ ... }}'''),
                ("AE3_WRAP(later, (s64 time)) { return AE3_NEXT(later)(time); }", '''
source/{}, line 2: The bracket behind AE3_WRAP has fewer parts than it needs. Is there a comma behind each of them?
    It looks like this: AE3_WRAP(s64, later, (s64 time)) {{ ... }}'''),
                ("AE3_REPLACE(sooner, (s64 time)) { return 0; }", '''
source/{}, line 2: The bracket behind AE3_REPLACE has fewer parts than it needs. Is there a comma behind each of them?
    It looks like this: AE3_REPLACE(void, the_function, (void *player, s32 count)) {{ ... }}'''),
                (f"AE3_ON(step, (void));\n\n{{ {hello}; }}", '''
source/{}, line 2: The ; at the end of this line does not belong there. What a function does stands in {{ }} right behind its head.'''),
                ("AE3_ON(step, (void)) { ae3_log(\u201chello\u201d); }", '''
source/{}, line 2: These are the quotation marks of a text, and a program needs the straight ones. They look like this: ae3_log("hello");'''),
                (f"{hello};", '''
source/{}, line 2: This stands outside of every function, so nothing would ever do it. Put it into one: AE3_ON(start, (void)) {{ ae3_log("hello"); }}'''),
                ("extern s32 chips;\nchips = 5; // from now on", '''
source/{}, line 3: This stands outside of every function, so nothing would ever do it. Put it into one: AE3_ON(start, (void)) {{ chips = 5; // from now on }}'''),
                (f"AE3_ON(step, (void)) {{ }}\nAE3_ON(step, (void)) {{ {hello}; }}", '''
source/{}, line 3: AE3_ON(step, ...) stands twice in this file: line 2 as well. Do both things in one function.'''),
                ('AE3_ON(step, (void)) { printf("hello"); }', '''
source/{}, line 2: A mod has no window in which printf could write.
    ae3_log writes into the log, and numbers go into it as with printf: ae3_log("%d chips", chips);''')):
            for name in ("main.c", "main.cpp"):
                with self.subTest(source, name=name):
                    self.assertEqual(self.says(source, expected.format(name), name), "trial is not built: 1 mistake.")

    def test_slips_of_a_beginner(self):
        """One sentence for each of them, in C and in C++, and not a word about what only follows from it."""
        wrap, next_, a_variable = "AE3_WRAP(s64, later, (s64 time)) ", "{ return AE3_NEXT(later)(time); }", "Neither this file nor the game has it. The command find looks names up."
        slips = [
            ('AE3_ON(step, (void)) {\n    if (ae3_field() > 60) {\n        ae3_log("a");\n}\n\nAE3_ON(start, (void)) {\n    ae3_log("b");\n}\nstatic s32 last(void) { return 1; }', 2,
             "The { of this line is still open at the end of the file, so a } is missing. Look for it in what begins here."),
            ('AE3_ON(step, (void)) {\n    ae3_log("hello);\n}\nAE3_ON(start, (void)) {\n    ae3_log("b");\n}', 3,
             'A quotation mark is missing: a text in this line has no end. ae3_log("hello);'),
            ("AE3_ON(step, (void)) { ae3_log('hello'); }", 2, 'A text needs quotation marks of this kind: ". This one is only for a single letter: \'. They look like this: ae3_log("hello");'),
            ("AE3_ON(step, (void)) { ae3_log(ae3_field()); }", 2,
             'ae3_log needs a text first. It stands between quotation marks, and numbers go into it as with printf: ae3_log("%d chips", chips);'),
            ('AE3_ON(step, (void)) { ae3_log("%d", ae3_setting(times)); }', 2, 'There is no "times". If it is not a variable, it needs quotation marks: ae3_setting("times")'),
            ('ae3_on(step, (void)) { ae3_log("a"); }', 2, 'There is no "ae3_on". Did you mean "AE3_ON"?'),
            (wrap.replace("WRAP", "WARP") + next_, 2, 'There is no "AE3_WARP". Did you mean "AE3_WRAP"?'),
            (wrap + next_.replace("AE3_", "A3"), 2, 'There is no "A3NEXT". Did you mean "AE3_NEXT"?'),
            (wrap + next_.replace("later", ""), 2, "The bracket behind AE3_NEXT is empty. The name of the function belongs into it: AE3_NEXT(the_function)(...)"),
            (wrap + "{ return AE3_NEXT; }", 2, "A bracket has to follow behind AE3_NEXT. It looks like this: AE3_NEXT(later)(...)"),
            (wrap.replace("s64 time", "s64 time s32 more") + next_, 2, "The compiler cannot read what stands in the bracket of AE3_WRAP. "
             "2 | AE3_WRAP(s64, later, (s64 time s32 more)) { return AE3_NEXT(later)(time); } | ^ It looks like this: AE3_WRAP(s64, later, (s64 time)) { ... }"),
            ('AE3_ON(area, (string name)) { ae3_log("%s", name); }', 2, 'Nobody has told this file what "string" is. It looks like this: AE3_ON(area, (const char *name)) { ... }'),
            ('AE3_ON(step, (void))\n    ae3_log("a");\n    ae3_log("b");\n}', 3, 'Here a { is missing. What a function does stands in { } right behind its head. 3 | ae3_log("a"); | ^'),
            ('AE3_ON(step, (void)) {\n    if (ae3_field() > 60) {\n        ae3_log("a");\n    }}\n    ae3_log("b");\n}\nAE3_ON(start, (void)) { }', 6,
             "This stands outside of every function, so nothing would ever do it. This file has more } than {. One of them above this line is too many, or a { is missing there."),
            ('AE3_ON(step, (void)) {\n    ae3_log("a");\n}}\nAE3_ON(start, (void)) { }', 4, "This } is one too many, or a { above it is missing. 4 | }} | ^"),
            ("AE3_ON(step, (void)) { helper(1); helper(2); }\n\n/* helps */\nstatic s32 helper(s32 count)\n{\n    return count;\n}", 2,
             "helper stands only further down, in line 5, and the compiler reads from above. Put it above, or write above: static s32 helper(s32 count);"),
            ('#define TIMES 5;\nAE3_ON(step, (void)) { ae3_log("%d", TIMES); }', 2, "The ; at the end of this line goes wherever TIMES stands, also into line 3. Leave it out."),
            ("define TIMES 5\nAE3_ON(step, (void)) { }", 2, "The # in front of define is missing. Write #define TIMES 5"),
            ("# from here on\nAE3_ON(step, (void)) { }", 2, "The compiler does not know what #from is. If it is a comment: in C that begins with //."),
            ("-- it's a comment\nAE3_ON(step, (void)) { }", 2, "A comment begins with // in C. Write // it's a comment"),
            ('AE3_ON(step, (void)) {\n    for (i = 0; i < 4; i++)\n        ae3_log("%d", i);\n}', 3,
             f'There is no "i". {a_variable} If it is to be a variable of your own, write above: s32 i; for a whole number, or f32 i; for one with a fraction.'),
            ('AE3_ON(step, (void)) { somethingElse(1); }', 2, f'There is no "somethingElse". {a_variable}'),
            ("strange name;\nAE3_ON(step, (void)) { }", 2, 'Nobody has told this file what "strange" is. ' + A_TYPE),
            ("Static s32 count;\nAE3_ON(step, (void)) { count++; }", 2, 'There is no "Static". Did you mean "static"?'),
            ("s32 Count;\nAE3_ON(step, (void)) { count++; }", 3, 'There is no "count". Did you mean "Count"?')]
        self.one_sentence_for_each(slips, marks=True)

    def test_things_of_another_kind(self):
        """A number, a text, an address or a function, where another one of them belongs."""
        self.one_sentence_for_each([
            (step("s32 x = ae3_field;"), 3, "This is a function itself, and not what it gives back. A call has brackets behind the name, as in ae3_field()."),
            (step('s32 a = "5";'), 3, "This is a text, and a number belongs here. A number has no quotation marks around it."),
            (step('char name = "abc";'), 3, "char is a single letter, and this is a text. A text is const char *."),
            (step("char *a = 5;"), 3, "This is a number, and a text belongs here. A text has quotation marks around it."),
            (step("s32 x = 5;", "s32 *p = x;"), 4, "This is a number, and an address belongs here. If the number is an address, write (s32 *) in front of it."),
            (step("f32 x = 5;", "s32 *p = &x;"), 4, "An address of the type s32 * belongs here, and this is f32 *. If it is meant like this, write (s32 *) in front of it."),
            (JUMP % "s32 a = player;", 4, "This is an address, and a number belongs here. Write (s32) in front of it if you want the address itself as a number."),
            (JUMP % "f32 a = player;", 4, "This is an address, and a number belongs here. Write (s32) in front of it if you want the address itself as a number."),
            (LATER % "return AE3_NEXT(later)();", 2, "The function wants another number of arguments: 1, and not 0."),
            (JUMP % "AE3_NEXT(Player_jump)(player, power, 3);", 4, "The function wants another number of arguments: 2, and not 3."),
            (JUMP % "AE3_NEXT(Player_jump)(power, player);", 4, "The function wants the type void * here, and this is f32."),
            (JUMP % "AE3_NEXT(Player_jump)(5, power);", 4, "The function wants the type void * here, and this is int."),
            (JUMP % 'AE3_NEXT(Player_jump)(player, "high");', 4, "This is a text, and a number belongs here. A number has no quotation marks around it."),
            (JUMP % "player->speed = 3;", 4, IN_BYTES), (JUMP % "player.speed = 3;", 4, IN_BYTES), (JUMP % "player[4] = 3;", 4, IN_BYTES), (JUMP % "*player = 3;", 4, IN_BYTES),
            ('#include "game/player.h"\n' + step("extern Player *players[2];", "players[0].chips = 3;"), 5, "This is a pointer: its parts stand behind -> and not behind a point."),
            ('#include "game/player.h"\n' + step("extern Player *players[2];", "players[0]->sped = 3;"), 5,
             "Player has nothing with the name sped. What it has stands in modkit/decompilation/include/game/player.h."),
            (LATER % "return AE3_NEXT(later);", 2, "This is a function itself, and not what it gives back. A call has brackets behind the name, as in ae3_field()."),
            ("static void *place(void) { return 5; }\n" + step("place();"), 2, "The function gives back the type void *, and this is int."),
            ("static f32 *place(s32 *here) { return here; }\n" + step("place(0);"), 2, "The function gives back the type f32 *, and this is s32 *."),
            ("extern f32 gravity;\n" + step("gravity(3);"), 4, "What stands in front of the bracket is no function, but f32. To set a number, write = and the value.")])

    def test_values(self):
        self.one_sentence_for_each([
            (step("s32 x = 5;", "*x = 3;"), 4, "A * in front of something is what lies at an address, and this is none."),
            (step("s32 x = 5;", "x[0] = 3;"), 4, "What stands in front of the [ is no array and no address."),
            (step("s32 a[3];", "a = 5;"), 4, "An array has several places, and only one of them can get a value. The first one is name[0]."),
            (step("s32 a[];"), 3, "An array needs the number of its places. It looks like this: s32 heights[4];"),
            (step("s32 a[] = 5;"), 3, "The values of an array stand in { }. It looks like this: s32 heights[] = { 1, 2, 3 };"),
            (step("s32 a = 08;"), 3, "In C a number that begins with 0 is counted in eights, so it has no 8 and no 9. Leave out the 0 at its beginning."),
            (step("f32 a = 5f;"), 3, "Only a number with a point can have an f at its end. Write 5.0f, or simply 5."),
            (step("f32 a = 4.2.1;"), 3, "No number has .1 in it."),
            (step("f32 speed = 4,2;"), 3, "A number has no comma in C. Write 4.2"),
            (step("s32 many = 1,000;"), 3, "A number has no comma in C. Write 1.000, or 1000 if it is a whole one"),
            (step("const s32 x = 5;", "x = 6;"), 4, "x is const, so its value stays. Leave const out where it is made."),
            (step("ae3_field() = 5;"), 3, "What stands in front of the = is nothing that can get a value. To compare, write == with two signs."),
            (step("s32 x == 5;"), 3, "A new variable gets its value with =, and not with ==."),
            (step("s32 = 5;"), 3, "Between the type and the = the name is missing. It looks like this: s32 chips = 5;"),
            (step("s32 a = 1;", "s32 a = 2;"), 4, "a has been made already, in line 3. To give it another value, leave out the type in front of it."),
            ("static void helper(void) { }\nstatic void helper(void) { }\n" + step("helper();"), 3, "helper has been made already, in line 2. Something new needs another name."),
            (step("s32 x = 5;", "if (3 < x < 9) ae3_log(\"a\");"), 4, "C cannot compare three things at once. Write two comparisons with && between them: X < Y && Y < Z"),
            (step('switch ("a") { case 1: break; }'), 3, "A switch works only with whole numbers. Texts are compared like this: if (strcmp(name, \"seaside_a\") == 0)"),
            (step("switch (ae3_field()) { case 1: case 1: break; }"), 3, "The same case stands further up already."),
            (step('ae3_log("a" + "b");'), 3, 'C cannot add two texts. ae3_log can write one behind the other: ae3_log("%s%s", first, second);'),
            (step("f32 x = 5;", "s32 y = x % 2;"), 4, "% is only for whole numbers, and here is one with a fraction."),
            (step("f32 x = 5;", "x = x ^ 2;"), 4, "^ is only for whole numbers, and here is one with a fraction. x * x is x to the power of 2."),
            (step("s32 x = 2 ** 3;"), 3, "C has no sign for a power. 2 * 2 * 2 is 2 to the power of 3.")])

    def test_words_of_other_languages(self):
        else_if, a_text = "Write else if (...) for it.", 'A text is const char *: const char *name = "hello";'
        for_two = 'ae3_log can write one behind the other: ae3_log("%s%s", first, second);'
        self.one_sentence_for_each([
            (step('if (ae3_field() > 5) ae3_log("a");', 'elif (ae3_field() > 3) ae3_log("b");'), 4, f'C has no "elif". {else_if}'),
            (step('if (ae3_field() > 5) ae3_log("a");', 'elseif (ae3_field() > 3)', 'ae3_log("b");'), 4, f'C has no "elseif". {else_if}'),
            (step("if (ae3_field() > 5) then", 'ae3_log("a");'), 3, 'C has no "then". Leave it out.'),
            (step("local x = 5;"), 3, f'C has no "local". A new variable has its type in front. {A_TYPE}'),
            (step("var x = 5;"), 3, f'C has no "var". A new variable has its type in front. {A_TYPE}'),
            (step('string name = "a";'), 3, f'C has no "string". {a_text}'),
            (step("s32 x = nil;"), 3, 'C has no "nil". Write 0 for it.'),
            (step("s32 x = True;"), 3, 'C has no "True". Write 1 for it.'),
            ("def step():\n    ae3_log(\"a\");\n", 2, 'C has no "def". What the game does at each step looks like this: AE3_ON(step, (void)) { ... }'),
            ("import ae3\n" + step('ae3_log("a");'), 2, 'C has no "import". What it needs, a file asks for like this: #include "ae3_mod.h"'),
            (step('print("a");'), 3, FOR_PRINTF), (step('puts("a");'), 3, FOR_PRINTF),
            (step('std::cout << "a";'), 3, "A mod has no library of C++, so there is no std::. A text is const char *, and several things of one kind are an array: s32 heights[4];"),
            *((step(f"if (ae3_field() {sign} 5) return;"), 3, f'C has no "{sign}". Write {ours} for it.') for sign, ours in (("~=", "!="), ("<>", "!="), ("===", "=="), ("=<", "<="))),
            (step("s32 x := 5;"), 3, 'C has no ":=". Write = for it.'),
            (step('ae3_log("a" .. "b");'), 3, f'C has no "..". {for_two}'),
            (step("s32 a = $5;"), 3, "$ is none of the signs of C. Names begin with a letter."),
            (step("s32 a = 5 \u2013 1;"), 3, '"\u2013" is none of the signs of C. It comes from a web page or a program for texts. Type the one of the keyboard in its place: -'),
            (step("s32 a = 5\uff1b", 'ae3_log("%d", a);'), 3, '"\uff1b" is none of the signs of C. It comes from a web page or a program for texts. Type the one of the keyboard in its place.'),
            (step("If (ae3_field() > 5)", 'ae3_log("a");'), 3, 'There is no "If". Did you mean "if"?'),
            (step("For (;;) { }"), 3, 'There is no "For". Did you mean "for"?'),
            (step("for i in range(4):", 'ae3_log("a");'), 3, "In C a for looks another way. It looks like this: for (i = 0; i < 4; i++)"),
            (step("for (;1,2) { }"), 3, "The three parts of a for have a ; between them, and no comma. It looks like this: for (i = 0; i < 4; i++)"),
            (step("if ae3_field() > 5 return;"), 3, "What stands behind if needs brackets around it. It looks like this: if (chips > 5)"),
            (step("s32 my-size = 1;"), 3, "A name cannot have a - in it. Write my_size."),
            (step("s32 2fast = 1;"), 3, "A name cannot begin with a digit. Begin it with a letter.")])

    def test_what_is_missing_or_in_the_wrong_place(self):
        outside = "This stands outside of every function, so nothing would ever do it. Put it into one: AE3_ON(start, (void)) { ... }"
        self.one_sentence_for_each([
            (step("s32 x = 5", 'ae3_log("%d", x);'), 3, "A ; is missing at the end of this line."),
            (step("s32 x = 5;", 'x = x x; ae3_log("%d", x);'), 4, "A ; is missing here, or something in front of it is wrong."),
            (step("s32 x = (5 + 3;"), 3, "A ) is missing here, or a sign in front of it, for example a comma."),
            (step('ae3_log("%d" 5);'), 3, "A ) is missing here, or a sign in front of it, for example a comma."),
            (step('ae3_log("a"));'), 3, "This ) is one too many."),
            (step('ae3_log("a", );'), 3, "Something that has a value is missing here: a number, a name or a call."),
            (step("s32 x = ae3_field() ? 5;"), 3, "Behind a ? stand two values with a : between them. It looks like this: chips > 5 ? 1 : 0"),
            (step("if (ae3_field() > 5 {", 'ae3_log("a");', "}"), 3, "A ) is missing here, or a sign in front of it, for example a comma."),
            (step("if (ae3_field() > 5)"), 4, "Something to do is missing here: a line with a ; at its end."),
            (step('if (ae3_field() > 5);', 'ae3_log("a");', "else", 'ae3_log("b");'), 5,
             "This else has no if in front of it. An if without { } has only one line behind it, and a ; right behind its bracket ends it already."),
            (step("break;"), 3, "There is no loop around this, so break has nothing to do here. return; leaves a function."),
            (step("case 5: return;"), 3, "There is no switch around this, so case has nothing to do here."),
            (step("void helper(void) { }"), 3, "A function cannot stand inside of another one. Put it above this one, outside of its { }."),
            (step("return 5;"), 3, "AE3_ON(step, ...) gives nothing back, so nothing can stand behind its return. Write return; alone."),
            (LATER % "AE3_NEXT(later)(time);", 2, f"later {NO_RETURN} Mostly this is missing: return AE3_NEXT(later)(...);"),
            (LATER % "return;", 2, f"later {NO_RETURN} Mostly this is missing: return AE3_NEXT(later)(...);"),
            ("static s32 larger(s32 a) {\n    if (a > 5) return a;\n}\n" + step("larger(3);"), 4, f"This function {NO_RETURN}"),
            ('if (1) { ae3_log("a"); }', 2, outside), ('while (1) { ae3_log("a"); }', 2, outside), ("return 5;", 2, outside),
            ("helper(void) { }\n" + step("helper();"), 2, "In front of helper stands no type: what does this function give back? If it is nothing, write void helper(void)"),
            ("static void helper(s32 a) { }\n" + step("helper(s32 a);"), 4, "A call has only values in its brackets, and no types."),
            ("static void helper(s32 a) { }\n" + step("void helper(5);"), 4, "A call has no type in front of it, only its name and the brackets. It looks like this: helper(5);"),
            ("const speed = 5;\n" + step(), 2, f"The type is missing here. {A_TYPE}"),
            ("struct Mine { s32 a, s32 b };\n" + step(), 2,
             "In a struct each part has its type, a ; behind it, and no value. It looks like this: struct Mine { s32 count; f32 speed; };"),
            ("/* a comment\n" + step('ae3_log("a");'), 2, "This comment has no end. It ends with */. For a single line // is enough."),
            (step('ae3_log("a"); /* a comment'), 3, "This comment has no end. It ends with */. For a single line // is enough."),
            ("/ a comment\n" + step('ae3_log("a");'), 2, "A comment begins with // in C. Write // a comment"),
            ("#ifdef VERSION_SCES_53642\n" + step('ae3_log("a");'), 2, "This #if has no end. Behind the lines that belong to it stands #endif."),
            ("#define ADD(a, b) a + b\n" + step("s32 x = ADD(1);"), 4,
             "The bracket behind ADD has fewer parts than it needs. Is there a comma behind each of them? Line 2 says what ADD needs.")])

    def test_signs_that_nobody_can_see(self):
        """The compiler names the line below them. In a text or a comment they do no harm, and neither does the mark at the beginning of a file."""
        for head in ("", "#define AE3_EXACT\n"):
            for name in ("main.c", "main.cpp"):
                self.assertEqual(self.says(step("s32 a\u200b = 1;", 'ae3_log("%d\u200b", a); // \u200b'), f"""
source/{name}, line {4 if head else 3}: In this line is a sign that nobody can see, and the compiler does not take it.
    Mostly it has come along from a web page. Delete the line, and type it anew.""", name, head + '#include "ae3_mod.h"\n'), "trial is not built: 1 mistake.")
                self.says(step('ae3_log("a\u200b"); // \u200b'), "", name, "\ufeff" + head + '#include "ae3_mod.h"\n')

    def test_only_in_c(self):
        self.one_sentence_for_each([
            ("class Mine { s32 a; };\n" + step("Mine mine;", "mine.a = 5;"), 2, 'C has no "class", that is C++. Rename this file to c0.cpp.'),
            (step("s32 *p = nullptr;"), 3, 'C has no "nullptr", that is C++. Rename this file to c1.cpp.'),
            ("struct Mine { s32 a; };\n" + step("Mine mine;", "mine.a = 5;"), 4, "In C the word struct belongs to the name of this type. Write struct Mine."),
            (step("if (ae3_field() > 5 and ae3_field() < 9) return;"), 3, 'C has no "and". Write && for it.'),
            ("static s32 last = ae3_field();\n" + step(), 2, "This variable gets its first value before the game runs, so that has to be a number that stands here. "
             "Give it the other one in a function: AE3_ON(start, (void)) { ... }"),
            ("static s32 helper(a) { return a; }\n" + step("helper(5);"), 2, f"The type of a is missing. {A_TYPE}"),
            (step("s32 x = 1'000;"), 3, "A ; is missing here, or something in front of it is wrong.")], ("c",))

    def test_only_in_cpp(self):
        self.one_sentence_for_each([
            (LATER % 'return "a";', 2, "The function gives back the type s64, and this is const char[2]."),
            (JUMP % "u8 *p = player;", 4, "C++ does not take a void * for another pointer by itself. Write (u8 *) in front of it."),
            (step("s32 new = 1;"), 3, "new is a word of C++ itself, so nothing else can be called like it. Write new_."),
            ("struct Mine { s32 a; }\n" + step("Mine mine;", "mine.a = 5;"), 2, "A ; is missing at the end of this line. Behind the } of a struct or a class stands one."),
            ("struct Mine { s32 a; void set() { a = 5; } }\n" + step(), 2, "A ; is missing at the end of this line. Behind the } of a struct or a class stands one."),
            ("class Mine { s32 a; };\n" + step("Mine mine;", "mine.a = 5;"), 5,
             "a is not open to code outside of its class. In a class of your own write public: above it, or struct in place of class."),
            (step("switch (ae3_field()) {", "case 1: s32 b = 2; break;", "case 2: break;", "}"), 5, "The case above this one makes a variable of its own. Put { and } around all that it does."),
            ('extern "C" void Player_jump(void *player, f32 power);\n' + step("Player_jump(5);"), 4, "The function wants another number of arguments: 2, and not 1."),
            ('extern "C" void Player_jump(void *player, f32 power);\n' + step("Player_jump(3.5f, 5);"), 4, "The function wants the type void * as argument 1, and this is float.")],
            ("cpp",))

    def test_remarks(self):
        """The compiler takes them, and none of them does what it looks like."""
        self.one_sentence_for_each([
            (step("s32 x = ae3_field();", 'if (x = 5) ae3_log("a");'), 4, "This does not compare, it sets the value. To compare, write == with two signs."),
            (step("s32 x = ae3_field();", "x == 5;", 'ae3_log("%d", x);'), 4, "This compares, and nothing comes of it. To set a value, write = with one sign."),
            (step("s32 x = ae3_field();", "if (x > 5);", '    ae3_log("a");'), 4,
             "The ; at the end of this line is all that the if does: what stands below does not belong to it. Leave the ; out."),
            (step("if (ae3_field() > 5)", '    ae3_log("a");', '    ae3_log("b");'), 5,
             "This line does not belong to the if above it, although it looks like that. Without { } only the first line does."),
            (step("s32 x = ae3_field();", "if (x > 5)", '    if (x > 9) ae3_log("a");', 'else ae3_log("b");'), 6,
             "This else belongs to the last if above it, whatever the spaces in front of it say. Put { } around what belongs to the other one."),
            (step("s32 x = ae3_field(), y = 3;", 'if (x == 5 && y == 6 || x == 7) ae3_log("a");'), 4,
             "What stands around the && belongs together here, and only then comes the ||. With brackets around what belongs together nobody has to know that."),
            (step("s32 x = ae3_field();", 'if (x == 5 && x == 6) ae3_log("a");'), 4, "This condition is always false, whatever the number is."),
            (step("u32 x = ae3_field();", 'if (x < 0) ae3_log("a");'), 4, "This condition is always false, whatever the number is."),
            (step("ae3_field;"), 3, "This does nothing. A call has brackets: ae3_field();"),
            (step("s32 x;", 'ae3_log("%d", x);'), 4, "x has no value here yet, so it can be anything. Give it one in the line that makes it, as with = 0."),
            (step("s32 x = 5;"), 3, "Nothing uses x."),
            (step("s32 x;", "x = 5;"), 3, "x gets a value, and nothing uses it."),
            (step("s32 x = 4.2;", 'ae3_log("%d", x);'), 3, "A whole number cannot be 4.2, so this becomes 4. Numbers with a fraction are f32."),
            (step("u8 x = 300;", 'ae3_log("%d", x);'), 3,
             "u8 has no room for 300, so this becomes 44. s32 has room for numbers up to 2147483647, and s64 for far larger ones."),
            (step("s32 x = 1e10;", 'ae3_log("%d", x);'), 3, "s32 has no room for a number of this size, so this can become anything."),
            (step("s32 x = ae3_field() / 0;", 'ae3_log("%d", x);'), 3, "This divides by 0."),
            (step("s32 x = 2 ^ 3;", 'ae3_log("%d", x);'), 3, "In C ^ has nothing to do with powers: 2 ^ 3 is 1. 2 * 2 * 2 is 2 to the power of 3."),
            (step("s32 a[2] = {1, 2};", 'ae3_log("%d", a[2]);'), 4, "The array has 2 places, and the first one is [0]. So [2] lies behind it."),
            (step('ae3_log("100%");'), 3, "In this text a % stands for something that comes behind the text. For the sign itself write %%."),
            (step('ae3_log("%d %d", 5);'), 3, f"The text has more places with a % than there are things behind it. {IN_A_LOG}"),
            (step('ae3_log("%d", 5, 6);'), 3, f"There are more things behind the text than places with a % in it. {IN_A_LOG}"),
            (step('ae3_log("%s", 5);'), 3, f"This % is for something else than what stands behind the text. {IN_A_LOG}"),
            (step('ae3_log("%d", ae3_field);'), 3, "This is a function itself, and not what it gives back. A call has brackets behind the name, as in ae3_field()."),
            ("static void helper(void) { }\n" + step(), 2, "Nothing uses helper."),
            ("#if AE3_EU\n#endif\n" + step(), 2, "AE3_EU is a number for the running game. A line with # does not know it, and leaves out what follows. "
             "Write #ifdef VERSION_SCES_53642, or ask in a function: if (ae3_disc() == AE3_EU)"),
            ('#include "game/player.h";\n' + step(), 2, "The end of this line counts for nothing. A line with # stands for itself, and has no ; at its end."),
            ("#ifdef VERSION_SCES_53642\n#else if 1\n#endif\n" + step(), 3, "What stands behind #else counts for nothing. A second condition is #elif.")], stops=False)

    def test_no_slips(self):
        """Lines that look like one of these, with another mistake in them."""
        for source, expected in (
                ("static void ae3_logs(s32 a) { ae3_log(\"%d\", a); }\nAE3_ON(step, (void)) { ae3_logs(1) }", """
source/main.cpp, line 3: A ; is missing here.
        3 | AE3_ON(step, (void)) { ae3_logs(1) }
          |                                   ^"""),
                ("AE3_ON(step, (void)) { s32 many = 1'000'000 }", """
source/main.cpp, line 2: A ; is missing here.
        2 | AE3_ON(step, (void)) { s32 many = 1'000'000 }
          |                                            ^"""),
                ("AE3_ON(step, (void)) { char one = '\"' } // it's \"nearly\" a text", """
source/main.cpp, line 2: A ; is missing here.
        2 | AE3_ON(step, (void)) { char one = '\"' } // it's \"nearly\" a text
          |                                      ^""")):
            with self.subTest(source):
                self.says(source, expected)

    def test_two_texts(self):
        self.says("""
AE3_ON(area, (const char *name)) {
    if (name == "seaside_a") ae3_log("a");
}""", """
source/main.c, line 4: This compares where two texts lie, and not what they say. strcmp gives 0 if they are the same: strcmp(name, "seaside_a") == 0.""", "main.c")
        for name in ("main.c", "main.cpp"):
            self.says(step('ae3_log("chips: " + 5);'), f"""
source/{name}, line 3: This does not put the number behind the text. In a text for ae3_log numbers go into it as with printf: ae3_log("%d chips", chips);""", name)

    def test_in_the_words_of_the_compiler(self):
        """What the kit has no words for."""
        self.says("static s32 helper(s32 a, s32 a) { return a; }\n" + step(), """
source/main.cpp, line 2: The compiler says: redefinition of parameter 'a'.
        2 | static s32 helper(s32 a, s32 a) { return a; }
          |                              ^""")
        end = self.says("#warning not yet\n" + step(), """
source/main.cpp, line 2: The compiler warns: not yet.
        2 | #warning not yet
          |  ^""")
        self.assertIn("trial is built for the American, European and Japanese versions", end)

    def test_the_older_c_of_the_exact_form(self):
        """It knows less than today's: a word that nobody knows is a function there, and a number stands in the copy that it reads in another way."""
        self.one_sentence_for_each([
            (step('if (ae3_field() > 5) ae3_log("a");', "elif (ae3_field() > 3)", 'ae3_log("b");'), 5, 'C has no "elif". Write else if (...) for it.'),
            ("extern f32 gravity;\ngravity = 3;\n" + step(), 4,
             "This stands outside of every function, so nothing would ever do it. Put it into one: AE3_ON(start, (void)) { gravity = 3; }")], ("c",), head="#define AE3_EXACT\n")
        self.says(step("s32 x = 4.2;", 'ae3_log("%d", x);'), """
source/main.c, line 4: A whole number cannot be 4.2, so this becomes 4.
    Numbers with a fraction are f32.
            4 |     s32 x = 4.2;""", "main.c", '#define AE3_EXACT\n#include "ae3_mod.h"\n')
        self.says(step('print("a");'), f"source/main.c, line 4: {FOR_PRINTF}", "main.c", '#define AE3_EXACT\n#include "ae3_mod.h"\n')


if __name__ == "__main__":
    unittest.main()
