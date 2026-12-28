"""The command build: everything that it can say about a source, and what it makes of a good one. The functions of the game are those of made_up.py."""
import errno
import json
import re
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from gamebuild import elf
from modkit import building

from .made_up import CLANG, Case

ONLY_EXACT = "Only the exact form hands that over as the game does: write #define AE3_EXACT as the first line of this file."


@unittest.skipUnless(CLANG, "clang is not installed")
class Says(Case):
    """A source with mistakes, and every word that comes of it."""

    def test_structure_by_address(self):
        found, code = self.run_kit("find", "findRow")
        self.assertEqual(code, 0, found)
        self.assertNotIn("AE3_EXACT", found)
        self.assertIn("const void *name", found)
        self.assertIn("copy", found)
        self.says("""
struct Name { s32 a[8]; };
AE3_WRAP(s32, findRow, (void *bank, const void *name)) {
    Name copy = *(const Name *)name;
    copy.a[7] = 0;
    return AE3_NEXT(findRow)(bank, &copy);
}""", "")
        for argument in ("Name", "s32"):
            self.says("""
struct Name { s32 a[8]; };
AE3_WRAP(s32, findRow, (void *bank, %s name)) { return AE3_NEXT(findRow)(bank, name); }""" % argument, """
source/main.cpp, line 4: Argument 2 of findRow is a structure passed by address. Use a pointer and make a copy before changing it.
    In the game it is s32 findRow(void *bank, const void *name)""")

    def test_wrong_arguments(self):
        end = self.says("""
AE3_WRAP(s32, addChips, (s32 count, s32 quiet)) { return AE3_NEXT(addChips)(count, quiet); }
AE3_WRAP(void, Player_jump, (void *player, s32 power)) { AE3_NEXT(Player_jump)(player, power); }
AE3_WRAP(f32, Player_speed, (void)) { return AE3_NEXT(Player_speed)(); }
AE3_WRAP(s64, later, (s32 time)) { return AE3_NEXT(later)(time); }
AE3_WRAP(s32, func_00100F00, (s32 used)) { return AE3_NEXT(func_00100F00)(used); }
extern "C" u8 isOpen(f32 door);
AE3_ON(step, (void)) { isOpen(1); }""", """
source/main.cpp, line 3: In the American and the Japanese version: addChips has 1 argument in the game, and here 2.
    In the game it is s32 addChips(s32 count)
source/main.cpp, line 4: Argument 2 of Player_jump is an f32 in the game, and here it is a whole number.
    In the game it is void Player_jump(void *player, f32 power)
source/main.cpp, line 5: Player_speed has 1 argument in the game, and here none.
    In the game it is f32 Player_speed(void *player)
source/main.cpp, line 6: The game looks at 64 bits of argument 1 of later, and here it has 32.
    In the game it is s64 later(s64 time)
source/main.cpp, line 9: Argument 1 of isOpen is a whole number in the game, and here it is an f32.
    In the game it is u8 isOpen(s32 door)""")
        self.assertEqual(end, "trial is not built: 5 mistakes.")

    def test_wrong_results(self):
        self.says("""
AE3_WRAP(void, isOpen, (s32 door)) { AE3_NEXT(isOpen)(door); }
AE3_WRAP(s32, Player_speed, (void *player)) { return AE3_NEXT(Player_speed)(player); }
AE3_WRAP(f32, func_00100F00, (s32 a, s32 b)) { return AE3_NEXT(func_00100F00)(a, b); }
AE3_WRAP(s32, later, (s64 time)) { return AE3_NEXT(later)(time); }
AE3_WRAP(void, func_00100B00, (s32 door)) { AE3_NEXT(func_00100B00)(door); }
extern "C" s32 Player_jump(void *player, f32 power);
AE3_ON(step, (void)) { if (Player_jump(0, 1)) ae3_log("high"); }""", f"""
source/main.cpp, line 3: isOpen gives something back, and here it gives nothing. Whoever calls it would go on with a random number.
    In the game it is u8 isOpen(s32 door)
source/main.cpp, line 4: Player_speed gives back an f32, and here it is something else.
    In the game it is f32 Player_speed(void *player)
source/main.cpp, line 5: func_00100F00 gives back a whole number or a pointer, and here it is an f32.
    In the game it is s32 func_00100F00(s32 used, s32 unused)
source/main.cpp, line 6: later gives back 64 bits, and here 32.
    In the game it is s64 later(s64 time)
source/main.cpp, line 7: func_00100B00 gives nothing back, but some of its callers use what it leaves behind.
    {ONLY_EXACT}
source/main.cpp, line 9: Player_jump gives nothing back, and this uses its result.
    In the game it is void Player_jump(void *player, f32 power)""")

    def test_needs_the_exact_form(self):
        self.says("""
#include "game/player.h"
AE3_WRAP(Vector, Player_place, (Player *player)) { return AE3_NEXT(Player_place)(player); }
AE3_WRAP(f64, Player_weight, (f64 more)) { return AE3_NEXT(Player_weight)(more); }
AE3_WRAP(void, Matrix_setRow, (void *matrix, s128 row)) { AE3_NEXT(Matrix_setRow)(matrix, row); }
extern "C" void say(const char *format, ...);
AE3_ON(step, (void)) { say("%d", 3); }""", f"""
source/main.cpp, line 4: Player_place gives back a structure.
    {ONLY_EXACT}
source/main.cpp, line 5: Player_weight takes an f64 as argument 1.
    {ONLY_EXACT}
source/main.cpp, line 6: Matrix_setRow takes 128 bits as argument 2.
    {ONLY_EXACT}
source/main.cpp, line 8: say takes any number of arguments (...).
    {ONLY_EXACT}""")

    def test_functions_that_need_care(self):
        end = self.says("""
AE3_WRAP(void, waitForPicture, (void)) { AE3_NEXT(waitForPicture)(); }
AE3_WRAP(void *, func_00100A00, (void *self)) { return AE3_NEXT(func_00100A00)(self); }
AE3_WRAP(s32, isOpen, (s32 door)) { return 1; }
AE3_WRAP(s32, Player_jump, (void *player, f32 power)) { return AE3_NEXT(Player_jump)(player, power); }
AE3_WRAP(void, func_00101000, (void)) { AE3_NEXT(func_00101000)(); }
extern "C" void setNumber(const char *name, s32 value);
AE3_ON(step, (void)) { setNumber("mine", 1); }""", """
source/main.cpp, line 3: waitForPicture is closed for mods: the port does its work itself, or it runs around the whole program.
    It can be called. To change what happens there, go around a function that calls it.
source/main.cpp, line 4: func_00100A00 makes or removes an object, and the game has it a second time as func_00100A80, which does not come by here.
    Go around that one as well.
source/main.cpp, line 5: This goes around isOpen and never calls AE3_NEXT(isOpen): then nothing of the game's function happens, and nothing of other mods that go around it.
    If that is meant, write AE3_REPLACE.
source/main.cpp, line 6: Player_jump gives nothing back, and here it does. The game does not look at it.
    In the game it is void Player_jump(void *player, f32 power)
source/main.cpp, line 7: func_00101000 gives nothing back, but leaves the result of the last function that it calls. In a table of functions somebody may rely on that.
    The exact form hands it on: #define AE3_EXACT as the first line of this file.
source/main.cpp, line 9: setNumber puts a number into one of the game's tables of named values, and the one of func_002716BC goes into the save.
    Use only names there that the game has itself. For what your mod remembers there is ae3_keep().""")
        self.assertEqual(end, "trial is not built: 1 mistake.")  # the others are only remarks

    def test_what_calls_itself(self):
        """AE3_NEXT is what was there before. Whoever writes the name of the function instead goes around in circles."""
        source = """
AE3_WRAP(f32, Player_speed, (void *player)) { return Player_speed(player) * 2; }
AE3_REPLACE(s32, func_00100F00, (s32 used, s32 unused))
{
    return func_00100F00(used - 1, 0);
}
AE3_WRAP(s64, later, (s64 time))
{
    if (time > 100)
        later(time - 1);
    return AE3_NEXT(later)(time);
}
AE3_C void Player_jump(void *player, f32 power);
static void higher(void *player, f32 power) { Player_jump(player, power + 1); }
AE3_WRAP(void, Player_jump, (void *player, f32 power))
{
    AE3_NEXT(Player_jump)(player, power);
    higher(player, power);
}"""
        for name, head in (("main.c", ""), ("main.cpp", ""), ("main.c", "#define AE3_EXACT\n"), ("main.cpp", "#define AE3_EXACT\n")):
            line = head.count("\n") + 1
            with self.subTest(head + name):
                self.says(source, f"""
source/{name}, line {line + 2}: Player_speed is called by its name here, inside of what goes around it. So it comes here again, each time, and that never ends.
    What the game did before is AE3_NEXT(Player_speed)(...).
source/{name}, line {line + 5}: func_00100F00 is called by its name here, inside of what takes its place. So it comes here again, each time, and that never ends.
    What the game did before is AE3_NEXT(func_00100F00)(...), and only AE3_WRAP has that.
source/{name}, line {line + 10}: later is called by its name here, inside of what goes around it. So it comes here again.
    What the game did before is AE3_NEXT(later)(...).
source/{name}, line {line + 14}: Player_jump is called by its name here, inside of what goes around it. So it comes here again, each time, and that never ends.
    What the game did before is AE3_NEXT(Player_jump)(...).""", name, head + '#include "ae3_mod.h"\n')
        # Something else may take the place of a function that calls itself.
        self.says("AE3_REPLACE(s32, func_00100F00, (s32 used, s32 unused)) { return used ? func_00100F00(used - 1, 0) : 0; }", "")
        for head in ("", "#define AE3_EXACT\n"):  # and a function of the maker's own
            line = head.count("\n") + 3
            self.says("""
static s32 sum(s32 count) { return count + sum(count - 1); }
AE3_ON(step, (void)) { ae3_log("%d", sum(3)); }""", f"""
source/main.c, line {line}: This function calls itself each time, so it never ends.
        {line} | static s32 sum(s32 count) {{ return count + sum(count - 1); }}
          |                           ^""", "main.c", head + '#include "ae3_mod.h"\n')

    def test_names_that_are_not_there(self):
        self.says("""
AE3_WRAP(s32, addchips, (s32 count)) { return AE3_NEXT(addchips)(count); }
AE3_WRAP(void, func_00100B04, (void)) { AE3_NEXT(func_00100B04)(); }
extern "C" void somethingElse(void);
void drawRader();
s32 addChips(s32 count);
extern f32 table;
extern s32 D_80000000;
AE3_ON(strat, (void)) { somethingElse(); drawRader(); addChips(3); table = D_80000000; }
AE3_ON(nothing_like_it, (void)) {}
AE3_ON(area, (void)) {}""", """
source/main.cpp, line 3: There is no function "addchips". Did you mean "addChips"?
source/main.cpp, line 4: There is no function "func_00100B04". Neither the game nor a file of this mod has it. The command find looks names up.
source/main.cpp, line 10: D_80000000 lies outside of the game's memory, which goes from 00100000 to 02000000. Look at the address once more.
source/main.cpp, line 10: There is no function "drawRader()". Did you mean "drawRadar"?
source/main.cpp, line 10: There is no function "somethingElse". Neither the game nor a file of this mod has it. The command find looks names up.
source/main.cpp, line 10: There is no moment "strat". Did you mean "start"?
source/main.cpp, line 10: There is no variable "table". Neither the game nor a file of this mod has it. The command find looks names up.
source/main.cpp, line 10: addChips is a function of C, and this file asks for one of C++. Write extern "C" in front of its declaration.
source/main.cpp, line 11: There is no moment "nothing_like_it". There are start, step, input, area, before_picture, after_picture, loaded, saved.
source/main.cpp, line 12: AE3_ON(area, ...) has other arguments here than it gets. Write AE3_ON(area, (const char *name)).""")

    def test_what_a_version_does_not_have(self):
        self.says("""
AE3_WRAP(void, drawRadar, (void)) { AE3_NEXT(drawRadar)(); }
AE3_WRAP(void, func_JP_00100F60, (void)) { AE3_NEXT(func_JP_00100F60)(); }
extern "C" void func_PAL_00100F80(s32 language);
AE3_ON(step, (void)) { func_PAL_00100F80(1); }""", """
source/main.cpp, line 3: The Japanese version has no function drawRadar.
    AE3_WRAP_IF_THERE goes around it only where it is. Or put the lines between #ifndef VERSION_SCPS_15096 and #endif.
    Or say in mod.json that the mod is only for "discs": ["us", "eu"].
source/main.cpp, line 4: In the Japanese version: func_JP_00100F60 has no address in the American version, and by that one the usual form names it.
    Only the exact form can name it: write #define AE3_EXACT as the first line of this file.
source/main.cpp, line 4: Only the Japanese version has func_JP_00100F60.
    Put the lines between #ifdef VERSION_SCPS_15096 and #endif.
source/main.cpp, line 6: In the European version: func_PAL_00100F80 has no address in the American version, and by that one the usual form names it.
    Only the exact form can name it: write #define AE3_EXACT as the first line of this file.
source/main.cpp, line 6: Only the European version has func_PAL_00100F80.
    Put the lines between #ifdef VERSION_SCES_53642 and #endif.""")

    def test_variables_and_own_functions(self):
        self.says("""
extern f32 stepLength;
extern s32 gravity;
s32 chips = 3;
extern "C" void Player_jump(void *player, f32 power) { gravity = 3; stepLength = power; }""", """
source/main.cpp: Nothing ever calls this code.
    AE3_WRAP and AE3_REPLACE bind it to a function of the game, AE3_ON to a moment. ae3_mod.h describes them.
source/main.cpp, line 5: This makes a variable of its own with the name of one of the game's, chips. The game does not see it.
    Write extern in front of it and leave out the value. Values go into the game while it runs, for example in AE3_ON(start, (void)).
source/main.cpp, line 6: This makes a function with the name of one of the game's, Player_jump. The game would go on with its own.
    Write AE3_REPLACE(void, Player_jump, (void *player, f32 power)) to take its place, AE3_WRAP to go around it, or give yours another name.
source/main.cpp, line 6: gravity is of the type f32 in the game, and this uses it as another one.
    Write extern f32 gravity;
source/main.cpp, line 6: stepLength is a number inside of a calculation. The port has its own copy of it in Player_jump, so nothing happens when it changes here.
    Go around that function instead.""")

    def test_what_nobody_has_described(self):
        """What clang says, with the line that is missing."""
        self.says("""
AE3_WRAP(void, Player_jump, (Player *player, f32 power)) {
    Monkey *monkey = 0;
    s32 number = 2 * wide;
    AE3_NEXT(Player_speed)(player);
    addChips(chisp);
    chips = D_00700030[2];
    Wector place;
}
#include "game/plaier.h"
""", """
source/main.c, line 3: Nobody has told this file what "Player" is.
    Write #include "game/player.h" above.
source/main.c, line 4: Nobody has told this file what "Monkey" is.
    Write #include "game/monkey.h" above. That is C++, so the name of this file has to end in .cpp.
source/main.c, line 5: There is no "wide".
    Neither this file nor the game has it. The command find looks names up.
    If it is to be a variable of your own, write above: s32 wide; for a whole number, or f32 wide; for one with a fraction.
source/main.c, line 6: AE3_NEXT(Player_speed) is used, but this file does not go around Player_speed.
    Write AE3_WRAP(..., Player_speed, ...) first. A function that you only want to call is called by its name: Player_speed(...).
source/main.c, line 7: In the American and the Japanese version: The compiler does not know yet how addChips is called.
    Write above: s32 addChips(s32 count);
source/main.c, line 7: In the European version: The compiler does not know yet how addChips is called.
    Write above: s32 addChips(s32 count, s32 quiet);
source/main.c, line 7: There is no "chisp".
    Did you mean "chips"?
source/main.c, line 8: The compiler does not know yet what D_00700030 is.
    Write above: extern u8 D_00700030[4];
source/main.c, line 8: The compiler does not know yet what chips is.
    Write above: extern s32 chips;
source/main.c, line 9: There is no "Wector".
    Did you mean "Vector"?
source/main.c, line 11: There is no header file "game/plaier.h".
    Did you mean "game/player.h"?""", "main.c")

    def test_header_file_for_the_ps2(self):
        """One word about it, and in the line that asks for it, however much is wrong inside."""
        source = """
#include "game/registers.h"
Light light;
AE3_ON(step, (void)) { light.power = 2; lights(); }"""
        self.says(source, """
source/main.cpp, line 3: This header file cannot be used here. The compiler says about line 8 of game/registers.h: unknown register name '$16' in asm.
    It is written for the PS2 itself. Only the exact form can read it: #define AE3_EXACT as the first line of this file.
    Or describe here what you need of it.""")
        self.assertIn("trial is built", self.says(source, "", head='#define AE3_EXACT\n#include "ae3_mod.h"\n'))

    def test_two_declarations(self):
        self.says("""
#include "game/player.h"
AE3_WRAP(void, Player_jump, (Player *player)) { AE3_NEXT(Player_jump)(player); }
AE3_WRAP(f32, Player_speed, (Player *player)) { return AE3_NEXT(Player_speed)(player); }
AE3_WRAP(f32, Player_speed, (Player *player)) { return AE3_NEXT(Player_speed)(player) * 2; }""", """
source/main.cpp, line 4: Player_jump has been declared in another way before, in include/game/player.h, line 14: void Player_jump(Player *player, f32 power);
    Both have to be the same.
source/main.cpp, line 6: Player_speed is taken twice in this file: line 5 as well.
    Do both things in one function.""")

    def test_small_results_in_c(self):
        self.says("""
AE3_WRAP(u8, isOpen, (s32 door)) { return 1; }""", """
source/main.c, line 3: isOpen gives back less than 32 bits, and in C that does not fill the register that the game reads.
    Rename the file to main.cpp: in C++ the kit sees to it. Or write the result as s64.""", "main.c")

    def test_letters_that_are_not_utf_8(self):
        """An older editor saves them in its own way, and PowerShell writes two bytes for each letter."""
        way_out = 'The editor of Windows has that beside "Encoding", in the window of "Save as".'
        good = '#include "ae3_mod.h" // f\u00fcr alle\nAE3_ON(step, (void)) { ae3_log("gr\u00fcn"); }\n'
        for head in ("", "#define AE3_EXACT\n"):
            for name in ("main.c", "main.cpp"):
                self.make_mod("letters", {f"source/{name}": (head + good).encode("cp1252")}, discs=["us"])
                printed, code = self.run_kit("build", "letters")
                self.assertEqual((printed.split("\n")[:-1], code), ([f"source/{name}, line {3 if head else 2}: This has letters that are not saved as UTF-8, and others would come out.",
                                                                     "    " + way_out], 0))
                shutil.rmtree(self.kit.top / "mods" / "letters")
        self.make_mod("letters", {"source/a.c": good, "source/b.c": good.encode("utf-16"), "source/c/d.INC": good.encode("utf-16-be").join((b"\xfe\xff", b"")),
                                  "source/e.c": b"\xef\xbb\xbf" + good.encode()})
        said = "".join(f"source/{name}: This file is saved as UTF-16, and the compiler reads only UTF-8.\n    {way_out}\n" for name in ("b.c", "c/d.INC"))
        self.assertEqual(self.run_kit("build", "letters"), (f"{said}\nletters is not built: 2 mistakes.", 1))

    def test_a_damaged_file(self):
        """The compiler takes zeros for blanks and says that about each of them. Once is enough."""
        printed = self.says('AE3_ON(step, (void)) { ae3_log("a"); }\n' + 200 * "\0", """
source/main.c, line 3: The compiler warns: null character ignored.
        3 | <U+0000>
          | ^""", "main.c")
        self.assertIn("trial is built", printed)
        self.says("#warning not yet\nAE3_ON(step, (void)) { }", """
source/main.c, line 2: The compiler warns: not yet.
        2 | #warning not yet
          | ^""", "main.c")

    def test_instructions_of_the_ps2(self):
        use = 'AE3_ON(step, (void)) { __asm__("nop"); }\nAE3_ON(start, (void)) {\n    __asm__ volatile("daddu $2, $4, $5");\n}'
        for name in ("main.c", "main.cpp"):
            self.says(use, f"""
source/{name}, line 4: The processor of this PC does not know "daddu $2, $4, $5".
    Write it in C. What the game's own sources tell the PS2 with asm works only in the exact form: #define AE3_EXACT as the first line of this file.""", name)

    def test_no_program_of_its_own(self):
        self.says("extern s32 printf(const char *format, ...);\nAE3_ON(step, (void)) { printf(\"hello\"); }", '''
source/main.c, line 3: A mod has no window in which printf could write.
    ae3_log writes into the log, and numbers go into it as with printf: ae3_log("%d chips", chips);''', "main.c")
        self.says("int main(void) { return 0; }", '''
source/main.c: Nothing ever calls this code.
    AE3_WRAP and AE3_REPLACE bind it to a function of the game, AE3_ON to a moment. ae3_mod.h describes them.
source/main.c, line 2: A mod has no main of its own: it is a part of the game.
    What it does when the game starts stands in AE3_ON(start, (void)) { ... }, and what it does all the time in AE3_ON(step, (void)) { ... }''', "main.c")
        self.says('''
AE3_ON(step, (void)) {
    bool isOpen = 1;
    uint16_t *place = 0;
    size_t many = sqrt(isOpen);
    ae3_log("%d %d", many, *place);
}''', '''
source/main.c, line 4: A mod has no "bool": that comes from a header file of C. Write s32 for it.
source/main.c, line 5: A mod has no "uint16_t": that comes from a header file of C. Write u16 for it.
source/main.c, line 6: A mod has no "size_t": that comes from a header file of C. Write u32 for it.
source/main.c, line 6: There is no "sqrt". Did you mean "sqrtf"?''', "main.c")

    def test_without_the_header(self):
        """Nearly everything in the file is wrong then, and it is only one line."""
        source = "/* a mod */\ns32 count;\nAE3_ON(step, (void)) { ae3_log(\"%d\", ++count); }\n"
        for name in ("main.c", "main.cpp"):
            for head, line in (("", 2), ("#define AE3_EXACT\n", 3)):
                with self.subTest(name, head=head):
                    self.assertEqual(self.says(source, f'source/{name}, line {line}: The compiler does not know what s32 is. Write above: #include "ae3_mod.h"', name, head),
                                     "trial is not built: 1 mistake.")
        self.says(source, "source/main.c, line 1: These are the quotation marks of a text, and a program needs the straight ones. They look like this: ae3_log(\"hello\");",
                  "main.c", "#include \u201cae3_mod.h\u201d\n")
        for wrong in ('"ae3_mod"', "<AE3mod.h>"):
            self.says(source, f'source/main.c, line 1: There is no header file "{wrong[1:-1]}". Did you mean "ae3_mod.h"?', "main.c", f"#include {wrong}\n")
        for wrong, sentence in (('include "ae3_mod.h"', 'The # in front of include is missing. Write #include "ae3_mod.h"'),
                                ('#inclde "ae3_mod.h"', "The compiler does not know what #inclde is. Did you mean #include?"),
                                *((wrong, 'The name of a header file stands in quotation marks. It looks like this: #include "ae3_mod.h"')
                                  for wrong in ("#include ae3_mod.h", '#include "ae3_mod.h', "#include 'ae3_mod.h'"))):
            with self.subTest(wrong):
                self.assertEqual(self.says(source, f"source/main.c, line 1: {sentence}", "main.c", wrong + "\n"), "trial is not built: 1 mistake.")
        self.says({"main.c": '#include "own.h"\n#include "ae3_mod.h"\nAE3_ON(step, (void)) { }\n', "own.h": "void helps(s32 count);\n"}, """
source/own.h, line 1: Nobody has told this file what "s32" is. Write #include "ae3_mod.h" above.""", head="")
        files = {"main.c": '#include "own.h"\n' + source, "own.h": '#include "ae3_mod.h"\n'}  # by way of another file
        self.says(files, "", head="")
        files["main.c"] = files["main.c"].replace("(void))", "(void)")
        self.says(files, "source/main.c, line 4: The bracket behind AE3_ON is never closed. It looks like this: AE3_ON(step, (void)) { ... }", head="")

    def test_what_the_compiler_cannot_know(self):
        """The settings stand in mod.json, and it never sees a file with a wrong name. The mod is built all the same."""
        settings = [{"key": "times", "kind": "number", "name": "How many", "from": 1, "to": 9, "usual": 5}, {"key": "snow", "kind": "tick", "name": "Snow", "usual": True}]
        source = '#include "ae3_mod.h"\nAE3_ON(start, (void)) {\n    ae3_log("%d %f", ae3_setting("tiems"), ae3_setting_number( "times" ));\n    if (ae3_setting_is("weather", "rain")) ae3_log("wet");\n}\n'
        for id_, more, said in (("some", {"settings": settings}, '''
source/main.c, line 3: mod.json has no setting "tiems", so this is always 0.
    Did you mean "times"?
source/main.c, line 4: mod.json has no setting "weather", so this is always 0.
    It has times, snow.'''), ("none", {}, '''
source/main.c, line 3: mod.json has no setting "tiems", so this is always 0.
    Settings stand there under "settings", each with its "key".
source/main.c, line 3: mod.json has no setting "times", so this is always 0.
    Settings stand there under "settings", each with its "key".
source/main.c, line 4: mod.json has no setting "weather", so this is always 0.
    Settings stand there under "settings", each with its "key".''')):
            self.make_mod(id_, {"source/main.c": source}, **more)
            printed, code = self.run_kit("build", id_)
            self.assertEqual((printed.rpartition("\n")[0], code), (said.strip(), 0))
        for wrong in ({"key": "times"}, None, 5, ["times"], [{"kind": "tick"}], [{"key": 5}]):  # that is for the port to say, and nothing here follows from it
            self.make_mod("wrong", {"source/main.c": source}, settings=wrong)
            printed, code = self.run_kit("build", "wrong")
            self.assertEqual((printed.count("\n"), code), (0, 0), printed)
        self.make_mod("names", {"source/main.c": '#include "ae3_mod.h"\nAE3_ON(start, (void)) { }\n', "source/more.c.txt": "", "source/x.CC": "", "source/notes.txt": "", "source/a.h": ""})
        self.assertEqual(self.run_kit("build", "names")[0].split("\n")[:-1], [f"source/{name}: This is not built, because its name does not end in .c or .cpp." for name in ("more.c.txt", "x.CC")])

    def test_what_no_mod_has(self):
        self.says("""
struct Thing { Thing(); ~Thing(); s32 a; };
Thing::Thing() { a = 1; }
Thing::~Thing() { a = 0; }
Thing thing;
struct Base { virtual void say() = 0; };
struct Other : Base { Other() { ae3_log("made"); } void say() { ae3_log("other"); } } other;""", """
source/main.cpp: This is a class with a function "= 0". Give that function a body.
source/main.cpp, line 6: This is a global object with a destructor. A mod never ends, so nothing would call it. Leave the destructor out, or make the object with a pointer.""")

    def test_square_root(self):
        """The game has no function for it, and its sources write the console's instruction like one. A mod may do the same."""
        use = 'AE3_ON(step, (void)) { ae3_log("%f", sqrtf(ae3_field())); }'
        for name, head in (("main.c", "f32 sqrtf(f32 x);\n"), ("main.cpp", 'extern "C" f32 sqrtf(f32);\n'), ("main.c", "f32 sqrtf(f32 x) { return x / 2; }\n")):
            self.assertIn("trial is built", self.says(head + use, "", name))
        self.assertIn("trial is built", self.says(use.replace("sqrtf", "__builtin_sqrtf"), "", "main.c"))
        self.assertIn("trial is built", self.says("extern f32 sqrtf(f32);\n" + use, "", "main.c", '#define AE3_EXACT\n#include "ae3_mod.h"\n'))
        for name, declared in (("main.c", ""), ("main.cpp", 'extern "C" ')):
            self.says(use, f"source/{name}, line 2: The compiler does not know yet how sqrtf is called.\nWrite above: {declared}f32 sqrtf(f32 x);", name)
        self.says("f32 sqrtf(f32 x);\n" + use, "source/main.cpp, line 3: sqrtf is a function of C, and this file asks for one of C++. Write extern \"C\" in front of its declaration.")
        self.says("f64 sqrtf(f64 x);\n" + use, "source/main.c: This needs sqrtf, which nobody has here: it has to be declared as f32 sqrtf(f32 x).", "main.c")

    def test_several_files(self):
        wrap = "AE3_WRAP(s32, addChips, (s32 count)) { return AE3_NEXT(addChips)(count); }\n"
        mod = self.make_mod("same", {"source/a/b.c": "", "source/a-B.cpp": ""})
        self.assertEqual(self.run_kit("build", "same"), ("source/a-B.cpp and source/a/b.c would both become code/a-b.o. Give one of them another name.", 1))
        shutil.rmtree(mod)
        self.says({"a.c": wrap, "b.cpp": "\n" + wrap}, """
source/a.c, line 2: In the European version: addChips has 2 arguments in the game, and here 1.
    In the game it is s32 addChips(s32 count, s32 quiet)
source/b.cpp, line 3: In the European version: addChips has 2 arguments in the game, and here 1.
    In the game it is s32 addChips(s32 count, s32 quiet)
source/b.cpp, line 3: addChips is taken twice in this mod: in source/a.c, line 2, as well.
    Do both things in one function.""")

    def test_twice_in_a_mod(self):
        """A function of the game by both of its names, a moment, and what is the maker's own. The port would take none of these mods."""
        jump, by_address = ("AE3_WRAP(void, %s, (void *player, f32 power)) { AE3_NEXT(%s)(player, power); }\n" % (name, name) for name in ("Player_jump", "func_00100100"))
        for form in ("", "#define AE3_EXACT\n"):
            head = form + '#include "ae3_mod.h"\n'
            line = head.count("\n") + 1
            with self.subTest(form):
                self.says({"a.c": jump, "b.cpp": by_address}, f"""
source/b.cpp, line {line}: func_00100100 is the same function as Player_jump, and is taken twice in this mod: in source/a.c, line {line}, as well.
    Do both things in one function.""", head=head)
                self.says(jump + by_address, f"""
source/main.cpp, line {line + 1}: func_00100100 is the same function as Player_jump, and is taken twice in this mod: above, line {line}, as well.
    Do both things in one function.""", head=head)
                moment = "s32 count = 1;\ns32 more(void) { return count; }\nAE3_ON(step, (void)) { ae3_log(\"%d\", more()); }\n"
                self.says({"a.c": moment, "b.c": moment}, f"""
source/b.c, line {line}: count is made twice in this mod: in source/a.c, line {line}, as well.
    If both files shall use the same one, write extern in front of it here, and no value. If each shall have its own, write static in front of both.
source/b.c, line {line + 1}: more is made twice in this mod: in source/a.c, line {line + 1}, as well.
    Give one of them another name, or write static in front of both.
source/b.c, line {line + 2}: AE3_ON(step, ...) stands twice in this mod: in source/a.c, line {line + 2}, as well.
    Do both things in one function.""", head=head)
                use = '#include "own.h"\nAE3_ON(%s, (void)) { ae3_log("%%d", more()); }\n'
                own = "s32 count;\ns32 more(void) { return ++count; }\n"
                self.says({"a.c": use % "step", "b.c": use % "start", "own.h": own}, f"""
source/own.h, line {line}: More than one file of this mod includes this one, so each of them makes count, and there can be only one.
    Write static in front of it: then each has its own. If all shall use the same one, write extern in front of it and no value, and put the line as it is into one of the files.
source/own.h, line {line + 1}: More than one file of this mod includes this one, so each of them makes more, and there can be only one.
    Write static in front of it: then each has its own.""", head=head)
                self.assertIn("trial is built", self.says({"a.c": use % "step", "b.c": use % "start", "own.h": own.replace("s32", "static s32", 1).replace("\ns32", "\nstatic s32")}, "", head=head))

    def test_what_the_kit_does_not_know(self):
        """The compiler takes more than the sources of the game have, and more than anybody has tried here. That is a sentence with a place, and never a stop of the kit."""
        exact = '#define AE3_EXACT\n#include "ae3_mod.h"\n'
        odd = "static f32 low(f32 x) { return __builtin_floorf(x); }\nAE3_ON(step, (void)) { ae3_log(\"%f\", low(1.5f)+ae3_field()); }"
        self.assertIn("trial is built", self.says(odd, "", "main.c"))
        self.says(odd, """
source/main.c, line 3: The exact form can do only what the sources of the game do. There is no rule for this: floor.
    Write it in another way, or put it into a file of its own in the usual form.""", "main.c", exact)
        no_number = "extern f32 gravity;\nAE3_ON(step, (void)) { if (__builtin_isnan(gravity)) ae3_log(\"odd\"); }"
        for head in ('#include "ae3_mod.h"\n', exact):  # clang writes words of its own between the numbers there
            self.assertIn("trial is built", self.says(no_number, "", "main.c", head))
        by_choice = 'static void one(void) { }\nstatic void (*choose(void))(void) { return one; }\nvoid chosen(void) __attribute__((ifunc("choose")));\nAE3_ON(step, (void)) { chosen(); }'
        for head in ('#include "ae3_mod.h"\n', exact):
            self.make_mod("odd", {"source/main.c": head + by_choice})
            printed, code = self.run_kit("build", "odd")
            self.assertEqual(code, 1)
            self.assertRegex(printed, r"^source/main\.c(?:, line \d+)?: ")

    def test_inline_alone(self):
        """In C it makes no function out of that. In C++ it does."""
        source = "inline s32 twice(s32 count) { return count * ae3_field(); }\nAE3_ON(step, (void)) { s32 (*volatile way)(s32) = twice; ae3_log(\"%d\", way(2)); }"
        self.says(source, """
source/main.c, line 2: C makes no function of its own out of twice, because inline stands alone in front of it.
    Write static inline.""", "main.c")
        self.assertIn("trial is built", self.says(source, ""))

    def test_exact_form(self):
        head = '#define AE3_EXACT\n#include "ae3_mod.h"\n'
        self.says("""
#include "game/player.h"
AE3_WRAP(void, Matrix_setRow, (void *matrix, s32 row)) { AE3_NEXT(Matrix_setRow)(matrix, row); }
AE3_WRAP(s32, addChips, (s32 count)) { return AE3_NEXT(addChips)(count); }
AE3_WRAP(s32, later, (s64 time)) { return AE3_NEXT(later)(time); }
AE3_ON(step, (void)) { Player_speed(0); drawRadar(); }""", """
source/main.cpp, line 8: The compiler does not know yet how drawRadar is called.
    Write above: extern "C" void drawRadar(void);""", head=head)
        self.says("""
AE3_WRAP(void, Matrix_setRow, (void *matrix, s32 row)) { AE3_NEXT(Matrix_setRow)(matrix, row); }
AE3_WRAP(s32, addChips, (s32 count)) { return AE3_NEXT(addChips)(count); }
extern f32 stepLength;
AE3_ON(step, (void)) { stepLength = 1; }""", """
source/main.cpp, line 4: Argument 2 of Matrix_setRow has 128 bits in the game, and here fewer. They are lost on the way.
    In the game it is void Matrix_setRow(void *matrix, s128 row)
source/main.cpp, line 5: In the European version: addChips has 2 arguments in the game, and here 1.
    In the game it is s32 addChips(s32 count, s32 quiet)
source/main.cpp, line 7: stepLength is a number inside of a calculation. The port has its own copy of it in Player_jump, so nothing happens when it changes here.
    Go around that function instead.""", head=head)
        self.says("""
AE3_ON(step, (void)) { __asm__("pmaxw $2, $3, $4"); }""", """
source/main.cpp: This has an instruction of the PS2 (asm) that the game itself does not have in this way.
    Only those that the game has work here. Write it in C, or call a function of the game that does it.""", head=head)
        # The front end takes what the sources of the game do. For the maker's own lines that is a remark, and in C nobody misses the functions of ae3_mod.h.
        remarks = '''
source/main.c, line 4: ae3_log needs a text first. It stands between quotation marks, and numbers go into it as with printf: ae3_log("%d chips", chips);
source/main.c, line 5: This % is for something else than what stands behind the text. %d is for a whole number, %f for one with a fraction, and %s for a text.
        5 |     ae3_log("%s", 5);
          |              ~~   ^
'''
        source = 'AE3_ON(step, (void)) {\n    ae3_log(5);\n    ae3_log("%s", 5);\n'
        self.assertIn("trial is built", self.says(source + "}", remarks, "main.c", head))
        self.says("AE3_ON(step, (void)) { helper(); }\nstatic s32 helper(void) { return 1; }", """
source/main.c, line 3: helper stands only further down, in line 4, and the compiler reads from above.
    Put it above, or write above: static s32 helper(void);""", "main.c", head)
        self.assertEqual(self.says(source + '    ae3_loge("a");\n    ae3_make_music();\n    AE3_NEXT(later)(1);\n}', remarks + """
source/main.c, line 6: The port has no "ae3_loge". Did you mean "ae3_log"?
source/main.c, line 7: The port has no "ae3_make_music". ae3_mod.h describes all that it has.
source/main.c, line 8: AE3_NEXT(later) is used, but this file does not go around later.
    Write AE3_WRAP(..., later, ...) first. A function that you only want to call is called by its name: later(...).""", "main.c", head), "trial is not built: 3 mistakes.")
        end = self.says("""
#ifdef VERSION_SCES_53642
AE3_WRAP(void, func_PAL_00100F80, (s32 language)) { AE3_NEXT(func_PAL_00100F80)(language); }
#endif""", "", head=head)  # not a word about the two versions for which nothing is left
        self.assertIn("trial is built for the American, European and Japanese versions", end)


