#pragma once

typedef enum { READ_UNREAD, READ_STARTED, READ_FINISHED } ReadingState;
typedef enum { READ_ALL, READ_IN_PROGRESS, READ_NOT_STARTED, READ_DOWNLOADED, READ_FILTER_COUNT } ReadingFilter;
typedef enum { READ_NO_ACTION, READ_OPEN_FIRST, READ_RESUME, READ_OPEN_NEXT } ReadingAction;

typedef struct {
    int index, page, verified, pages, saved, available, started;
    double touched;
} ReadingItem;

typedef struct {
    int resume, last_finished, first_unread, next_unread;
    double resume_time, finished_time;
} ReadingChoice;

ReadingState reading_state(ReadingItem item);
int reading_matches(ReadingItem item, ReadingFilter filter);
void reading_choice_feed(ReadingChoice *choice, ReadingItem item);
int reading_choice_target(const ReadingChoice *choice, ReadingAction *action);

#define READING_CHOICE_EMPTY { .resume = -1, .last_finished = -1, .first_unread = -1, .next_unread = -1 }
