"""Finds the PS2 address of C++ names that the two compilers spell differently.

`long` is `long long` or _BitInt(64) here (textrules.py), so _ZN1A1fEl becomes _ZN1A1fEx or _ZN1A1fEDB64_; a vector of four
ints is U8__vectori there and Dv4_i here. Comparing the readable forms, with the old spelling put back, finds the pairs.
A static function is _ZL1fv here and _Z1fv there.
Constructors and destructors read the same in all their forms, so
the form (C1, C2, D0, D1, D2) is compared as well.
"""
import re

from . import toolchain

FORM = re.compile(r"(C[12]|D[012])(?=E)")
OURS = re.compile(r"[xy]|D[BU]64_|Dv\d+_")
THEIRS = re.compile(r"[lmxy]|U8__vector")
STATIC = re.compile(r"^_ZL(?=\d)")
VECTOR = re.compile(r"\bvector\[\d+\]")


STRUCTOR = re.compile(r"(?:C[12]|D[012])(?=E)")


def is_copy(caller, callee):
    """The old compiler wrote the body of a constructor or destructor out in each of its forms (C1 and C2, D0 to D2);
    clang lets one form call the other. Such a call does not exist in the original and must not look like one."""
    if caller == callee or caller[:3] != "_ZN" or callee[:3] != "_ZN":
        return False
    a, b = STRUCTOR.search(caller), STRUCTOR.search(callee)
    return bool(a and b and a[0][0] == b[0][0] and a[0] != b[0]
                and STRUCTOR.sub("#", caller, count=1) == STRUCTOR.sub("#", callee, count=1))


def forms(name):
    """The name and those of the other forms of the same constructor or destructor."""
    kind = STRUCTOR.search(name) if name[:3] == "_ZN" else None
    return [name] + ([STRUCTOR.sub(f"{kind[0][0]}{number}", name, count=1) for number in "012"] if kind else [])


def readable(names):
    """{mangled name: readable name} for all names, from llvm-cxxfilt."""
    names = sorted(names)
    _, text, _ = toolchain.run([toolchain.program("llvm-cxxfilt")], "\n".join(names) + "\n")
    return dict(zip(names, text.split("\n")))


def form(name):
    found = FORM.findall(name)
    return found[-1] if found else ""


def match(names, known):
    """names: mangled names of the image without an address; known: {mangled name: address}. Returns {name: address}."""
    found = {n: known[STATIC.sub("_Z", n)] for n in names if STATIC.match(n) and STATIC.sub("_Z", n) in known}
    names = [n for n in names if n.startswith("_Z") and OURS.search(n) and n not in found]
    known = {n: a for n, a in known.items() if n.startswith("_Z") and THEIRS.search(n)}
    if not names or not known:
        return found
    text = readable([*names, *known])
    table = {(text[n], form(n)): a for n, a in known.items()}
    for name in names:
        own = VECTOR.sub("__vector", text[name])
        for spelling in (own.replace("_BitInt(64)", "long"), own.replace("long long", "long")):
            address = table.get((spelling, form(name)))
            if address is not None and (spelling != text[name] or STATIC.match(name)):
                found[name] = address
                break
    return found
