"""The commonest slips in C, and what the kit says about them: by the words of clang, and by words and signs that come from other languages."""
import re

# What several places say
STRAIGHT_ONES = 'They look like this: ae3_log("hello");'
FOR_NUMBERS = 'numbers go into it as with printf: ae3_log("%d chips", chips);'
FOR_PRINTF = "A mod has no window in which printf could write.", "ae3_log writes into the log, and " + FOR_NUMBERS
A_TYPE = "Whole numbers are s32 (or s8, s16, s64, and without a sign u8, u16, u32, u64), numbers with a fraction f32, and a text is const char *."
OF_A_LOG = "%d is for a whole number, %f for one with a fraction, and %s for a text."
OF_A_FOR = "It looks like this: for (i = 0; i < 4; i++)"
A_POWER = "2 * 2 * 2 is 2 to the power of 3."
OTHER_NUMBER = "The function wants another number of arguments: {0}, and not {1}."
TWO_TEXTS = 'ae3_log can write one behind the other: ae3_log("%s%s", first, second);'

NUMBER = r"'(?:[usf]\d+|int|char|float|double)'"
# (what clang says, what the kit says, the way out). {0} and {1} are what the brackets in the expression have found. The first one that fits counts.
IN_PLAIN_WORDS = [(re.compile(said), what, way_out) for said, what, way_out in (
    # Something of another kind belongs here
    (r"(?:incompatible pointer to integer conversion|cannot initialize (?:a \w+|return object) of type '[^'*(]*' |no viable conversion from returned value"
     r"|(?:ordered )?comparison between pointer and integer|format specifies type).*'[^'()]+ (?:\(\*\))?\([^()']*\)'",
     "This is a function itself, and not what it gives back.", "A call has brackets behind the name, as in ae3_field()."),
    (r"(?:.* initializing|assigning to|.* variable of type) 'char'.* '(?:const )?char\[\d+\]'",
     "char is a single letter, and this is a text.", "A text is const char *."),
    (r"(?!.*\*')(?:incompatible pointer to integer|initializing|assigning|passing|cannot initialize).* '(?:const )?char\[\d+\]'",
     "This is a text, and a number belongs here.", "A number has no quotation marks around it."),
    (r".*passing '([^']*)'.* to parameter of (?:incompatible )?type '([^']*)'", "The function wants the type {1} here, and this is {0}.", ""),
    (r"cannot initialize a parameter of type '([^']*)'.* with an? \w+ of type '([^']*)'", "The function wants the type {0} here, and this is {1}.", ""),
    (r"no viable conversion from returned value of type '([^']*)'.*? to function return type '([^']*)'"
     r"|incompatible .* returning '([^']*)'.*? from a function with result type '([^']*)'", "The function gives back the type {1}, and this is {0}.", ""),
    (r"cannot initialize return object of type '([^']*)'.*? with an? \w+ of type '([^']*)'", "The function gives back the type {0}, and this is {1}.", ""),
    (r"no known conversion from '([^']*)'.* to '([^']*)'.* for (\d+)\w\w argument",
     "The function wants the type {1} as argument {2}, and this is {0}.", ""),
    (r"(?:too (?:few|many) arguments to function call, expected|requires) (?:at (?:least|most) )?(\d+)(?:, have| arguments?, but) (\d+)",
     OTHER_NUMBER, ""),
    (r"too many arguments in call to '(\w+)'", "{0} takes fewer arguments than this.", ""),
    (r"passing arguments to '(\w+)' without a prototype", "The head of {0} has empty brackets, and here it gets something.",
     "Write what it takes into them, for example (s32 count), or (void) for nothing."),
    (r"(?:cannot initialize a \w+ of type|assigning to) '([^']*\*)'.* type '(?:const )?void \*'$",
     "C++ does not take a void * for another pointer by itself.",
     "Write ({0}) in front of it."),
    (r"(?:incompatible integer to pointer conversion (?:initializing|assigning to)|cannot initialize a \w+ of type) '(?:const )?char \*'.* " + NUMBER,
     "This is a number, and a text belongs here.", "A text has quotation marks around it."),
    (r"(?:incompatible integer to pointer conversion \w+(?: to)?|cannot initialize a \w+ of type) '([^']*\*)'.* " + NUMBER,
     "This is a number, and an address belongs here.", "If the number is an address, write ({0}) in front of it."),
    (rf"incompatible pointer to integer conversion|(?:cannot initialize a \w+ of type|initializing|assigning to) {NUMBER}.* '[^']*\*'",
     "This is an address, and a number belongs here.", "Write (s32) in front of it if you want the address itself as a number."),
    (r"(?:ordered )?comparison between pointer and integer", "This compares an address with a number.", "What lies at the address player is *player."),
    (r"(?:incompatible pointer types (?:initializing|assigning to)|cannot initialize a \w+ of type|assigning to) '([^']*\*)'"
     r".*? (?:of|from)(?: incompatible)?(?: type)? '([^']*\*)'",
     "An address of the type {0} belongs here, and this is {1}.", "If it is meant like this, write ({0}) in front of it."),
    # Addresses, structures and arrays
    (r"(?:member reference base type|arithmetic on a pointer to|subscript of pointer to incomplete type|indirection not permitted on operand of type"
     r"|incomplete type) '?(?:const )?void\b", "A void * is only an address: the compiler does not know what lies there.",
     "Say it yourself, with the distance in bytes: *(f32 *)((u8 *)player + 0x10) is an f32 that begins 16 bytes further on.\n"
     "Or take a header file of the game that describes it, if there is one."),
    (r"member reference type .* is a pointer", "This is a pointer: its parts stand behind -> and not behind a point.", ""),
    (r"member reference type .* is not a pointer", "This is no pointer: its parts stand behind a point and not behind ->.", ""),
    (r"'(\w+)' is a (?:private|protected) member of",
     "{0} is not open to code outside of its class.", "In a class of your own write public: above it, or struct in place of class."),
    (r"indirection requires pointer operand", "A * in front of something is what lies at an address, and this is none.", ""),
    (r"subscripted value is not an array", "What stands in front of the [ is no array and no address.", ""),
    (r"excess elements in array initializer", "There are more values here than the array has places.", ""),
    (r"array index (\d+) is past the end of the array \(that has type '[^'\[]*\[(\d+)\]'",
     "The array has {1} places, and the first one is [0]. So [{0}] lies behind it.", ""),
    (r"definition of variable with array type needs", "An array needs the number of its places.", "It looks like this: s32 heights[4];"),
    (r"array initializer must be an initializer list", "The values of an array stand in {{ }}.", "It looks like this: s32 heights[] = {{ 1, 2, 3 }};"),
    (r"expected ';' at end of declaration list",
     "In a struct each part has its type, a ; behind it, and no value.", "It looks like this: struct Mine {{ s32 count; f32 speed; }};"),
    (r"array type .* is not assignable", "An array has several places, and only one of them can get a value.", "The first one is name[0]."),
    (r"ISO C\+\+11 does not allow conversion from string literal to 'char \*'", "Nothing can change this text, so its type is const char *.", ""),
    (r"initializer-string for char array is too long", "This text is longer than its place.",
     "It needs one more than it has letters. Without a number the compiler counts them itself: char name[]."),
    # Values
    (r"implicit conversion from .* changes value from (\S*\.\S*) to (\S+)$",
     "A whole number cannot be {0}, so this becomes {1}.", "Numbers with a fraction are f32."),
    (r"implicit conversion from .* to '([^']*)'.* changes value from (\S+) to (\S+)$", "{0} has no room for {1}, so this becomes {2}.",
     "s32 has room for numbers up to 2147483647, and s64 for far larger ones."),
    (r"(?:implicit )?conversion of out of range value from .* to '([^']*)'",
     "{0} has no room for a number of this size, so this can become anything.", ""),
    (r"division by zero", "This divides by 0.", ""),
    (r"invalid digit '\d' in octal constant",
     "In C a number that begins with 0 is counted in eights, so it has no 8 and no 9.", "Leave out the 0 at its beginning."),
    (r"invalid digit 'f' in decimal constant", "Only a number with a point can have an f at its end.", "Write 5.0f, or simply 5."),
    (r"invalid (?:digit|suffix) '([^']*)' (?:in|on)", "No number has {0} in it.", ""),
    (r"result of '(\w+ \^ \w+)' is (-?\d+)", "In C ^ has nothing to do with powers: {0} is {1}.", A_POWER),
    (r"variable '(\w+)' is (?:used )?uninitialized",
     "{0} has no value here yet, so it can be anything.", "Give it one in the line that makes it, as with = 0."),
    (r"initializer element is not a compile-time constant",
     "This variable gets its first value before the game runs, so that has to be a number that stands here.",
     "Give it the other one in a function: AE3_ON(start, (void)) {{ ... }}"),
    (r"cannot assign to variable '(\w+)' with const-qualified type", "{0} is const, so its value stays.", "Leave const out where it is made."),
    (r"expression is not assignable", "What stands in front of the = is nothing that can get a value.", "To compare, write == with two signs."),
    (r"invalid '([^']+)' at end of declaration; did you mean '='", "A new variable gets its value with =, and not with {0}.", ""),
    (r"unused (?:variable|function) '([^']+)'", "Nothing uses {0}.", ""),
    (r"variable '(\w+)' set but not used", "{0} gets a value, and nothing uses it.", ""),
    # Conditions
    (r"using the result of an assignment as a condition", "This does not compare, it sets the value.", "To compare, write == with two signs."),
    (r"\w+ comparison result unused", "This compares, and nothing comes of it.", "To set a value, write = with one sign."),
    (r"chained comparison '(X (\S+) Y (\S+) Z)'",
     "C cannot compare three things at once.", "Write two comparisons with && between them: X {1} Y && Y {2} Z"),
    (r"logical not is only applied to the left hand side",
     "The ! belongs only to what stands right behind it.", "To ask whether two things differ, write !=."),
    (r"'&&' within '\|\|'",
     "What stands around the && belongs together here, and only then comes the ||.", "With brackets around what belongs together nobody has to know that."),
    (r"(?:non-)?overlapping comparisons always evaluate to (\w+)|result of .*comparison .* is always (true|false)",
     "This condition is always {0}, whatever the number is.", ""),
    (r"statement requires expression of integer type",
     "A switch works only with whole numbers.", 'Texts are compared like this: if (strcmp(name, "seaside_a") == 0)'),
    (r"duplicate case value", "The same case stands further up already.", ""),
    # What belongs to what
    (r"(\w+) (?:statement|loop) has empty body",
     "The ; at the end of this line is all that the {0} does: what stands below does not belong to it.", "Leave the ; out."),
    (r"misleading indentation; statement is not part of the previous '(\w+)'",
     "This line does not belong to the {0} above it, although it looks like that.",
     "Without {{ }} only the first line does."),
    (r"add explicit braces to avoid dangling else", "This else belongs to the last if above it, whatever the spaces in front of it say.",
     "Put {{ }} around what belongs to the other one."),
    (r"'(break|continue)' statement not in", "There is no loop around this, so {0} has nothing to do here.", "return; leaves a function."),
    (r"'(case|default)' statement not in", "There is no switch around this, so {0} has nothing to do here.", ""),
    (r"cannot jump from switch statement", "The case above this one makes a variable of its own.", "Put {{ and }} around all that it does."),
    (r"function definition is not allowed here", "A function cannot stand inside of another one.", "Put it above this one, outside of its {{ }}."),
    (r"void function '?(.+?)'? should not return a value", "{0} gives nothing back, so nothing can stand behind its return.", "Write return; alone."),
    (r"unexpected type name '\w+'", "A call has only values in its brackets, and no types.", ""),
    (r"expected parameter declarator|variable has incomplete type 'void'", "A call has no type in front of it, only its name and the brackets.",
     "It looks like this: helper(5);"),
    (r"parameter '(\w+)' was not declared", "The type of {0} is missing.", A_TYPE),
    (r"called object type '([^']*)'", "What stands in front of the bracket is no function, but {0}.", "To set a number, write = and the value."),
    # Signs
    (r"expected ';' in 'for' statement", "The three parts of a for have a ; between them, and no comma.", OF_A_FOR),
    (r"expected '\(' after 'for'", "In C a for looks another way.", OF_A_FOR),
    (r"expected '\(' after '(if|while|switch)'", "What stands behind {0} needs brackets around it.", "It looks like this: {0} (chips > 5)"),
    (r"expected '([)\]])'$", "A {0} is missing here, or a sign in front of it, for example a comma.", ""),
    (r"extraneous '([)\]])' before", "This {0} is one too many.", ""),
    (r"expected ';' (?:after|at end of)", "A ; is missing here, or something in front of it is wrong.", ""),
    (r"expected statement$", "Something to do is missing here: a line with a ; at its end.", ""),
    (r"expected expression$", "Something that has a value is missing here: a number, a name or a call.", ""),
    (r"expected (?:identifier(?: or '\(')?|unqualified-id)$", "The compiler expects a name here.", ""),
    (r"missing terminating (.) character", "The second {0} is missing in this line.", ""),
    (r"expected ':'$", "Behind a ? stand two values with a : between them.", "It looks like this: chips > 5 ? 1 : 0"),
    (r"(?:type specifier missing|a type specifier is required)", "The type is missing here.", A_TYPE),
    (r"unterminated conditional directive", "This #if has no end.", "Behind the lines that belong to it stands #endif."),
    (r"extra tokens at end of #else directive", "What stands behind #else counts for nothing.", "A second condition is #elif."),
    (r"extra tokens at end of #\w+ directive", "The end of this line counts for nothing.", "A line with # stands for itself, and has no ; at its end."),
    # Texts for the log
    (r"incomplete format specifier", "In this text a % stands for something that comes behind the text.", "For the sign itself write %%."),
    (r"more '%' conversions than data arguments", "The text has more places with a % than there are things behind it.", OF_A_LOG),
    (r"data argument not used by format string", "There are more things behind the text than places with a % in it.", OF_A_LOG),
    (r"format specifies type", "This % is for something else than what stands behind the text.", OF_A_LOG),
    (r"format string is not a string literal",
     "A % in this text would stand for something that comes behind it.", 'This writes it as it is: ae3_log("%s", name);'))]

