#include "catalog_cache.h"
#include <stdio.h>
#include <string.h>

static int matches(const CatalogCacheEntry *e, int area, int page, int favorites, const char *search) {
    return e->root && e->area == area && e->page == page && e->favorites == favorites &&
           !strcmp(e->search, search);
}

cJSON *catalog_cache_get(CatalogCache *cache, int area, int page, int favorites,
                        const char *search, uint32_t now, uint32_t ttl) {
    for (int i = 0; i < CATALOG_CACHE_SLOTS; i++) {
        CatalogCacheEntry *e = &cache->entries[i];
        if (!matches(e, area, page, favorites, search) || now - e->received >= ttl) continue;
        e->used = ++cache->clock;
        return cJSON_Duplicate(e->root, 1);
    }
    return NULL;
}

void catalog_cache_put(CatalogCache *cache, int area, int page, int favorites,
                       const char *search, uint32_t now, const cJSON *root) {
    if (!root || strlen(search) >= sizeof(cache->entries[0].search)) return;
    CatalogCacheEntry *victim = &cache->entries[0];
    for (int i = 0; i < CATALOG_CACHE_SLOTS; i++) {
        CatalogCacheEntry *e = &cache->entries[i];
        if (matches(e, area, page, favorites, search)) { victim = e; break; }
        if (!e->root || (victim->root && e->used < victim->used)) victim = e;
    }
    cJSON *copy = cJSON_Duplicate(root, 1);
    if (!copy) return;
    cJSON_Delete(victim->root);
    *victim = (CatalogCacheEntry){.root=copy, .area=area, .page=page, .favorites=favorites,
        .received=now, .used=++cache->clock};
    snprintf(victim->search, sizeof(victim->search), "%s", search);
}

void catalog_cache_invalidate(CatalogCache *cache, int only_favorites) {
    for (int i = 0; i < CATALOG_CACHE_SLOTS; i++) {
        CatalogCacheEntry *e = &cache->entries[i];
        if (only_favorites && !e->favorites) continue;
        cJSON_Delete(e->root);
        *e = (CatalogCacheEntry){0};
    }
}
