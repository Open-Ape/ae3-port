"""LLVM's intermediate form (IR) as text: read a module once, change its parts, write it again.

Only what the build changes is taken apart: functions with their type and parameters, global variables, aliases, calls.
Instruction lines stay text. parse() and str(module) are inverse to each other except for comments and empty lines.

    module.functions   Function: name, result, parameters, body (lines), or a declaration without body
    module.globals     Variable: name, linkage words, type, first value
    module.aliases     Alias
    Call.parse(line)   one call or invoke instruction, taken apart
    names_in(text)     the global names used in a piece of IR
"""
import re
from dataclasses import dataclass, field

NAME = r'(?:"[^"]*"|[-a-zA-Z$._0-9]+)'
# A string, or a global name. Strings are matched first, so an @ inside a text is never taken for a name.
TOKEN = re.compile(r'(?<![@%$!])c?"[^"]*"|[%$!]"[^"]*"|@' + NAME)
OPEN, CLOSE = "([{<", ")]}>"
SIMPLE_TYPE = re.compile(r'(?:void|ptr(?: addrspace\(\d+\))?|i\d+|float|double|half|x86_fp80|fp128|metadata|label|token|'
                         r'%' + NAME + r'|\.\.\.)(?![\w.])')
# Words that may stand between the type of a parameter (or a result) and its value.
ATTRIBUTE = re.compile(
    r'\s*(?:(?:align|alignstack) \d+|'
    r'(?:byval|sret|elementtype|inalloca|preallocated|dereferenceable|dereferenceable_or_null|captures|range|'
    r'nofpclass|initializes|dead_on_return|memory|align)\(|'
    r'(?:noundef|nonnull|signext|zeroext|noext|inreg|noalias|nocapture|nofree|readonly|readnone|writeonly|returned|'
    r'immarg|dead_on_unwind|dead_on_return|writable|allocptr|allocalign|nest|swiftself)(?![\w(])|'
    r'"[^"]*"(?:="[^"]*")?)')


def unquote(name):
    """@"a b" or @ab -> the plain name. A leading \\01 (the name was given by an asm label) is dropped."""
    name = name[1:] if name[:1] in "@%$" else name
    if name[:1] == '"':
        name = re.sub(r"\\([0-9A-Fa-f]{2})", lambda m: chr(int(m[1], 16)), name[1:-1])
    return name[1:] if name[:1] == "\x01" else name


def quote(name):
    """The plain name as IR writes it behind @."""
    if re.fullmatch(r"[-a-zA-Z$._][-a-zA-Z$._0-9]*", name):
        return name
    return '"' + re.sub(r'[^ -~]|["\\]', lambda m: "\\%02X" % ord(m[0]), name) + '"'


def closing(text, start):
    """Position of the bracket that closes the one at text[start]. Strings are skipped; "<" of a comparison never occurs."""
    depth, i, n = 0, start, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            i = text.index('"', i + 1)
        elif c in OPEN:
            depth += 1
        elif c in CLOSE:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    raise ValueError("bracket not closed: " + text[start:start + 80])


def split_list(text):
    """Splits at the commas that are not inside brackets or strings."""
    parts, depth, start, i, n = [], 0, 0, 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            i = text.index('"', i + 1)
        elif c in OPEN:
            depth += 1
        elif c in CLOSE:
            depth -= 1
        elif c == "," and depth == 0:
            parts.append(text[start:i].strip())
            start = i + 1
        i += 1
    last = text[start:].strip()
    return parts + [last] if last else parts


def take_type(text):
    """Splits "ptr noundef %1" into ("ptr", " noundef %1")."""
    if text[:1] in "[{<":
        end = closing(text, 0) + 1
        return text[:end], text[end:]
    match = SIMPLE_TYPE.match(text)
    if not match:
        raise ValueError("no type: " + text[:80])
    return match[0], text[match.end():]


def take_attributes(text):
    """Splits " noundef align 4 %1" into ("noundef align 4", "%1")."""
    i = 0
    while match := ATTRIBUTE.match(text, i):
        i = closing(text, match.end() - 1) + 1 if match[0].endswith("(") else match.end()
    return text[:i].strip(), text[i:].strip()


@dataclass
class Value:
    """A parameter or an argument: type, attributes, and the value (a name such as %0, or a constant)."""
    type: str
    attributes: str = ""
    value: str = ""

    @classmethod
    def parse(cls, text):
        kind, rest = take_type(text)
        attributes, value = take_attributes(rest)
        return cls(kind, attributes, value)

    def __str__(self):
        return " ".join(part for part in (self.type, self.attributes, self.value) if part)


