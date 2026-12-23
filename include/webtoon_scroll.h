#pragma once

float webtoon_limit(float height, int viewport);
int webtoon_step(float *pan, float delta, float limit, float neighbor_limit, float seam);
