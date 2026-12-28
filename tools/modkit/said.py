"""What clang says about a source, in the words of the kit: where it is, what is wrong, and what to write instead if the kit knows it."""
import dataclasses
import difflib
import functools
import os.path
import re
import typing
import unicodedata

from gamebuild import agree, alone
from gamebuild.agree import Finding

from .kit import listed, shown as windows
from .slips import (A_POWER, A_TYPE, FOR_NUMBERS, FOR_PRINTF, IN_A_MOD, IN_PLAIN_WORDS, OF_OTHERS, ONLY_IN_CPP, SIGN_OF_OTHERS, SIGNS_OF_OTHERS, STRAIGHT_ONES,
                    TWO_TEXTS, WRITES)

# How clang writes
HEAD = re.compile(r"^((?:[A-Za-z]:)?[^:\n]*):(\d+):(\d+): (fatal error|error|warning|note): (.*?)(?: \[(-W[\w#-]+)(?:,[^\]]*)?\])?$")
INCLUDED = re.compile(r"^In file included from ((?:[A-Za-z]:)?[^:\n]*):(\d+)[:,]$")
EXCERPT = re.compile(r"^\s*\d* \| ")
SPELLING = re.compile(r"; did you mean '([\w:]+)'\?$")
NO_NAME = re.compile(r"^(?:use of undeclared identifier|call to undeclared function|no member named|use of undeclared label) '([\w:]+)'")
NO_TYPE = re.compile(r"^(?:unknown type name|must use '\w+' tag to refer to type|no type named|incomplete type) '([\w:]+)'")
NO_FILE = re.compile(r"^'([^']+)' file not found")
OTHER_TYPES = re.compile(r"^(?:conflicting types for '(\w+)'|functions that differ only in their return type"
                         r"|declaration of '(\w+)' has a different language linkage|static declaration of '(\w+)' follows non-static declaration)")
# The compiler has not understood the line itself
MISREAD = re.compile(r"^(?:expected|unexpected|extraneous|unknown type name|type specifier missing|a type specifier|argument may not have"
                     r"|a parameter list without types|parameter '\w+' was not declared|function definition is not allowed here"
                     r"|function declared in block scope)")
NOT_SAID = re.compile(r"causes a section type conflict"  # by a macro of ae3_mod.h, behind another mistake in the same line
                      r"|^illegal character encoding"  # building.py has a word about that itself, for both forms of a source
                      r"|^comparison between two arrays")  # and about two texts there is a better one in the same place
CALLS_ITSELF = "all paths through this function will call itself"
NO_RETURN = re.compile(r"^non-void function (?:'?\w+'? )?(?:does not|should) return a value")
DOES_NOTHING = "expression result unused"
NOT_VIABLE = re.compile(r"^no matching function for call to '(\w+)'"), "candidate function not viable: "
NO_MEMBER = re.compile(r"^no member named '(\w+)' in '(?:(?:struct|class|union) )?(\w+)'(?:; did you mean '(\w+)'\?)?$")
MADE_TWICE = re.compile(r"^redefinition of '(\w+)'$")
TWICE = re.compile(r"^redefinition of 'ae3_(next|row|own|on)_(\w+)'")
IN_A_MACRO = re.compile(r"'ae3_(on|next|own)_(\w+)'"), {"on": "AE3_ON({}, ...)", "next": "AE3_NEXT({})", "own": "{}"}
TYPE_IN_A_MACRO = re.compile(r"'typeof \(_Generic\(.*?\)\)' \(aka '([^']*)'\)")  # what AE3_WHOLE makes of the maker's type
RESULT_IN_A_MACRO = re.compile(r"ae3_result<([^<>]*)>::in_a_register")
OF_THE_PS2 = re.compile(r"unknown register name|mips|m2c_ee_")
NO_END = "unterminated /* comment"
ONLY_WHOLE = ("%", "^", "&", "|", "<<", ">>", "%=", "^=", "&=", "|=", "<<=", ">>=")  # signs of C that cannot calculate with an f32
IS_CPP = "that is C++"
OUTSIDE = re.compile(r"^expected (?:identifier or '\('|unqualified-id)$|^\w+ loop outside of a function")

