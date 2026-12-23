#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
bool badge_jpeg_decode(const uint8_t *data, size_t len, uint16_t *out);
/* Returns a heap-owned, gallery-compatible JPEG or NULL. */
uint8_t *badge_jpeg_preview(const uint16_t *pixels, int w, int h, size_t cap, size_t *len);
