/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "minire.h"
#include <ctype.h>
#include <string.h>

/* length of the atom at p (0 at end) */
static int atom_len(const char *p) {
    if (!*p) return 0;
    if (*p == '\\') return p[1] ? 2 : 1;
    if (*p == '[') {
        const char *q = p + 1;
        if (*q == '^') q++;
        if (*q == ']') q++;
        while (*q && *q != ']') q += (*q == '\\' && q[1]) ? 2 : 1;
        return *q ? (int)(q - p + 1) : (int)(q - p);
    }
    return 1;
}

static int esc_class(char e, int c) {
    switch (e) {
    case 'd': return c >= '0' && c <= '9';   /* no isdigit/isalnum: not in the verified import list */
    case 'w': return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    case 's': return isspace(c) != 0;
    default:  return tolower(c) == tolower((unsigned char)e);
    }
}

static int atom_hit(const char *p, int n, int c) {
    c = (unsigned char)c;
    if (*p == '.') return n == 1 ? c != '\n' : 0;
    if (*p == '\\') return n == 2 ? esc_class(p[1], c) : c == '\\';
    if (*p == '[') {
        const char *q = p + 1, *end = p + n - 1;
        int neg = 0, hit = 0;
        if (*q == '^') { neg = 1; q++; }
        while (q < end) {
            if (*q == '\\' && q + 1 < end) { if (esc_class(q[1], c)) hit = 1; q += 2; continue; }
            if (q + 2 < end && q[1] == '-') {
                int lo = tolower((unsigned char)q[0]), hi = tolower((unsigned char)q[2]), lc = tolower(c);
                if (lc >= lo && lc <= hi) hit = 1;
                lo = toupper((unsigned char)q[0]); hi = toupper((unsigned char)q[2]);
                if (c >= lo && c <= hi) hit = 1;
                q += 3; continue;
            }
            if (tolower((unsigned char)*q) == tolower(c)) hit = 1;
            q++;
        }
        return hit != neg;
    }
    return tolower((unsigned char)*p) == tolower(c);
}

static int match_here(const char *p, const char *t, const char *end, int depth) {
    if (depth > 200) return 0;
    for (;;) {
        if (!*p) return 1;
        if (p[0] == '$' && !p[1]) return t == end;
        int n = atom_len(p);
        char q = p[n];
        if (q == '*' || q == '+' || q == '?') {
            int min = q == '+', max = q == '?' ? 1 : 1 << 30, k = 0;
            const char *s = t;
            while (k < max && s < end && atom_hit(p, n, *s)) { s++; k++; }
            for (; k >= min; k--, s--) if (match_here(p + n + 1, s, end, depth + 1)) return 1;
            return 0;
        }
        if (t >= end || !atom_hit(p, n, *t)) return 0;
        p += n; t++;
    }
}

int mre_match(const char *pat, const char *text, size_t len) {
    if (!pat || !*pat) return 1;
    if (!text) { text = ""; len = 0; }
    const char *end = text + len;
    if (*pat == '^') return match_here(pat + 1, text, end, 0);
    for (const char *t = text;; t++) {
        if (match_here(pat, t, end, 0)) return 1;
        if (t >= end) return 0;
    }
}
