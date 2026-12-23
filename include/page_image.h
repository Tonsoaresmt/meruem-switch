#pragma once
#include <stddef.h>
#include <stdint.h>

// Read dimensions without decoding or allocating pixel buffers.
int page_image_size(const unsigned char *data, size_t len, uint32_t *w, uint32_t *h);
int page_image_target(uint32_t w, uint32_t h, int max_width, int max_height, int *dw, int *dh);
