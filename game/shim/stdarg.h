/* Variable arguments with the PC compiler's own list type. The original header walks over the registers that the PS2's
   calling convention saves; here the compiler knows where they are. */
#ifndef EE_SHIM_STDARG_H
#define EE_SHIM_STDARG_H
#define _STDARG_H
#define _ANSI_STDARG_H_
#define __GNUC_VA_LIST

typedef __builtin_va_list __gnuc_va_list;
typedef __builtin_va_list va_list;
#define _VA_LIST_
#define _VA_LIST
#define _VA_LIST_DEFINED
#define _VA_LIST_T_H
#define __va_list__

#define va_start(list, last) __builtin_va_start(list, last)
#define va_arg(list, type) __builtin_va_arg(list, type)
#define va_end(list) __builtin_va_end(list)
#define va_copy(to, from) __builtin_va_copy(to, from)
#define __va_copy(to, from) __builtin_va_copy(to, from)

#endif
