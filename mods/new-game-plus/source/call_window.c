#define AE3_EXACT /* a name goes in as a whole structure */
#include "ae3_mod.h"

/* The window of a call asks for a key in the texts of the area. Ours are in a file of their own: text_addFile takes only one under
 * each name. */
typedef struct { _Alignas(16) char text[32]; } Name32;
const char *call_text_file(const char *file, const char *key);

AE3_WRAP(void, func_0038B5C0, (void *self, u32 window, const char *file, const char *key, Name32 style)) /* WindowManager_showMessage */
{
    AE3_NEXT(func_0038B5C0)(self, window, call_text_file(file, key), key, style);
}
