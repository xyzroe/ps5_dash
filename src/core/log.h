/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PS5DASH_LOG_H
#define PS5DASH_LOG_H
#include <stddef.h>
/* opens <path> for appending (NULL = stderr only); keeps the last lines in memory for reports */
void log_open(const char *path);
void lg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* copies the in-memory tail (oldest first) into out; returns length */
size_t log_tail(char *out, size_t cap);
#endif
