/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PS5DASH_LOG_H
#define PS5DASH_LOG_H
#include <stddef.h>
/* opens <path> for appending (NULL = stderr only); keeps the last lines in memory for reports */
void log_open(const char *path);
void lg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* like lg(), but at most `max` lines per `window_s` seconds per key; the rest are counted and
   summarised ("N more suppressed") by the first line of the next window */
void lg_limited(const char *key, int max, int window_s, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
/* whole log file of this run (prev=0) or of the previous run (prev=1); malloc'ed, NULL if absent. caller frees */
char *log_file_read(int prev, size_t *len);
/* copies the in-memory tail (oldest first) into out; returns length */
size_t log_tail(char *out, size_t cap);
#endif