@unittest.skipUnless(CLANG, "clang is not installed")
class Objects(Case):
    """What a good source becomes."""
    HEAD = '#include "ae3_mod.h"\n#include "game/player.h"\n'

    def built(self, id_, files, **entries):
        """(folder of the mod, {path in code/: bytes}, what the kit has printed)"""
        folder = self.make_mod(id_, files, **entries)
        printed, code = self.run_kit("build", id_)
        self.assertEqual(code, 0, printed)
        return folder, {path.relative_to(folder / "code").as_posix(): path.read_bytes() for path in (folder / "code").rglob("*") if path.is_file()}, printed

    def outside(self, data):
        """The names that an object asks for."""
        return {s.name for s in elf.symbols(data) if s.name and not s.section}

    def test_one_object_for_all_versions(self):
        source = self.HEAD + """
extern "C" f32 gravity;
AE3_WRAP(void, Player_jump, (Player *player, f32 power)) { AE3_NEXT(Player_jump)(player, power * 2); }
AE3_WRAP_IF_THERE(void, drawRadar, (void)) { AE3_NEXT(drawRadar)(); }
AE3_ON(step, (void)) { gravity = isOpen(3); ae3_log("a"); }"""
        _, made, printed = self.built("one", {"source/main.cpp": source, "source/deep/more.c": '#include "ae3_mod.h"\nAE3_ON(start, (void)) { ae3_log("b"); }'})
        self.assertEqual(printed, "one is built for the American, European and Japanese versions: code/deep-more.o, code/main.o, code/needs.json")
        self.assertEqual(self.outside(made["main.o"]), {"func_00100100", "func_00100400", "func_00100C00", "D_00700010", "ae3_log"})
        self.assertEqual(json.loads(made["needs.json"]), {
            "format": 1, "interface": 0, "made_with": f"kit 9.8.7, clang {building.compiler()[0]}", "discs": ["us", "eu", "jp"],
            "forms": {"00100100": {"in": ["a0", "f12"], "out": ""}, "00100400": {"in": [], "out": ""}, "00100C00": {"in": ["a0"], "out": "v0"}},
            "calls_only": ["00100C00"], "may_be_missing": ["00100400"]})

    def test_a_folder_for_each_version(self):
        """Where the versions differ. What an earlier build has left goes."""
        same = self.HEAD + "AE3_WRAP(void, Player_jump, (Player *player, f32 power)) { AE3_NEXT(Player_jump)(player, power); }"
        folder, made, _ = self.built("two", {"source/old.cpp": same, "source/main.cpp": same.replace("jump", "speed").replace("void", "f32").replace(", f32 power", "").replace(", power", "")
                                             .replace("{ ", "{ return ")})
        self.assertEqual(set(made), {"old.o", "main.o", "needs.json"})
        (folder / "source/old.cpp").unlink()
        (folder / "source/main.cpp").write_text(self.HEAD + """
#ifdef VERSION_SCES_53642
AE3_WRAP(s32, addChips, (s32 count, s32 quiet)) { return AE3_NEXT(addChips)(count * 2, quiet); }
#else
AE3_WRAP(s32, addChips, (s32 count)) { return AE3_NEXT(addChips)(count * 2); }
#endif""", encoding="utf-8")
        printed, _ = self.run_kit("build", "two")
        self.assertIn("code/SCUS_975.01/main.o, code/SCUS_975.01/needs.json, code/SCES_536.42/main.o", printed)
        self.assertEqual(sorted(path.relative_to(folder / "code").as_posix() for path in (folder / "code").rglob("*.*") if path.is_file()),
                         sorted(f"{version}/{name}" for version in ("SCUS_975.01", "SCES_536.42", "SCPS_150.96") for name in ("main.o", "needs.json")))
        for version, short, given in (("SCUS_975.01", "us", ["a0"]), ("SCES_536.42", "eu", ["a0", "a1"]), ("SCPS_150.96", "jp", ["a0"])):
            needs = json.loads((folder / "code" / version / "needs.json").read_text(encoding="utf-8"))
            self.assertEqual((needs["discs"], needs["forms"]), ([short], {"00100300": {"in": given, "out": "v0"}}))
        (folder / "source/main.cpp").write_text(same, encoding="utf-8")
        self.run_kit("build", "two")
        self.assertEqual(sorted(path.name for path in (folder / "code").iterdir()), ["main.o", "needs.json"])

    def test_a_full_drive(self):
        """All of it or nothing: half of a mod would run too, with one new object beside an old one."""
        source = '#include "ae3_mod.h"\nAE3_ON(%s, (void)) { ae3_log("a"); }\n'
        folder, made, _ = self.built("full", {"source/a.c": source % "start", "source/b.c": source % "step"})
        for name in "ab":
            (folder / f"source/{name}.c").write_text("#define AE3_EXACT\n" + (source % "input").replace("input", {"a": "input", "b": "before_picture"}[name]), encoding="utf-8")
        writes = []

        def write(path, data):
            if "code" in path.parts:
                writes.append(path.name)
            if len(writes) == 5:
                raise OSError(errno.ENOSPC, "No space left on device", str(path))
            return real(path, data)
        real = Path.write_bytes
        with mock.patch.object(Path, "write_bytes", write):
            printed, code = self.run_kit("build", "full")
        self.assertEqual((len(writes), code), (5, 1))
        self.assertIn("There is no room left on the drive for ", printed)
        self.assertEqual({path.relative_to(folder / "code").as_posix(): path.read_bytes() for path in (folder / "code").rglob("*") if path.is_file()}, made)
        self.assertEqual([path for path in (folder / "code").iterdir() if path.is_dir()], [])
        self.assertEqual(self.run_kit("build", "full")[1], 0)
        self.assertEqual(sorted(path.name for path in (folder / "code").iterdir()), ["SCES_536.42", "SCPS_150.96", "SCUS_975.01"])

    def test_a_file_in_another_program(self):
        """Everything is written, and then Windows does not let go of an old file. Without needs.json the port leaves the mod out until it is built again."""
        source = '#include "ae3_mod.h"\nAE3_ON(%s, (void)) { ae3_log("a"); }\n'
        folder, _, _ = self.built("held", {"source/a.c": source % "start", "source/b.c": source % "step"})
        for name, moment in (("a", "input"), ("b", "before_picture")):
            (folder / f"source/{name}.c").write_text(source % moment, encoding="utf-8")
        real, renamed = Path.replace, []

        def replace(path, target):
            renamed.append(Path(target).name)
            if len(renamed) == 2:
                raise PermissionError(errno.EACCES, "Access is denied", str(target))
            return real(path, target)
        with mock.patch.object(Path, "replace", replace):
            printed, code = self.run_kit("build", "held")
        self.assertEqual((code, len(renamed)), (1, 2))
        self.assertIn("Is it open in another program?", printed)
        self.assertEqual(sorted(path.name for path in (folder / "code").iterdir()), ["a.o", "b.o"])
        self.assertEqual(self.run_kit("build", "held")[1], 0)
        self.assertEqual(sorted(path.name for path in (folder / "code").iterdir()), ["a.o", "b.o", "needs.json"])

    def test_only_for_some_discs(self):
        _, made, printed = self.built("american", {"source/main.c": '#include "ae3_mod.h"\nAE3_WRAP(void, drawRadar, (void)) { AE3_NEXT(drawRadar)(); }'}, discs=["us", "eu"])
        self.assertEqual(json.loads(made["needs.json"])["discs"], ["us", "eu"])
        self.assertIn("built for the American and European versions", printed)

    def test_exact_form(self):
        """Its objects name addresses of their version."""
        source = '#define AE3_EXACT\n' + self.HEAD + """
AE3_WRAP(Vector, Player_place, (Player *player)) { Vector at = AE3_NEXT(Player_place)(player); at.x += 1; return at; }
AE3_WRAP(void, func_00100B00, (s32 door)) { AE3_NEXT(func_00100B00)(door); }
AE3_WRAP_IF_THERE(void, drawRadar, (void)) { AE3_NEXT(drawRadar)(); }
#ifdef VERSION_SCPS_15096
AE3_WRAP(void, func_JP_00100F60, (void)) { AE3_NEXT(func_JP_00100F60)(); }
#endif
AE3_ON(step, (void)) { ae3_log("%d", isOpen(1)); }"""
        _, made, _ = self.built("exact", {"source/main.cpp": source})
        for version, away in (("SCUS_975.01", 0), ("SCES_536.42", 0x40), ("SCPS_150.96", -0x20)):
            symbols = [s for s in elf.symbols(made[f"{version}/main.o"]) if s.name]
            own = {s.name for s in symbols if s.section and s.binding != "local"}
            taken = {0x00100500, 0x00100B00} | ({0x00100400} if away != -0x20 else {0x00100F60 + 0x20})
            self.assertEqual({name for name in own if name.startswith("f_")}, {f"f_{address + away:08X}" for address in taken}, version)
            asked = {s.name for s in symbols if not s.section}
            self.assertLessEqual({"ae3_log", "ee_add_s", f"c_{0x00100C00 + away:08X}", "ae3_next_func_00100500", "ae3_next_func_00100B00"}, asked, version)
            forms = json.loads(made[f"{version}/needs.json"])["forms"]
            self.assertEqual(set(forms), {"00100500", "00100B00", "00100C00", "func_JP_00100F60" if away == -0x20 else "00100400"}, version)

    def test_c_stays_c(self):
        """Also in a file whose ending somebody has written with a capital: class is only a word there."""
        for form in ("", "#define AE3_EXACT\n"):
            self.built("words", {"source/MAIN.C": form + '#include "ae3_mod.h"\nAE3_ON(step, (void)) { s32 class = ae3_field(); ae3_log("%d", class); }'})

    def test_header_files_of_the_mod(self):
        """They lie beside the sources. One that is gone, or that another mod has, is not found, also if an earlier build had it."""
        for form in ("", "#define AE3_EXACT\n"):
            source = form + '#include "ae3_mod.h"\n#include "tools/words.h"\n#include "table.inc"\nAE3_ON(step, (void)) { ae3_log(WORDS, table[1]); }\n'
            files = {"source/main.cpp": source, "source/tools/words.h": '#define WORDS "%d"\n', "source/table.inc": "static const s32 table[] = { 1, 2 };\n"}
            folder, _, _ = self.built("whole", files)
            (folder / "source/tools/words.h").unlink()
            self.make_mod("other", {"source/main.cpp": source.replace("tools/words", "own words")})
            for id_, line, missing in (("whole", 3, "tools/words.h"), ("other", 3, "own words.h")):
                printed, code = self.run_kit("build", id_)
                self.assertEqual((printed.split("\n")[:2], code), ([f'source/main.cpp, line {line - (not form)}: There is no header file "{missing}".',
                                 "    Your own ones lie beside this file, and those of the game in modkit/decompilation/include."], 1))
        for form, code in (("", 0), ("#define AE3_EXACT\n", 1)):  # the exact form works with a copy of source, and that has nothing but header files
            self.make_mod("table", {"source/MAIN.C": form + '#include "ae3_mod.h"\n#include "a/TABLE.INL"\n#include "a/table.dat"\nAE3_ON(step, (void)) { ae3_log("%d", a[ae3_field() & 1] + b); }\n',
                                    "source/a/TABLE.INL": "static const s32 a[] = { 1, 2 };\n", "source/a/table.dat": "static s32 b;\n"})
            self.assertEqual(self.run_kit("build", "table"), (
                "source/MAIN.C, line 4: The exact form does not see \"a/table.dat\": it takes along only files that end in .h, .hpp, .inc and .inl.\n    Give this one such an ending.\n\n"
                "table is not built: 1 mistake." if form else "table is built for the American, European and Japanese versions: code/MAIN.o, code/needs.json", code))

    def test_nothing_says_where_it_was_made(self):
        """The same source in another folder gives the same bytes, and no path is in them."""
        source = self.HEAD + 'AE3_ON(step, (void)) { ae3_log("%s %s", __FILE__, "ö"); }'
        folder, first, _ = self.built("here", {"source/main.cpp": source, "source/exact.cpp": "#define AE3_EXACT\n" + source.replace("step", "start")})
        with tempfile.TemporaryDirectory() as other:
            shutil.copytree(folder, Path(other) / "somewhere else")
            shutil.rmtree(Path(other) / "somewhere else/code")
            self.assertEqual(self.run_kit("build", Path(other) / "somewhere else")[1], 0)
            self.assertEqual({name: (Path(other) / "somewhere else/code" / name).read_bytes() for name in first}, first)
        self.assertEqual(len(first), 9)
        for data in first.values():
            self.assertNotIn(self.kit.top.name.encode(), data)
            self.assertIsNone(re.search(rb"[A-Za-z]:[\\/]", data))


