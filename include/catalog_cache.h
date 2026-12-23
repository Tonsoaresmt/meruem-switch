#pragma once
#include <stdint.h>
#include "cJSON.h"

#define CATALOG_CACHE_SLOTS 6

typedef struct {
    cJSON *root;
    char search[96];
    int area, page, favorites;
    uint32_t received;
    uint64_t used;
} CatalogCacheEntry;

typedef struct {
    CatalogCacheEntry entries[CATALOG_CACHE_SLOTS];
    uint64_t clock;
} CatalogCache;

cJSON *catalog_cache_get(CatalogCache *cache, int area, int page, int favorites,
                        const char *search, uint32_t now, uint32_t ttl);
void catalog_cache_put(CatalogCache *cache, int area, int page, int favorites,
                       const char *search, uint32_t now, const cJSON *root);
void catalog_cache_invalidate(CatalogCache *cache, int only_favorites);
