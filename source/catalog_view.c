#include "catalog_view.h"

int catalog_scroll_limit(CatalogView view) {
    int rows = view.count > 0 ? (view.count - 1) / view.columns + 1 : 0;
    int overflow = rows * view.row_height - view.height;
    return overflow > 0 ? overflow : 0;
}

int catalog_scroll_clamp(CatalogView view, int scroll) {
    int max = catalog_scroll_limit(view);
    return scroll < 0 ? 0 : scroll > max ? max : scroll;
}

int catalog_scroll_to_item(CatalogView view, int scroll, int index) {
    if (index < 0 || index >= view.count) return catalog_scroll_clamp(view, scroll);
    int top = (index / view.columns) * view.row_height;
    int bottom = top + view.row_height;
    if (top < scroll) scroll = top;
    else if (bottom > scroll + view.height) scroll = bottom - view.height;
    return catalog_scroll_clamp(view, scroll);
}

int catalog_view_hit(CatalogView view, int scroll, int column, int y, int row_content) {
    if (y < 0 || y >= view.height || column < 0 || column >= view.columns) return -1;
    int pos = catalog_scroll_clamp(view, scroll) + y;
    if (pos % view.row_height >= row_content) return -1;
    int index = (pos / view.row_height) * view.columns + column;
    return index < view.count ? index : -1;
}

void catalog_visible_range(CatalogView view, int scroll, int *start, int *end) {
    scroll = catalog_scroll_clamp(view, scroll);
    *start = scroll / view.row_height * view.columns;
    *end = ((scroll + view.height - 1) / view.row_height + 1) * view.columns;
    if (*end > view.count) *end = view.count;
}