@dataclass
class Function:
    """A function: "define" with a body, or "declare" without one."""
    name: str                 # plain name
    prefix: str               # linkage and other words before the result type
    result: str               # type of the result
    parameters: list          # of Value
    suffix: str               # attributes behind the parameter list
    body: list = None         # lines between { and }, None for a declaration
    variadic: bool = False

    @property
    def type(self):
        """The type as text, "i32 (ptr, float, ...)"."""
        kinds = [p.type for p in self.parameters] + (["..."] if self.variadic else [])
        return f"{self.result} ({', '.join(kinds)})"

    def __str__(self):
        inside = ", ".join([str(p) for p in self.parameters] + (["..."] if self.variadic else []))
        head = " ".join(part for part in ("declare" if self.body is None else "define", self.prefix, self.result,
                                          f"@{quote(self.name)}({inside})", self.suffix) if part)
        return head if self.body is None else "\n".join([head + " {", *self.body, "}"])


@dataclass
class Variable:
    """A global variable or constant. value is None if it is defined somewhere else."""
    name: str
    prefix: str               # linkage and other words up to "global" or "constant"
    constant: bool
    type: str
    value: str
    suffix: str               # ", align 4", section, comdat

    def __str__(self):
        words = [f"@{quote(self.name)} =", self.prefix, "constant" if self.constant else "global", self.type, self.value]
        return " ".join(w for w in words if w) + self.suffix


@dataclass
class Alias:
    """A second name for a function or a variable."""
    name: str
    prefix: str
    type: str
    target: str               # "ptr @name" or an expression
    suffix: str = ""

    def __str__(self):
        return " ".join(w for w in (f"@{quote(self.name)} =", self.prefix, "alias", self.type + ",", self.target) if w) \
            + self.suffix


@dataclass
class Module:
    """One module of IR in its parts."""
    header: list = field(default_factory=list)      # source_filename, target lines
    assembly: list = field(default_factory=list)    # module asm lines (asm statements outside of functions)
    types: list = field(default_factory=list)
    comdats: list = field(default_factory=list)
    globals: list = field(default_factory=list)
    aliases: list = field(default_factory=list)
    functions: list = field(default_factory=list)
    attributes: list = field(default_factory=list)  # attributes #0 = { ... }
    metadata: list = field(default_factory=list)

    def __str__(self):
        parts = [self.header, self.assembly, self.types, self.comdats, map(str, self.globals), map(str, self.aliases),
                 map(str, self.functions), self.attributes, self.metadata]
        return "\n".join(line for part in parts for line in part) + "\n"


FUNCTION_NAME = re.compile("@(" + NAME + r")\(")
VARIABLE = re.compile("@(" + NAME + r") = (.*?)\b(global|constant) (.*)$", re.S)
ALIAS = re.compile("@(" + NAME + r") = (.*?)\balias (.*)$", re.S)


def parse_function(head, body):
    """head: "define ... {" without the brace, or "declare ..."."""
    word, rest = head.split(" ", 1)
    match = FUNCTION_NAME.search(rest)
    before, opening = rest[:match.start()].rstrip(), match.end() - 1
    end = closing(rest, opening)
    # The result type is the last type before the name; words in front of it are linkage and attributes.
    prefix, result = split_result(before)
    parameters = split_list(rest[opening + 1:end])
    variadic = parameters[-1:] == ["..."]
    if variadic:
        parameters.pop()
    return Function(unquote(match[1]), prefix, result, [Value.parse(p) for p in parameters], rest[end + 1:].strip(), body,
                    variadic)


def split_result(text):
    """"dso_local noundef ptr" -> ("dso_local noundef", "ptr"). The type is what follows the last word of the prefix."""
    i = 0
    while i < len(text):
        try:
            kind, rest = take_type(text[i:])
            if not rest.strip():
                return text[:i].strip(), kind
        except ValueError:
            pass
        # go on behind this word, over a whole bracket if one follows directly
        j = i
        while j < len(text) and text[j] not in " (":
            j += 1
        if j < len(text) and text[j] == "(":
            j = closing(text, j) + 1
        while j < len(text) and text[j] == " ":
            j += 1
        i = max(j, i + 1)
    raise ValueError("no result type: " + text)


def parse_variable(line):
    match = VARIABLE.match(line)
    prefix = match[2].strip()
    kind, rest = take_type(match[4])
    outside = re.search(r"\b(external|extern_weak|available_externally)\b", prefix)
    if outside and outside[1] != "available_externally":
        return Variable(unquote(match[1]), prefix, match[3] == "constant", kind, None, rest.rstrip())
    parts = split_list(rest)
    value = parts[0]
    suffix = "".join(", " + p for p in parts[1:])
    return Variable(unquote(match[1]), prefix, match[3] == "constant", kind, value, suffix)