# How a source is written
NOT_CODE = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'|//[^\n]*|/\*.*?(?:\*/|\Z)', re.S)  # texts, single letters and comments
OF_A_TEXT = re.compile("[\u2018-\u201f\u00ab\u00bb]")  # the quotation marks of programs for texts and of web pages
A_COMMA = re.compile(r"=[^,();]*?(\d+),(\d+)f?\s*;")  # speed = 4,2;
# The name that a line gives to a variable
A_NAME = re.compile(r"^\s*(?:(?:static|const|extern)\s+)*(?:[suf]\d+|int|float|char|bool)\s+\**\s*(\w+(?:-\w+)*)\s*(?:[=;,\[]|$)")
MACRO = re.compile(r"\bAE3_\w+\s*\([^,()]*,\s*(\w+)")
HEAD_OF_A_FUNCTION = re.compile(r"\b(AE3_(?:WRAP_IF_THERE|WRAP|REPLACE|ON))\s*(?=\()")
STATEMENT = re.compile(r"^\s*(?!AE3_)\w+(?:\[[^\]]*\])?\s*(?:\(.*\)|=[^=].*)\s*;")  # ae3_log("hello"); or chips = 5;
DEFINES = re.compile(r"\b(?:struct|class|union|enum)\s+(\w+)\s*(?:final\s*)?(?::[^;{]*)?\{|\}\s*(\w+)\s*;|\btypedef\s+[^;{}]*?\b(\w+)\s*;", re.S)
DIRECTIVES = ("include", "define", "undef", "if", "ifdef", "ifndef", "else", "elif", "endif")
OF_C = ("if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "return", "static", "const", "extern", "typedef", "sizeof",
        "void", "char", "int", "unsigned", "float", "double", "struct", "enum", "f32", "f64", *(f"{sign}{bits}" for sign in "su" for bits in (8, 16, 32, 64)))
MACROS = re.compile(r"(?m)^#define (AE3_\w+)(?=\()|\b(AE3_(?:EXACT|US|EU|JP|ALWAYS))\b")  # of ae3_mod.h,
INSIDE_OF_IT = {"AE3_ROW", "AE3_WHOLE", "AE3_FILLS_ALL"}  # and what only itself needs

A_TYPE_OF_THE_GAME = "If it is a type from a source of the game, describe it here, or use void * in place of a pointer to it."


class Message(typing.NamedTuple):
    """One thing that clang has said."""
    path: str  # seen from the folder of the mod, or include/... for a header file of the kit
    line: int
    column: int
    kind: str
    text: str
    option: str  # -Wint-conversion: what switches it off, or None
    above: tuple  # the line of the maker's file that has asked for the header file in which this is, or None
    excerpt: list  # the line of the source, and the mark below it
    notes: list  # Messages that belong to it

    def answer(self, what, way_out="", stops=True):
        """What the kit says about the same place."""
        return Finding(self.path, self.line, what, way_out, stops)

    @property
    def shown(self):
        return "\n".join(self.excerpt[:2])

    @property
    def readable(self):
        """The text without the names that ae3_mod.h makes inside."""
        inside, names = IN_A_MACRO
        return inside.sub(lambda match: names[match[1]].format(match[2]), RESULT_IN_A_MACRO.sub(r"\1", TYPE_IN_A_MACRO.sub(r"'\1'", self.text)))

    @property
    def is_cpp(self):
        return self.path.lower().endswith(".cpp")


def bare(text):
    """The same lines without their texts and comments."""
    return NOT_CODE.sub(lambda match: "\n" * match[0].count("\n"), text)


class Source:
    """A file of the maker: as it is, and `bare`, which is the same without its texts and comments."""

    def __init__(self, file):
        self.text = file.read_text(encoding="utf-8", errors="replace") if file.is_file() else ""
        self.bare = bare(self.text)

    def line(self, number):
        """(the line, the same line bare)"""
        return tuple(lines[number - 1] if number <= len(lines) else "" for lines in (self.text.split("\n"), self.bare.split("\n")))

    def is_hook(self, line, column):
        """Does the { at this place belong to AE3_WRAP or one of its sisters?"""
        *above, last = self.text.split("\n")[:line]
        return HEAD_OF_A_FUNCTION.search(re.split("[;{}]", "\n".join([*above, last[:column - 1]]))[-1]) is not None

    def head_above(self, number):
        """The line in which the function around this line begins: the last one that is not indented."""
        return next((line for line in reversed(self.bare.split("\n")[:number]) if re.match(r"[A-Za-z_]", line)), "")

    def struct_above(self, number):
        """The line above this one with the } of a struct or a class, if nothing stands between the two. C++ misses its ; only where the next thing begins."""
        above = "\n".join(self.bare.split("\n")[:number - 1]).rstrip()
        at, depth = len(above), 0
        while at and (depth or at == len(above)):  # backwards to the { that belongs to it
            at -= 1
            depth += (above[at] == "}") - (above[at] == "{")
        is_struct = above.endswith("}") and re.search(r"\b(?:struct|class|union|enum)\b[^()]*$", re.split("[;{}]", above[:at])[-1])
        return above.count("\n") + 1 if is_struct else None

    def makes(self, name):
        """Has the file something of its own with this name?"""
        return re.search(rf"(?:\b(?:void|[suf]\d+|int|char|float|bool|define)\s+|\*\s*){name}\b", self.bare) is not None

    def defines(self, function):
        """(the line in which this function begins, its head), or None"""
        match = re.search(rf"(?m)^(\w[^(){{}};=\n]*\b{function}\s*\([^(){{}};]*\))\s*\{{", self.bare)
        return match and (self.bare.count("\n", 0, match.start()) + 1, " ".join(match[1].split()))


