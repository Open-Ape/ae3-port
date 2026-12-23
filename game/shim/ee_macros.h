/* What EE GCC 3.2 defines before the first line of a source. clang runs with -undef, so nothing of the PC is visible to the
   sources: they take the same #if branches as in the original build. */
#ifndef EE_MACROS_H
#define EE_MACROS_H

#define __GNUC__ 3
#define __GNUC_MINOR__ 2
#define __GNUC_PATCHLEVEL__ 0
#define __VERSION__ "3.2-ee-040921"

#ifndef __STDC__
#define __STDC__ 1
#endif

#define mips 1
#define _mips 1
#define __mips 3
#define __mips__ 1
#define __mips64 1
#define __mips_eabi 1
#define __mips_fpr 32
#define __mips_single_float 1
#define MIPSEL 1
#define _MIPSEL 1
#define __MIPSEL 1
#define __MIPSEL__ 1
#define R5900 1
#define _R5900 1
#define __R5900 1
#define __R5900__ 1
#define __ee__ 1
#ifdef __cplusplus
#define __GNUG__ 3
#define __DEPRECATED 1
#define __EXCEPTIONS 1
#define LANGUAGE_C_PLUS_PLUS 1
#define _LANGUAGE_C_PLUS_PLUS 1
#else
#define LANGUAGE_C 1
#define _LANGUAGE_C 1
#define __LANGUAGE_C 1
#endif

#define __SIZE_TYPE__ unsigned int
#define __PTRDIFF_TYPE__ int
#ifndef __cplusplus
#define __WCHAR_TYPE__ int
#else
#define __WCHAR_TYPE__ wchar_t
#endif
#define __WINT_TYPE__ unsigned int
#define __CHAR_BIT__ 8
#define __LONG_MAX__ 9223372036854775807LL
#define __USER_LABEL_PREFIX__
#define __REGISTER_PREFIX__
#define __HAVE_BUILTIN_SETJMP__ 1
#define __OPTIMIZE__ 1

#endif
