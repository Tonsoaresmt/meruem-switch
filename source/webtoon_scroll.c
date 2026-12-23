#include "webtoon_scroll.h"

float webtoon_limit(float height, int viewport) {
    return height > viewport ? (height - viewport) * 0.5f : 0.0f;
}

int webtoon_step(float *pan, float delta, float limit, float neighbor_limit, float seam) {
    float margin = neighbor_limit > 0 ? seam : 0;
    float value = *pan + delta;
    if (value < -limit - margin) {
        if (delta < 0 && margin > 0) {
            value = neighbor_limit + margin + (value + limit + margin);
            *pan = value > -neighbor_limit ? value : -neighbor_limit;
            return 1;
        }
        if (delta <= 0) value = -limit;
    }
    if (value > limit + margin) {
        if (delta > 0 && margin > 0) {
            value = -neighbor_limit - margin + (value - limit - margin);
            *pan = value < neighbor_limit ? value : neighbor_limit;
            return -1;
        }
        if (delta >= 0) value = limit;
    }
    *pan = value;
    return 0;
}