class Words:
    def __init__(self, kit, release):
        self.kit, self.game, self.agreement = kit, kit.game(release), kit.agreement(release)
        self.include = kit.tree / "include"

    @functools.cached_property
    def headers(self):
        """{path below include/: text}"""
        return {p.relative_to(self.include).as_posix(): p.read_text(encoding="utf-8", errors="replace") for p in sorted(self.include.rglob("*.h"))}

    @functools.cached_property
    def types(self):
        """{name of a type: header files that describe it}"""
        found = {}
        for name, text in self.headers.items():
            for match in DEFINES.finditer(text):
                found.setdefault(match[1] or match[2] or match[3], []).append(name)
        return found

    @functools.cached_property
    def interface(self):
        """The names in ae3_mod.h that a maker uses."""
        macros = MACROS.findall((self.kit.include / "ae3_mod.h").read_text(encoding="utf-8"))
        return {*self.kit.services, *(a or b for a, b in macros)} - INSIDE_OF_IT

    # What the compiler has written

    def read(self, messages, folder):
        """The errors and warnings in it, as Messages. folder: the one in which the compiler ran, seen from the folder of the mod."""
        result, above, is_first = [], None, True
        for line in messages.split("\n"):
            if match := HEAD.match(line):
                message = Message(self.path(match[1], folder), int(match[2]), int(match[3]), match[4], match[5], match[6], above, [], [])
                (result[-1].notes if match[4] == "note" and result else result).append(message)
                is_first = True
            elif match := INCLUDED.match(line):  # clang writes these lines only once for all that is wrong in one header file
                above, is_first = (self.path(match[1], folder), int(match[2])) if is_first else above, False
            elif result and EXCERPT.match(line):
                (result[-1].notes or result)[-1].excerpt.append(line)
        return result

    def path(self, text, folder):
        text = text.replace("\\", "/")
        if re.match(r"^(?:[A-Za-z]:|/)", text):
            parts = text.split("/include/")
            return "include/" + parts[-1] if len(parts) > 1 else text
        return os.path.normpath(os.path.join(folder, text)).replace("\\", "/")

    def findings(self, messages, folder, root, only_doubts=False):
        """What the compiler said, as Findings, without all that only follows from another mistake. root: the folder of the mod. only_doubts: it has built the
        file, so nothing here can stop the mod (Unit.doubts of gamebuild/alone.py)."""
        found, plain, still_open, is_lost = [], {}, None, False  # plain: {place: the one sentence that says it all}. still_open: the one about a { without a }
        sources, bad_headers, before = {}, set(), None
        missing = set()  # names of which something has been said already
        misread, words = set(), {}  # lines that the compiler has not understood, and {word in one of them: its line}
        for message in self.read(messages, folder):
            path, line, text = message.path, message.line, message.text
            place = path, line
            if NOT_SAID.search(text) or only_doubts and not (message.option and path.startswith("source/")):
                continue
            if path.startswith("include/") and message.above:  # one word about each header file is enough
                if message.above not in bad_headers:
                    found.append(self.bad_header(message))
                bad_headers.add(message.above)
                continue
            if before and before[:3] == message[:3] and not message.excerpt:  # clang shows a place only once
                if before.kind != "warning":
                    continue
                message.excerpt.extend(before.excerpt)
            before = message
            if name := NO_NAME.match(text):
                if name[1] in missing or words.get(name[1], line) < line:
                    continue
                # "Player *player;" in C, and nobody has described Player: then clang takes it for a calculation and misses player as well
                missing.update(re.findall(rf"\b{re.escape(name[1])}[\s*]+(\w+)\s*[=;,\[]", "\n".join(message.excerpt)))
            if (match := OTHER_TYPES.match(text)) and match[match.lastindex or 0] in missing:
                continue
            if MISREAD.match(text):
                misread.add(place)
                for word in re.findall(r"\w+", message.shown.partition("|")[2]):
                    words.setdefault(word, line)
            if path not in sources:
                sources[path] = Source(root / path)
            source = sources[path]
            theirs, own = message.shown.partition("\n")[0].partition(" | ")[2], source.line(line)[0]
            if theirs != own.expandtabs(8) and own.isprintable() and path.startswith("source/") and message.excerpt:
                message.excerpt[:] = [f"{line:>5} | {own}"]  # the exact form reads a copy, in which gamebuild has written the numbers in another way
            if text == CALLS_ITSELF and source.is_hook(line, message.column):  # agree.py says that too, with the line of the call
                continue
            is_lost = is_lost or text.startswith("extraneous closing brace")
            if text == "expected '}'" and (begin := next((note.line for note in message.notes if note.text.startswith("to match this")), None)):
                still_open = Finding(path, begin, "The { of this line is still open at the end of the file, so a } is missing.",
                                     "Look for it in what begins here.")
                continue
            # The first one is a mistake in the usual form, too. And nobody wants a text without its first letters.
            is_mistake = message.kind != "warning" or message.option in ("-Wint-conversion", "-Wstring-plus-int")
            if sentence := is_mistake and path.startswith("source/") and self.plainly(message, source):
                if re.match(r"\s*(?:#|include\b)", source.line(line)[0]) or IS_CPP in sentence.text or text == NO_END:
                    return [sentence]  # all that the compiler says about the lines below comes from it
                plain.setdefault(place, sentence)
            if text.startswith("expected") and any(
                    other.stops and other.path == path and (other.line == line or text == "expected statement") for other in found):
                continue  # it had to guess how the line goes on, or where the brackets above end
            finding = self.one(message, source, folder, root)
            if name and not text.startswith("no member") and not finding.way_out.startswith("Did you mean"):
                missing.add(name[1])  # one line above is the way out for all places below
            found.append(finding)
        found = [plain.get((finding.path, finding.line), finding) for finding in found]
        if still_open:
            bare = sources[still_open.path].bare
            if bare.count("{") > bare.count("}") or not any(finding.stops for finding in found):  # otherwise something else has led the compiler astray
                found.append(still_open)
        if still_open or is_lost:  # behind the first mistake it takes functions for a part of the one above, or their lines for something outside
            first = min(finding.line for finding in found if finding.stops)
            found = [finding for finding in found if finding is still_open or finding.line <= first or (finding.path, finding.line) not in misread]
        if only_doubts:
            found = [dataclasses.replace(finding, stops=False) for finding in found]
        wrong, once = {finding.path for finding in found if finding.stops}, {}
        for finding in found:
            if finding.stops or finding.path not in wrong:  # mostly a warning beside a mistake comes from it
                # and a second one with the same words says nothing new about a line: a damaged file can have hundreds of zeros at its end
                once.setdefault((finding.path, finding.line, finding.text), finding)
        return list(once.values())

    # Slips

    def plainly(self, message, source):
        """One sentence in place of everything that the compiler says about a line, if the line itself shows what is wrong. It says up to four things
        about a comma that is not there, and none of them is that. None: it is not one of these slips."""
        line = source.line(message.line)
        return next(filter(None, (look(message, source, *line) for look in (self.odd_sign, self.around_a_macro, self.odd_word, self.odd_form))), None)

    def odd_sign(self, message, source, here, bare):
        """Quotation marks, comments, and signs that C does not have. here: the line. bare: the same without its texts and comments."""
        text, answer = message.text, message.answer
        if text.endswith("to a string does not append to the string"):
            return answer("This does not put the number behind the text.", "In a text for ae3_log " + FOR_NUMBERS)
        if OF_A_TEXT.search(bare):
            return answer("These are the quotation marks of a text, and a program needs the straight ones.", STRAIGHT_ONES)
        if odd := next((sign for sign in bare if sign in "$@`" or ord(sign) > 127 and sign != "\ufffd" and unicodedata.category(sign)[0] in "PS"), None):
            if ord(odd) < 128:
                return answer(f"{odd} is none of the signs of C.", "Names begin with a letter.")
            return answer(f'"{odd}" is none of the signs of C. It comes from a web page or a program for texts.', "Type the one of the keyboard in its place"
                          + (": -" if unicodedata.category(odd) == "Pd" or odd == "\u2212" else "."))
        if text == NO_END:
            return answer("This comment has no end.", "It ends with */. For a single line // is enough.")
        if text.startswith('expected "FILENAME"'):
            return answer("The name of a header file stands in quotation marks.", 'It looks like this: #include "ae3_mod.h"')
        if '"' in bare:
            return answer("A quotation mark is missing: a text in this line has no end.", here.strip())
        if re.search(r"'[^'\d][^']+'", bare):  # and not 1'000'000, which is C++
            return answer('A text needs quotation marks of this kind: ". This one is only for a single letter: \'.', STRAIGHT_ONES)
        if comment := re.match(r"\s*(--|/(?![/*]))[^;]*$", here):
            return answer("A comment begins with // in C.", f"Write {here.strip().replace(comment[1], '//', 1)}")
        return None

    def around_a_macro(self, message, source, here, bare):
        """What stands in the brackets of AE3_WRAP and its sisters."""
        text, answer = message.text, message.answer
        if "function-like macro invocation" in text:
            macro, where = next(((match[1], note.line) for note in message.notes if (match := re.match(r"macro '(\w+)' defined here", note.text))),
                                (None, None))
            what = ("is never closed." if text.startswith("unterminated") else
                    f"has {'fewer' if 'too few' in text else 'more'} parts than it needs. Is there a comma behind each of them?")
            return macro and answer(f"The bracket behind {macro} {what}", f"It looks like this: {self.form_of(macro, here)}" if macro.startswith("AE3_") else
                                    f"Line {where} says what {macro} needs.")
        if (text == "expected unqualified-id" or text.startswith("cannot combine with previous")) and (above := source.struct_above(message.line)):
            return Finding(message.path, above, "A ; is missing at the end of this line.", "Behind the } of a struct or a class stands one.")
        macro = HEAD_OF_A_FUNCTION.search(here)
        if macro and MISREAD.match(text) and macro.start() < message.column <= end_of_brackets(here, macro.end()):
            form = f"It looks like this: {self.form_of(macro[1], here)}"
            if match := NO_TYPE.match(text):
                finding = self.no_type(message, match[1], source)
                return answer(finding.text, form) if finding.way_out in (A_TYPE, A_TYPE_OF_THE_GAME) else None
            return answer(f"The compiler cannot read what stands in the bracket of {macro[1]}.", f"{message.shown}\n{form}")
        return None

    def odd_word(self, message, source, here, bare):
        """Words and signs that C does not have, or not in this place."""
        path, text, answer = message.path, message.text, message.answer
        if text.startswith("invalid preprocessing directive"):
            word = re.match(r"\s*#\s*(\w*)", here)[1]
            near = agree.close_to(word, DIRECTIVES)
            return answer(f"The compiler does not know what #{word} is.",
                          f"Did you mean #{near[0]}?" if near else "If it is a comment: in C that begins with //.")
        for word in re.findall(r"\b[A-Za-z]\w*3\w*", bare):
            if word not in self.interface and not source.makes(word) and (near := agree.close_to(word, self.interface)):
                return answer(f'There is no "{word}".', f'Did you mean "{near[0]}"?')
        # The one that the compiler names, the one at its mark, and the first one of the line: C takes elif (...) for the call of a function
        words = (NO_NAME.match(text) or NO_TYPE.match(text) or [""] * 2)[1], *(re.match(r"\W*(\w*)", part)[1] for part in (here[message.column - 1:], bare))
        for word in words if not here.lstrip().startswith("#") else ():
            if word in ONLY_IN_CPP and not message.is_cpp and not source.makes(word):
                return answer(f'C has no "{word}", {IS_CPP}.', f"Rename this file to {os.path.splitext(os.path.basename(path))[0]}.cpp.")
            if word in OF_OTHERS and not source.makes(word) and not (message.is_cpp and word in ("and", "or", "not")):
                return answer(f'C has no "{word}".', OF_OTHERS[word])
        if (sign := SIGN_OF_OTHERS.search(bare)) and "template" not in bare:
            return answer(f'C has no "{sign[0]}".', SIGNS_OF_OTHERS[sign[0]])
        if text.startswith("expected") and (call := re.match(r"\W*(\w+)\s*\(", bare)) and (near := self.other_letters(call[1], source)):
            return answer(f'There is no "{call[1]}".', f'Did you mean "{near[0]}"?')  # If (chips > 5)
        if match := re.match(r"\s*(include|define|undef|ifdef|ifndef|elif|endif)\b", here):
            return answer(f"The # in front of {match[1]} is missing.", f"Write #{here.strip()}")
        if (name := A_NAME.match(bare)) and MISREAD.match(text):
            if "-" in name[1]:
                return answer("A name cannot have a - in it.", f"Write {name[1].replace('-', '_')}.")
            if name[1][0].isdecimal():
                return answer("A name cannot begin with a digit.", "Begin it with a letter.")
            if message.is_cpp and name[1] in agree.ONLY_IN_C:
                return answer(f"{name[1]} is a word of C++ itself, so nothing else can be called like it.", f"Write {name[1]}_.")
        return None

    def odd_form(self, message, source, here, bare):
        """Lines that lie in the wrong place, or without what belongs around them."""
        path, line, text, answer = message.path, message.line, message.text, message.answer
        if here.lstrip().startswith("{") and text.startswith(("expected identifier", "expected unqualified-id")):
            above = next((number for number in range(line - 1, 0, -1) if source.line(number)[0].strip()), None)
            if above and source.line(above)[0].rstrip().endswith(";"):
                return Finding(path, above, "The ; at the end of this line does not belong there.", "What a function does stands in { } right behind its head.")
        macro = HEAD_OF_A_FUNCTION.search(here)
        is_behind = macro and message.column >= end_of_brackets(here, macro.end())
        if text.startswith("expected function body") or is_behind and text == "expected ';' after top level declarator":
            return answer("Here a { is missing.", f"What a function does stands in {{ }} right behind its head.\n{message.shown}")
        if text.startswith("extraneous closing brace"):
            return answer("This } is one too many, or a { above it is missing.", message.shown)
        if "type specifier" in text and (head := re.match(r"\s*(\w+)\s*\([^();]*\)\s*(?:\{.*)?$", bare)):
            return answer(f"In front of {head[1]} stands no type: what does this function give back?",
                          f"If it is nothing, write void {head[0].partition('{')[0].strip()}")
        is_line = ("type specifier" in text or text.startswith("redefinition of")) and STATEMENT.match(here)
        if is_line or OUTSIDE.match(text) and re.match(r"\s*(?:if|else|for|while|do|switch|return|break)\b", bare):
            return answer("This stands outside of every function, so nothing would ever do it.",
                          "This file has more } than {. One of them above this line is too many, or a { is missing there."
                          if source.bare.count("}") > source.bare.count("{") else
                          f"Put it into one: AE3_ON(start, (void)) {{ {here.strip() if is_line else '...'} }}")
        if text == "expected expression" and re.match(r"else\b", here[message.column - 1:]):
            return answer("This else has no if in front of it.",
                          "An if without { } has only one line behind it, and a ; right behind its bracket ends it already.")
        for match in re.finditer(r"(?m)^[ \t]*#[ \t]*define[ \t]+(\w+)\b(?:[ \t]*(=)(?!=)|.*;[ \t]*$)", source.bare):
            if MISREAD.match(text) and re.search(rf"\b{match[1]}\b", bare):
                return Finding(path, source.bare.count("\n", 0, match.start()) + 1,
                               f"The {match[2] or '; at the end'} of this line goes wherever {match[1]} stands, also into line {line}.", "Leave it out.")
        if re.search(r"type 'const char \*'|function for call to 'ae3_log'", text) and re.search(r'\bae3_log\s*\(\s*(?!")', here):
            return answer("ae3_log needs a text first.", "It stands between quotation marks, and " + FOR_NUMBERS)
        if re.match(r"\s*(?:const\s+)?(?:[suf]\d+|int|char|float)\s*\**\s*=", bare):
            return answer("Between the type and the = the name is missing.", "It looks like this: s32 chips = 5;")
        if text.startswith("expected ';'") and (rest := re.match(r"\s*(?:(\})|//|/\*|$)", here[message.column - 1:])):
            return answer("A ; is missing here." if rest[1] else "A ; is missing at the end of this line.", message.shown)
        return None

    def in_plain_words(self, message, source):
        """What clang says about one of the commonest slips, mistakes and warnings, or None."""
        text, stops, (here, bare) = message.readable, message.kind != "warning", source.line(message.line)
        if (comma := A_COMMA.search(bare)) and (text == DOES_NOTHING or text.startswith("expected")):
            return message.answer("A number has no comma in C.", f"Write {comma[1]}.{comma[2]}"
                                  + (f", or {comma[1]}{comma[2]} if it is a whole one" if len(comma[2]) == 3 else ""))
        if text == DOES_NOTHING:
            name = re.match(r"\w*", here[message.column - 1:])[0]
            is_function = self.game.address(name) in self.game.functions or name in self.kit.services or name and source.defines(name)
            return message.answer("This does nothing.", f"A call has brackets: {name}();" if is_function else message.shown, stops)
        if NO_RETURN.match(text):
            head = source.head_above(message.line)
            name = MACRO.search(head)
            return message.answer(f"{name[1] if name else 'This function'} gives something back, and here it can end without a return.",
                                  "Whoever has called it goes on with a random number then."
                                  + (f" Mostly this is missing: return AE3_NEXT({name[1]})(...);" if name and "AE3_WRAP" in head else ""), stops)
        call, why = NOT_VIABLE
        if (match := call.match(text)) and (note := next((note for note in message.notes if note.text.startswith(why)), None)):
            reason = note.readable.removeprefix(why)
            return (self.in_plain_words(message._replace(text=reason), source)
                    or message.answer(f"This call of {match[1]} does not fit. The compiler says: {reason}.", message.shown))
        if match := MADE_TWICE.match(text):
            first = next((note.line for note in message.notes if note.text.startswith("previous definition")), None)
            return message.answer(f"{match[1]} has been made already" + (f", in line {first}." if first else "."),
                                  "To give it another value, leave out the type in front of it." if re.match(rf"{match[1]}\s*=", here[message.column - 1:]) else
                                  "Something new needs another name.")
        if match := NO_MEMBER.match(text):
            theirs = self.types.get(match[2])
            return message.answer(f"{match[2]} has nothing with the name {match[1]}.", f"Did you mean {match[3]}?" if match[3] else
                                  f"What it has stands in {windows(f'modkit/decompilation/include/{theirs[0]}')}." if theirs else message.shown)
        sign = re.match(r"[^\w\s()]*", here[message.column - 1:])[0]
        if text.startswith("invalid operands to binary expression"):
            if len(re.findall(r"'(?:const )?char(?:\[\d+\]| \*)'", text)) == 2 and sign == "+":
                return message.answer("C cannot add two texts.", TWO_TEXTS)
            if sign in ONLY_WHOLE and re.search(r"'(?:f32|f64|float|double)'", text):
                return message.answer(f"{sign} is only for whole numbers, and here is one with a fraction.",
                                      "x * x is x to the power of 2." if sign[0] == "^" else message.shown)
        if text.startswith("indirection requires pointer operand") and re.search(r"[\w)]\s*\*\*\s*[\w(]", bare):
            return message.answer("C has no sign for a power.", A_POWER)
        for said, what, way_out in IN_PLAIN_WORDS:
            if match := said.match(text):
                found = [group for group in match.groups() if group is not None]
                return message.answer(what.format(*found), "\n".join(filter(None, (way_out.format(*found), message.shown))), stops)
        return None

    def form_of(self, macro, line):
        """How a macro of ae3_mod.h is written, with the function that stands in the line."""
        if macro == "AE3_ON":
            moment = next((word for word in re.findall(r"\w+", line) if word in agree.MOMENTS), "step")
            return f"AE3_ON({moment}, ({agree.MOMENTS[moment] or 'void'})) {{ ... }}"
        entry = next((self.game.functions[address] for word in re.findall(r"\w+", line) if (address := self.game.address(word)) in self.game.functions), None)
        head = agree.head(agree.declaration(entry)) if entry else "void, the_function, (void *player, s32 count)"
        return f"AE3_NEXT({head.split(', ')[1]})(...)" if macro == "AE3_NEXT" else f"{macro}({head}) {{ ... }}"

    # One message, one finding

    def one(self, message, source, folder, root):
        path, text, answer = message.path, message.text, message.answer
        macro = next((match[1] for match in map(MACRO.search, message.excerpt) if match), "This function")
        if text.startswith("result of comparison against a string literal"):
            strcmp = self.game.functions.get(self.game.address("strcmp"))
            return answer("This compares where two texts lie, and not what they say.", 'strcmp gives 0 if they are the same: strcmp(name, "seaside_a") == 0.'
                          + (f" Write above: {self.declaration(strcmp, message.is_cpp)}" if strcmp else ""), False)
        if text == CALLS_ITSELF:
            return answer("This function calls itself each time, so it never ends.", message.shown, False)
        if message.kind == "warning":
            return self.in_plain_words(message, source) or answer(f"The compiler warns: {sentence(message.readable)}", message.shown, False)
        if match := TWICE.match(text):
            first = next((note.line for note in message.notes if note.text.startswith("previous definition")), None)
            what = f"AE3_ON({match[2]}, ...) stands" if match[1] == "on" else f"{match[2]} is taken"
            return answer(f"{what} twice in this file" + (f": line {first} as well." if first else "."), "Do both things in one function.")
        if "The game reads a whole register behind this function" in text:
            return answer(f"{macro} gives back less than 32 bits, and in C that does not fill the register that the game reads.",
                          f"Rename the file to {os.path.splitext(os.path.basename(path))[0]}.cpp: in C++ the kit sees to it. Or write the result as s64.")
        if match := NO_FILE.match(text):
            return self.no_file(message, match[1], root)
        if plain := self.in_plain_words(message, source):
            return plain
        if (match := NO_TYPE.match(text)) and "::" not in match[1]:
            return self.no_type(message, match[1], source)
        if (match := NO_NAME.match(text)) and text[:2] != "no":
            return self.no_name(message, match[1], source)
        if (match := OTHER_TYPES.match(text)) and (before := next((note for note in message.notes if note.text.startswith("previous")), None)):
            name = match[match.lastindex] if match.lastindex else macro
            if "implicit" in before.text and source.defines(name):
                return self.further_down(path, before.line, name, source)
            words = next((line.split(" | ", 1)[1].strip() for line in before.excerpt), "")
            return answer(f"{name} has been declared in another way before, in {windows(before.path)}, line {before.line}"
                          + (f": {words}" if words else "."), "Both have to be the same.")
        return answer(f"The compiler says: {sentence(message.readable)}", message.shown)

    @staticmethod
    def further_down(path, line, name, source):
        """A function of the maker that a line above it uses."""
        below, head = source.defines(name)
        return Finding(path, line, f"{name} stands only further down, in line {below}, and the compiler reads from above.",
                       f"Put it above, or write above: {head};")

    @staticmethod
    def bad_header(message):
        name = message.path.removeprefix("include/")
        return Finding(*message.above, f"This header file cannot be used here. The compiler says about line {message.line} of {name}: {message.text}.",
                       "It is written for the PS2 itself. Only the exact form can read it: #define AE3_EXACT as the first line of this file.\n"
                       "Or describe here what you need of it." if OF_THE_PS2.search(message.text) else "Describe here what you need of it, in its place.")

    def no_file(self, message, name, root):
        if ((root / message.path).parent / name).is_file():
            return message.answer(f'The exact form does not see "{name}": it takes along only files that end in {listed(alone.HEADERS)}.',
                                  "Give this one such an ending.")
        own = [p.relative_to(root / "source").as_posix() for p in (root / "source").rglob("*") if p.suffix.lower() in alone.HEADERS]
        near = difflib.get_close_matches(name, ["ae3_mod.h", *self.headers, *own], 1, 0.6) or [h for h in self.headers if h.endswith("/" + name)]
        return message.answer(f'There is no header file "{name}".', f'Did you mean "{near[0]}"?' if near else
                              "Your own ones lie beside this file, and those of the game in modkit\\decompilation\\include.")

    @staticmethod
    def other_letters(name, source):
        """The same word with other capitals, if C or the file itself has it: [word], or nothing."""
        return [word for word in (*OF_C, *re.findall(r"\w+", source.bare)) if word != name and word.lower() == name.lower()][:1]

    def no_type(self, message, name, source):
        answer, where = message.answer, self.types.get(name)
        if tag := re.match(r"must use '(\w+)' tag", message.text):
            return answer(f"In C the word {tag[1]} belongs to the name of this type.", f"Write {tag[1]} {name}.")
        if where:
            header = "ae3_mod.h" if "common.h" in where else min(where, key=lambda name: (not name.startswith("game/"), len(name)))  # it brings that one
            more = " That is C++, so the name of this file has to end in .cpp." if not message.is_cpp and self.kit.is_only_cpp(header) else ""
            return answer(f'Nobody has told this file what "{name}" is.', f'Write #include "{header}" above.{more}')
        if near := self.other_letters(name, source) or difflib.get_close_matches(name, OF_C, 1, 0.8):
            return answer(f'There is no "{name}".', f'Did you mean "{near[0]}"?')
        near = difflib.get_close_matches(name, self.types, 1, 0.8)
        return answer(f'Nobody has told this file what "{name}" is.',
                      f'Did you mean "{near[0]}", from "{self.types[near[0]][0]}"?' if near else A_TYPE if name.islower() else A_TYPE_OF_THE_GAME)

    def no_name(self, message, name, source):
        answer = message.answer
        if name in IN_A_MOD:
            return answer(f'A mod has no "{name}": that comes from a header file of C.', f"Write {IN_A_MOD[name]} for it.")
        if name in WRITES:
            return answer(*FOR_PRINTF)
        if name == "std":
            return answer("A mod has no library of C++, so there is no std::.",
                          "A text is const char *, and several things of one kind are an array: s32 heights[4];")
        if name.startswith(agree.NEXT):
            return agree.not_gone_around(message.path, message.line, name)
        if macro := next((macro for macro in ("AE3_WRAP_IF_THERE", "AE3_WRAP", "AE3_REPLACE", "AE3_NEXT", "AE3_ON") if name.startswith(macro)), None):
            return answer(f"A bracket has to follow behind {macro}.", f"It looks like this: {self.form_of(macro, source.line(message.line)[0])}")
        if name in self.types:  # in C the name of a type that nobody has described looks like that of a variable
            return self.no_type(message, name, source)
        if name == agree.ROOT:
            return answer(f"The compiler does not know yet how {name} is called.",
                          "Write above: " + ('extern "C" ' if message.is_cpp else "") + f"f32 {name}(f32 x);")
        if source.defines(name):
            return self.further_down(message.path, message.line, name, source)
        for game in (self.game, self.agreement.base):  # what only the American version has can be declared everywhere. The next build says where it is missing
            address = game.address(name)
            if address in game.functions:
                return answer(f"The compiler does not know yet how {name} is called.",
                              "Write above: " + self.declaration(game.functions[address], message.is_cpp, name))
            if address is not None:
                return answer(f"The compiler does not know yet what {name} is.", variable_line(name, game.known["variables"].get(name), message.shown))
        spelling = SPELLING.search(message.text)
        near = self.other_letters(name, source) or ([spelling[1]] if spelling else None)
        if len(name) > 4:  # a short name always looks like something
            near = near or self.agreement.like(name)
        near = near or difflib.get_close_matches(name, [agree.ROOT, *self.types], 1, 0.8)
        if near:
            return answer(f'There is no "{name}".', f'Did you mean "{near[0]}"?')
        bare = source.line(message.line)[1]
        if (call := re.search(rf"\b(ae3_\w+)\s*\(\s*{name}\b", bare)) and self.kit.services.get(call[1]):
            return answer(f'There is no "{name}".', f'If it is not a variable, it needs quotation marks: {call[1]}("{name}")')
        own = f"\nIf it is to be a variable of your own, write above: s32 {name}; for a whole number, or f32 {name}; for one with a fraction."
        return answer(f'There is no "{name}".',
                      "Neither this file nor the game has it. The command find looks names up." + ("" if re.search(rf"\b{name}\s*\(", bare) else own))

    def declaration(self, entry, is_cpp, name=None):
        """The line that makes a function of the game known: a header file, or the declaration itself."""
        if header := self.kit.header_for(entry):
            return f'#include "{header}"'
        return ('extern "C" ' if is_cpp else "") + agree.declaration(entry, name) + ";"