class Compiler(Case):
    def test_not_there(self):
        self.make_mod("code", {"source/main.c": ""})
        with mock.patch.object(building.toolchain, "version", side_effect=SystemExit("no clang")):
            printed, code = self.run_kit("build", "code")
        self.assertEqual(code, 1)
        self.assertIn("clang is not here", printed)
        self.assertIn("winget install LLVM.LLVM", printed)

    def test_another_version(self):
        self.make_mod("code", {"source/main.c": "#define AE3_EXACT\n"})
        for line, words in (("clang version 18.1.8", "This is clang version 18.1.8. The kit needs LLVM 23."),
                            ("clang version 22.1.0", "source/main.c is in the exact form, which is made with LLVM 23 only. This is clang version 22.1.0.")):
            with mock.patch.object(building.toolchain, "version", return_value=line):
                self.assertIn(words, self.run_kit("build", "code")[0])

    def test_nothing_to_build(self):
        for id_, files, more in (("pictures", {}, ""), ("python", {"source/a/main.py": ""}, " The name of source/a/main.py ends in .py."),
                                 ("text", {"source/main.c.txt": ""}, " The name of source/main.c.txt ends in .txt. The Explorer shows the whole names when File name extensions is "
                                                                     "switched on there, under View.")):
            self.make_mod(id_, files)
            self.assertEqual(self.run_kit("build", id_), (f"{id_} has no program code (a folder source with .c or .cpp files), so there is nothing to build.{more}", 0))


if __name__ == "__main__":
    unittest.main()
