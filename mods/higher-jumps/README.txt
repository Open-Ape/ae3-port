Higher jumps
============

An example for makers of mods: two numbers of the game change, and the player chooses how much.

values.json has the numbers, and mod.json has the setting. No program code is needed for that.

The numbers come from a table with which the developers of the game tried out how the player moves. "python modkit find jp1.power" shows a row of it: the lowest
and the highest number that they could choose, a step, and as the fourth one the number that the game uses. How you run, swim and glide is in there too.

How high a jump goes grows with the square of its speed: 1.41 times as fast is twice as high.
