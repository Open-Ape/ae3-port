# Mistakes of the original game

Found while its code was recovered. The port keeps them unless this table says otherwise, because recordings of the
original are what it is tested against. The American, the European and the Japanese version have all of these mistakes, and the port treats them alike.
The names are those of the American one.

| Where | What happens | In the port |
|---|---|---|
| `_rix_111` (movies) | When a movie block is predicted between four samples and blended with an earlier one, the average is rounded with 1 instead of 2 from the second row on. The sister functions are right | kept |
| `func_003BBF80` (surfaces of the models) | A surface whose material says nothing about how its texture repeats is drawn with the setting of the surface before it. That is nearly always the usual one. But 219 of the 8,529 settings on the American disc hold junk, which looks like leftover memory of the PC on which the models were exported, and 90 of these would spoil a texture. Most of the 90 belong to surfaces without a texture, where nobody sees it, but the next surface gets it all the same. The silver and the gold chip are among them. When a gold chip is drawn right before the sky of Toytown, the sky takes over the junk and turns into blocks of color. Players of the port found it | repaired since 0.1.1: such a surface gets the usual setting. Models with junk of their own look as on the console. The rope of the traps in The Emperor's Castle (`func_00384894`) has no setting of its own either. Nobody has seen it go wrong, and it is as it was |
| `longjmp` | Does not restore the float registers f20 to f23, although compiled code relies on them. Only the error handling of the script language (Lua) uses it | not applicable: the PC has no such registers |