# Words and signs of other languages, and what C has for them
ELSE_IF, A_STEP = "Write else if (...) for it.", "What the game does at each step looks like this: AE3_ON(step, (void)) { ... }"
A_VARIABLE, A_TEXT = "A new variable has its type in front. " + A_TYPE, 'A text is const char *: const char *name = "hello";'
OF_OTHERS = {"import": 'What it needs, a file asks for like this: #include "ae3_mod.h"', "function": A_STEP, "def": A_STEP, "fn": A_STEP,
             "elif": ELSE_IF, "elseif": ELSE_IF, "elsif": ELSE_IF, "then": "Leave it out.",
             "and": "Write && for it.", "or": "Write || for it.", "not": "Write ! for it.", "string": A_TEXT, "String": A_TEXT, "str": A_TEXT,
             **dict.fromkeys(("var", "let", "local"), A_VARIABLE), **dict.fromkeys(("boolean", "Boolean"), "Write s32 for it, with 1 and 0."),
             **dict.fromkeys(("nil", "null", "None", "False", "FALSE"), "Write 0 for it."), **dict.fromkeys(("True", "TRUE"), "Write 1 for it.")}
SIGNS_OF_OTHERS = {"===": "Write == for it.", "!==": "Write != for it.", "~=": "Write != for it.", "<>": "Write != for it.", ":=": "Write = for it.",
                   "=<": "Write <= for it.", "=>": "Write >= for it.", "..": TWO_TEXTS}
SIGN_OF_OTHERS = re.compile(r"===|!==|:=|~=|<>|=<|(?<!<)=>|(?<!\.)\.\.(?!\.)")
WRITES = ("printf", "print", "println", "puts", "echo", "cout")  # into a window
ONLY_IN_CPP = {"class", "namespace", "template", "using", "public", "private", "protected", "virtual", "new", "delete", "nullptr", "constexpr",
               "static_cast", "reinterpret_cast", "const_cast"}
# What other programs take from the header files of C, and what a mod writes for it
IN_A_MOD = {"bool": "s32", "true": "1", "false": "0", "NULL": "0", "size_t": "u32", "uintptr_t": "u32",
            **{f"{sign}int{bits}_t": f"{sign or 's'}{bits}" for sign in ("u", "") for bits in (8, 16, 32, 64)}}
