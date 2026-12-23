# Mistakes of the original game

Found while its code was recovered. The port keeps them unless this table says otherwise, because recordings of the
original are what it is tested against.

| Where | What happens | In the port |
|---|---|---|
| `_rix_111` (movies) | When a movie block is predicted between four samples and blended with an earlier one, the average is rounded with 1 instead of 2 from the second row on. The sister functions are right | kept |
| `func_003BBF80` (surfaces of the models) | A surface whose material says nothing about how its texture repeats is drawn with the setting of the surface before it, on the console too. That is nearly always the usual one. But 219 of the 8,529 settings on the disc hold junk, which looks like leftover memory of the PC on which the models were exported, and in 90 of them it has an effect; the silver and the gold chip are among them. When a gold chip is drawn right before the sky of Toytown, the sky takes over the junk and turns into blocks of color. Players of the port found it | repaired after 0.1.0: such a surface gets the usual setting. Models with junk of their own look as on the console |
| `longjmp` | Does not restore the float registers f20 to f23, although compiled code relies on them. Only the error handling of the script language (Lua) uses it | not applicable: the PC has no such registers |
