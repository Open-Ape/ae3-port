/* Memory functions that the PC compiler calls by itself, for copying structures. They have nothing to do with the game's own
   memcpy and memset: calls that the sources write go to those.

   Built with -fno-builtin, so the compiler does not turn a loop here into a call of the same function. */
typedef __SIZE_TYPE__ size_t;

void *memcpy(void *to, const void *from, size_t size)
{
    void *start = to;
    __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(size) : : "memory");
    return start;
}

void *memmove(void *to, const void *from, size_t size)
{
    unsigned char *t = to;
    const unsigned char *f = from;
    if (t <= f || t >= f + size)
        return memcpy(to, from, size);
    while (size--)
        t[size] = f[size];
    return to;
}

void *memset(void *to, int value, size_t size)
{
    void *start = to;
    __asm__ volatile("rep stosb" : "+D"(to), "+c"(size) : "a"(value) : "memory");
    return start;
}

/* The variable arguments of a function in a row of slots of 8 bytes, as on the PS2. `list` is what va_start() writes on the PC:
   offset of the next saved register, one for floating point, address of the arguments on the stack, address of the saved
   registers. Doubles are among the integers (docs/calling-convention.md), so the row is complete. The caller may have passed
   fewer than `count`: then the rest is what lies above on the stack, and nobody reads it. */
void gb_va_slots(const unsigned *list, unsigned long long *slots, int count)
{
    unsigned offset = list[0];
    const unsigned long long *stack = (const unsigned long long *)list[2];
    while (count--) {
        *slots++ = offset < 48 ? *(const unsigned long long *)(list[3] + offset) : *stack++;
        offset += 8;
    }
}
