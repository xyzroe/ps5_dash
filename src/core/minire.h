/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Tiny regex matcher for signature fields (regcomp is not in the console-verified import list).
   Supports: literals, ., [abc] [a-z] [^x], \d \w \s \. (escapes), * + ? after an atom, ^ and $ anchors.
   No groups/alternation. Matching is case-insensitive (signatures match names, headers, titles, banners). */
#ifndef PS5DASH_MINIRE_H
#define PS5DASH_MINIRE_H
#include <stddef.h>
/* 1 = pattern matches somewhere in text[0..len), 0 = no; NULL/empty pattern matches everything */
int mre_match(const char *pat, const char *text, size_t len);
#endif
