#ifndef NGP_OWN_WORDS_H
#define NGP_OWN_WORDS_H
#include "text_file.h"

/* A file of texts of our own for Aki at home, in the form of the files on the disc: one key with one or two pages. */
struct OwnPage { const char *tags; int caption; }; /* voice tags, or the station take for a negative caption */
struct OwnWords {
    _Alignas(16) struct Header header;
    struct Key key;
    struct Pair part[2], cmd[2][3];
    char text[2][spoken_bytes];
};
/* The game finds the file one step later. It is known by the address of its name as well: both must stay. */
int own_words(struct OwnWords *w, const char *file, const char *key, const struct OwnPage *pages, int count);
void own_words_go(const char *file);           /* also where there is none */
int greet_twins(const char *file);
#endif
