"""Makes the second program file of the port, the one that Proton can run: ae3-port-wine.exe from ae3-port.exe.

    python tools/for_wine.py ae3-port.exe ae3-port-wine.exe

Proton and Wine run Windows programs on Linux. The Wine in Proton 10 and 11 puts the stack of a new program and other blocks of its own at the lowest free
addresses. That is where the memory of the game has to be, and they are there before the first instruction of the port. But it keeps one range free: the one
that the header of the program asks for, from ImageBase on for SizeOfImage bytes (WINEPRELOADRESERVE in dlls/ntdll/unix/loader.c and virtual.c of its source).

So this file asks for the range from address 0 to the end of the game's memory. A program cannot lie at address 0, so Wine puts it somewhere else, and the range
stays empty. Code and data are those of ae3-port.exe. Only the header is another one, with one section more that has a length and no bytes, and the addresses in
the file fit to it. The same file always gives the same bytes. The symbols of ae3-port.exe belong to both.

runtime/memory.cpp starts this file by itself, only under Wine and only when ae3-port.exe cannot have its addresses. Windows never runs it.
"""
import struct
import sys

END = 0x37810000  # just behind the third view of the drawing commands (runtime/memory.h). Everything of the game but the scratchpad lies below, and its hardware registers
NAME = 'ae3-port-wine.exe'

DIRECTORIES, RELOCATIONS = 112, 5  # where the table of tables starts in the second header, and which of them lists the addresses to change


def for_wine(program: bytes) -> bytes:
    data = bytearray(program)
    head = struct.unpack_from('<I', data, 0x3C)[0]
    count, size_of_optional = struct.unpack_from('<H', data, head + 6)[0], struct.unpack_from('<H', data, head + 20)[0]
    optional = head + 24
    if data[:2] != b'MZ' or data[head:head + 4] != b'PE\0\0' or struct.unpack_from('<H', data, optional)[0] != 0x20B:
        raise ValueError('this is not a 64-bit Windows program')
    table = optional + size_of_optional
    sections = [struct.unpack_from('<4I', data, table + 40 * i + 8) for i in range(count)]  # length, address, length in the file, place in the file

    def place(address):
        for length, start, size, at in sections:
            if start <= address < start + min(length, size):
                return at + address - start
        raise ValueError(f'the program has nothing in the file for the address {address:X}')

    base, = struct.unpack_from('<Q', data, optional + 24)
    alignment, = struct.unpack_from('<I', data, optional + 32)
    image, headers = struct.unpack_from('<2I', data, optional + 56)
    first, size = struct.unpack_from('<2I', data, optional + DIRECTORIES + 8 * RELOCATIONS)
    if not size:
        raise ValueError('the program cannot be moved')
    if image >= END or table + 40 * (count + 1) > headers or any(data[table + 40 * count:table + 40 * (count + 1)]):
        raise ValueError('there is no room for one more section')

    at, end = place(first), place(first) + size
    while at < end:  # as Windows does it when it puts a program at another address
        page, length = struct.unpack_from('<2I', data, at)
        if length < 8:
            raise ValueError('the list of addresses is broken')
        for entry, in struct.iter_unpack('<H', data[at + 8:at + length]):
            if entry >> 12 == 10:
                where = place(page + (entry & 0xFFF))
                struct.pack_into('<Q', data, where, struct.unpack_from('<Q', data, where)[0] - base)
            elif entry >> 12:
                raise ValueError('an address of a kind that does not belong into a 64-bit program')
        at += length

    start = (image + alignment - 1) // alignment * alignment
    struct.pack_into('<8s6I2HI', data, table + 40 * count, b'.free', END - start, start, 0, 0, 0, 0, 0, 0, 0x80)  # no bytes, and nobody may read or write there
    struct.pack_into('<H', data, head + 6, count + 1)
    struct.pack_into('<Q', data, optional + 24, 0)
    struct.pack_into('<I', data, optional + 56, END)
    struct.pack_into('<I', data, optional + 64, 0)  # the check sum, which nobody asks for
    return bytes(data)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], 'rb') as file:
        made = for_wine(file.read())
    with open(sys.argv[2], 'wb') as file:
        file.write(made)
