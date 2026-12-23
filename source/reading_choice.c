#include "reading_choice.h"

ReadingState reading_state(ReadingItem item) {
    if (item.verified < 1 && !item.started) return READ_UNREAD;
    return item.pages > 0 && item.verified >= item.pages ? READ_FINISHED : READ_STARTED;
}

int reading_matches(ReadingItem item, ReadingFilter filter) {
    switch (filter) {
        case READ_IN_PROGRESS: return reading_state(item) == READ_STARTED;
        case READ_NOT_STARTED: return reading_state(item) == READ_UNREAD;
        case READ_DOWNLOADED: return item.saved > 0 && item.saved >= item.pages;
        default: return 1;
    }
}

// Feed in chronological chapter order; display filters and sort direction are independent.
void reading_choice_feed(ReadingChoice *c, ReadingItem item) {
    if (!item.available) return;
    ReadingState state = reading_state(item);
    if (state == READ_STARTED && (c->resume < 0 || item.touched >= c->resume_time)) {
        c->resume = item.index;
        c->resume_time = item.touched;
    }
    if (state == READ_FINISHED && (c->last_finished < 0 || item.touched >= c->finished_time)) {
        c->last_finished = item.index;
        c->finished_time = item.touched;
        c->next_unread = -1;
    }
    if (state == READ_UNREAD) {
        if (c->first_unread < 0) c->first_unread = item.index;
        if (c->last_finished >= 0 && c->next_unread < 0) c->next_unread = item.index;
    }
}

int reading_choice_target(const ReadingChoice *c, ReadingAction *action) {
    if (c->resume >= 0 && (c->last_finished < 0 || c->resume_time >= c->finished_time)) {
        *action = READ_RESUME; return c->resume;
    }
    if (c->next_unread >= 0) { *action = READ_OPEN_NEXT; return c->next_unread; }
    if (c->resume >= 0) { *action = READ_RESUME; return c->resume; }
    if (c->first_unread >= 0) {
        *action = READ_OPEN_FIRST;
        return c->first_unread;
    }
    *action = READ_NO_ACTION;
    return -1;
}
