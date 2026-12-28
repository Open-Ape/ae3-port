# Examples for numbers: `values/`

Each of these is the `values.json` of the mod `moon-jump`, with its usual settings, on the American disc. Here the mod has one more setting, `speed`: a number
from 0 to 1000 that is 2.5. In place of the game there are the numbers in `values/memory.txt`, and code from 00100000 to 0062A000. The last column has the
address of the first number, its kind, and the numbers from there on.

| File | `state` | `why` | The sentence | What stands there afterwards |
|---|---|---|---|---|
| `values/good-everything.json` | fits |  |  | 0062A0F0 f32 0.5, 0062A0F4 s16 10 25 40, 0062A0FC u8 0 2, 0062A100 f32 9, 0062A104 f32 2, 0062A108 u32 0 |
| `values/good-nothing-in-it.json` | fits |  |  |  |
| `values/good-only-for-another-disc.json` | fits |  |  |  |
| `values/good-a-number-with-a-fraction.json` | fits |  |  | 0062A10C f32 6.3 |
| `values/good-a-setting-is-rounded.json` | fits |  |  | 0062A0F4 s16 3 |
| `values/good-small-letters-in-the-address.json` | fits |  |  | 0062A0FC u8 7 |
| `values/value-another-number-is-there.json` | left out | value | It does not fit the American version: at 0062A0F0 there is 1, not 1.5. |  |
| `values/value-the-second-of-three-is-wrong.json` | left out | value | It does not fit the American version: at 0062A0F6 there is 20, not 21. |  |
| `values/value-nothing-is-there.json` | left out | value | It does not fit the American version, which has nothing at 0062B000. |  |
| `values/broken-in-the-code.json` | left out | broken | values.json, line 3, column 11: at 001000A8 there is code, and only numbers can be changed. |  |
| `values/broken-number-of-a-calculation.json` | left out | broken | values.json, line 3, column 11: the number at 0062A110 is part of a calculation, and changing that needs program code. |  |
| `values/broken-the-same-number-twice.json` | left out | broken | values.json, line 15, column 11: there is an entry for this number already. |  |
| `values/broken-no-list.json` | left out | broken | values.json, line 1, column 1: a list in [ ] has to stand here. |  |
| `values/broken-no-was.json` | left out | broken | values.json, line 2, column 3: "was" is missing. |  |
| `values/broken-address-too-short.json` | left out | broken | values.json, line 3, column 11: an address has eight hexadecimal digits. |  |
| `values/broken-address-between-two.json` | left out | broken | values.json, line 3, column 11: the address of a number of 4 bytes is a multiple of 4. |  |
| `values/broken-kind-unknown.json` | left out | broken | values.json, line 4, column 13: this has to be u8, s8, u16, s16, u32, s32 or f32. |  |
| `values/broken-number-does-not-fit.json` | left out | broken | values.json, line 6, column 11: a u8 is a whole number from 0 to 255. |  |
| `values/broken-fraction-in-a-whole-number.json` | left out | broken | values.json, line 6, column 11: a u8 is a whole number from 0 to 255. |  |
| `values/broken-setting-does-not-fit.json` | left out | broken | values.json, line 6, column 11: a u8 is a whole number from 0 to 255, and the setting speed goes from 0 to 1000. |  |
| `values/broken-fewer-numbers.json` | left out | broken | values.json, line 1, column 64: there have to be as many numbers as in "was", which are 3. |  |
| `values/broken-setting-unknown.json` | left out | broken | values.json, line 6, column 11: mod.json has no setting with the key colour. |  |
| `values/broken-choice-as-a-number.json` | left out | broken | values.json, line 6, column 11: the setting height is a choice. Here the number for each of them has to stand. |  |
| `values/broken-choice-missing.json` | left out | broken | values.json, line 1, column 66: the number for moon is missing. |  |