def sentence(text):
    return text if text.endswith("?") else text + "."


def end_of_brackets(line, begin):
    """The column behind the bracket that closes the one at `begin`, or the end of the line."""
    depth = 0
    for at in range(begin, len(line)):
        depth += (line[at] == "(") - (line[at] == ")")
        if not depth:
            return at + 1
    return len(line) + 1


def variable_line(name, entry, excerpt=""):
    """Write above: extern f32 D_0063548C;"""
    match = re.fullmatch(r"([\w\s]+?)\s*(\**)((?:\[\w*\])*)", entry["type"]) if entry else None
    if match and set(match[1].split()) <= agree.PLAIN_WORDS and match[1] != "void":
        return f"Write above: extern {match[1]} {match[2]}{name}{match[3]};"
    if match and match[2]:
        return f"Write above: extern void {match[2]}{name}{match[3]};"
    if re.search(rf"\b{name}\s*(?:\[|\+)|&\s*{name}\b", excerpt):  # it is used as a place, and not as a number
        return f"Write above: extern u8 {name}[]; /* nobody has written down its type yet */"
    return f"Nobody has written down its type yet. python modkit find {name} shows what stands there.\n" \
           f"Write above: extern f32 {name}; for a number with a fraction, or extern s32 {name}; for a whole one."
