"""Where clang and lld are, and how to run them.

The folder comes from the environment variable GAMEBUILD_LLVM, else from the usual place on Windows, else from PATH.
All programs run with the lowest priority: a build must not make the machine unusable for others.
"""
import functools
import os
import pathlib
import shutil
import subprocess
import sys

TARGET = "x86_64-pc-linux-gnux32"  # 64-bit registers, 4-byte pointers
WINDOWS_FOLDER = pathlib.Path("C:/Program Files/LLVM/bin")
LOW_PRIORITY = getattr(subprocess, "IDLE_PRIORITY_CLASS", 0)


@functools.lru_cache(maxsize=None)
def find(name):
    """Full path of clang, ld.lld or another tool of LLVM, or None."""
    folder = os.environ.get("GAMEBUILD_LLVM")
    if not folder and WINDOWS_FOLDER.is_dir():
        folder = str(WINDOWS_FOLDER)
    if folder:
        path = pathlib.Path(folder) / (name + (".exe" if sys.platform == "win32" else ""))
        if path.exists():
            return str(path)
    return shutil.which(name)


def program(name):
    """The same path, or the end of the build with a sentence."""
    return find(name) or sys.exit(f"{name} not found: install LLVM, or name its folder in GAMEBUILD_LLVM")


def run(arguments, text=None, cwd=None):
    """Runs a program and returns (exit code, standard output, standard error) as text."""
    done = subprocess.run(arguments, input=text, capture_output=True, text=True, encoding="utf-8", errors="replace",
                          cwd=cwd, creationflags=LOW_PRIORITY)
    return done.returncode, done.stdout, done.stderr


@functools.lru_cache(maxsize=None)
def data_layout():
    """The compiler's own description of the target's types, which stands in every module of IR."""
    text = run([program("clang"), f"--target={TARGET}", "-S", "-emit-llvm", "-x", "c", "-", "-o", "-"], "int a;\n")[1]
    return text.split('target datalayout = "', 1)[1].split('"', 1)[0]


@functools.lru_cache(maxsize=None)
def version():
    """The compiler's version line. It is part of every cache key."""
    return run([program("clang"), "--version"])[1].splitlines()[0]