def parse(text):
    """Reads the text of a module."""
    module = Module()
    lines = text.split("\n")
    i, n = 0, len(lines)
    while i < n:
        line = lines[i]
        i += 1
        first = line[:1]
        if first in ("", ";"):
            continue
        if first == "d":  # define, declare
            head = line.split(" ; ")[0].rstrip() if first == "d" and line.startswith("declare") else line.rstrip()
            if line.startswith("define"):
                body = []
                while lines[i] != "}":
                    if lines[i]:
                        body.append(lines[i])
                    i += 1
                i += 1
                module.functions.append(parse_function(head[:-1].rstrip(), body))
            else:
                module.functions.append(parse_function(head, None))
        elif first == "@":
            alias = ALIAS.match(line) if " alias " in line else None
            if alias:
                parts = split_list(alias[3])
                module.aliases.append(Alias(unquote(alias[1]), alias[2].strip(), parts[0], parts[1],
                                            "".join(", " + p for p in parts[2:])))
            else:
                module.globals.append(parse_variable(line))
        elif first == "%":
            module.types.append(line)
        elif first == "$":
            module.comdats.append(line)
        elif first == "!":
            module.metadata.append(line)
        elif line.startswith("attributes "):
            module.attributes.append(line)
        elif line.startswith("module asm"):
            module.assembly.append(line)
            while i < n and lines[i][:1].isspace():  # the text stands on lines of its own
                module.assembly.append(lines[i])
                i += 1
        else:
            module.header.append(line)
    return module


CALL = re.compile(r"^(\s*)(?:(%" + NAME + r") = )?((?:tail |musttail |notail )?(?:call|invoke)) ")
CALL_WORD = re.compile(r"\s*(?:(?:nnan|ninf|nsz|arcp|contract|afn|reassoc|fast|fastcc|coldcc|ccc|x86_\w+cc|cc \d+)\b)")


@dataclass
class Call:
    """One call instruction. callee is "@name", "%name", or the text of an asm statement up to its operands."""
    indent: str
    result: str               # "%5" or None
    keyword: str              # "call", "tail call", "invoke"
    words: str                # flags, calling convention, attributes of the result
    type: str                 # type of the result
    signature: str            # "(ptr, ...)" if the call spells out the function's type, else ""
    callee: str
    arguments: list           # of Value
    suffix: str               # attributes, metadata, and for invoke the two labels

    @classmethod
    def parse(cls, line):
        """The call in a line of a function body, or None if the line is another instruction."""
        head = CALL.match(line)
        if not head:
            return None
        i = head.end()
        while match := CALL_WORD.match(line, i):
            i = match.end()
        attributes, rest = take_attributes(line[i:])
        words = (line[head.end():i] + " " + attributes).strip()
        kind, rest = take_type(rest)
        rest = rest.strip()
        signature = ""
        if rest[:1] == "(":
            end = closing(rest, 0) + 1
            signature, rest = rest[:end], rest[end:].strip()
        if rest.startswith("asm "):
            opening = asm_operands(rest)
        elif rest[:1] in "@%":
            opening = re.match("[@%]" + NAME, rest).end()
        else:  # a constant expression: inttoptr (i32 1 to ptr)(...)
            opening = closing(rest, rest.index("(")) + 1
        end = closing(rest, opening)
        arguments = [Value.parse(a) for a in split_list(rest[opening + 1:end])]
        return cls(head[1], head[2], head[3], words, kind, signature, rest[:opening], arguments, rest[end + 1:])

    def __str__(self):
        words = " ".join(w for w in (self.keyword, self.words, self.type, self.signature, self.callee) if w)
        start = f"{self.result} = " if self.result else ""
        return f"{self.indent}{start}{words}({', '.join(map(str, self.arguments))}){self.suffix}"


ASM = re.compile(r'asm ((?:sideeffect |alignstack |inteldialect |unwind )*)"([^"]*)", "([^"]*)"')


def asm_operands(text):
    """Position of the bracket with the operands of an asm statement."""
    return ASM.match(text).end()


def names_in(text):
    """The plain names of all globals that a piece of IR uses, in order, with repetitions."""
    return [unquote(t) for t in TOKEN.findall(text) if t[0] == "@"]


def rename(text, change):
    """Replaces global names in a piece of IR: change(plain name) returns the new text for "@name", or None to keep it."""
    def one(match):
        token = match[0]
        if token[0] != "@":
            return token
        new = change(unquote(token))
        return token if new is None else new
    return TOKEN.sub(one, text)
