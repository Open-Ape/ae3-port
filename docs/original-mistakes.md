# Mistakes of the original game

Found while its code was recovered. The port keeps them unless this table says otherwise, because recordings of the
original are what it is tested against.

| Where | What happens | In the port |
|---|---|---|
| `_rix_111` (movies) | When a movie block is predicted between four samples and blended with an earlier one, the average is rounded with 1 instead of 2 from the second row on. The sister functions are right | kept |
| `longjmp` | Does not restore the float registers f20 to f23, although compiled code relies on them. Only the error handling of the script language (Lua) uses it | not applicable: the PC has no such registers |
