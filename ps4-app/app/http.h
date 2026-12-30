#pragma once
#include <stdbool.h>
#include <stddef.h>

// Download url and give it to write() piece by piece. Returns 0, or a negative error.
int http_get(const char *url, bool (*write)(const void *, size_t));
