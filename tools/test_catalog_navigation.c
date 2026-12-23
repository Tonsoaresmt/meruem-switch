#include "catalog_view.h"
#include "catalog_cache.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

static void verify_view(CatalogView view) {
    int limit = catalog_scroll_limit(view);
    assert(catalog_scroll_clamp(view, -1000) == 0);
    assert(catalog_scroll_clamp(view, limit + 1000) == limit);
    for (int scroll = 0; scroll <= limit; scroll += 17) {
        int first, end;
        catalog_visible_range(view, scroll, &first, &end);
        assert(first >= 0 && first <= end && end <= view.count);
        assert(catalog_view_hit(view, scroll, 0, -1, view.row_height) == -1);
        assert(catalog_view_hit(view, scroll, 0, view.height, view.row_height) == -1);
        for (int y = 0; y < view.height; y += 29) {
            for (int col = 0; col < view.columns; col++) {
                int selected = catalog_view_hit(view, scroll, col, y, view.row_height - 5);
                int expected = ((scroll+y)/view.row_height)*view.columns + col;
                if ((scroll+y)%view.row_height >= view.row_height-5 || expected >= view.count)
                    assert(selected == -1);
                else assert(selected == expected && selected >= first && selected < end);
            }
        }
    }
    for (int i=0;i<view.count;i++) {
        int scroll=catalog_scroll_to_item(view,limit,i);
        int top=(i/view.columns)*view.row_height;
        assert(scroll>=0 && scroll<=limit && top>=scroll && top+view.row_height<=scroll+view.height);
    }
}

static void verify_cache(void) {
    CatalogCache cache={0};
    cJSON *root=cJSON_Parse("{\"series\":[{\"id\":\"fixture\"}],\"totalPages\":12}");
    assert(root);
    for (int i=0;i<CATALOG_CACHE_SLOTS;i++)
        catalog_cache_put(&cache,1,i,0,"",100,root);
    cJSON *first=catalog_cache_get(&cache,1,0,0,"",110,50);
    assert(first);
    cJSON_DeleteItemFromObjectCaseSensitive(first,"series");
    cJSON_Delete(first);
    catalog_cache_put(&cache,1,10,1,"",112,root);
    assert(!catalog_cache_get(&cache,1,1,0,"",113,50));
    assert(!catalog_cache_get(&cache,0,0,0,"",113,50));
    assert(!catalog_cache_get(&cache,1,0,0,"HQ",113,50));
    assert(!catalog_cache_get(&cache,1,10,0,"",113,50));
    first=catalog_cache_get(&cache,1,0,0,"",113,50);
    assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(first,"series"))==1);
    cJSON_Delete(first);
    catalog_cache_invalidate(&cache,1);
    assert(!catalog_cache_get(&cache,1,10,1,"",114,50));
    assert(!catalog_cache_get(&cache,1,0,0,"",150,50));
    catalog_cache_put(&cache,2,0,0,"busca",UINT32_MAX-10,root);
    first=catalog_cache_get(&cache,2,0,0,"busca",3,20);
    assert(first);
    cJSON_Delete(first);
    catalog_cache_invalidate(&cache,0);
    assert(!catalog_cache_get(&cache,2,0,0,"busca",4,20));
    cJSON_Delete(root);
}

int main(void) {
    for (int count=0;count<=80;count++) {
        verify_view((CatalogView){count,3,361,1094});
        verify_view((CatalogView){count,5,388,534});
        verify_view((CatalogView){count,1,74,538});
        verify_view((CatalogView){count,1,74,1098});
    }
    verify_cache();
    puts("PASS: pixel scrolling, covered hitboxes, final partial rows, controller selection and cache eviction/expiry/isolation");
}
