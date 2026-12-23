#pragma once

typedef struct {
    int count, columns, row_height, height;
} CatalogView;

int catalog_scroll_limit(CatalogView view);
int catalog_scroll_clamp(CatalogView view, int scroll);
int catalog_scroll_to_item(CatalogView view, int scroll, int index);
int catalog_view_hit(CatalogView view, int scroll, int column, int y, int row_content);
void catalog_visible_range(CatalogView view, int scroll, int *start, int *end);
