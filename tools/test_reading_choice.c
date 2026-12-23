#include "reading_choice.h"
#include <assert.h>
#include <stdio.h>

static void feed(ReadingChoice *choice, int index, int verified, double touched, int available) {
    reading_choice_feed(choice, (ReadingItem){.index=index,.page=10,.verified=verified,
        .pages=10,.touched=touched,.available=available});
}

int main(void) {
    ReadingAction action;
    ReadingChoice choice=READING_CHOICE_EMPTY;
    feed(&choice,0,0,0,0);
    feed(&choice,1,0,0,1);
    assert(reading_choice_target(&choice,&action)==1 && action==READ_OPEN_FIRST);
    feed(&choice,2,10,1,1);
    feed(&choice,3,0,0,0);
    feed(&choice,4,0,0,1);
    assert(reading_choice_target(&choice,&action)==4 && action==READ_OPEN_NEXT);
    feed(&choice,5,8,2,1);
    assert(reading_choice_target(&choice,&action)==5 && action==READ_RESUME);
    feed(&choice,6,10,4,1);
    feed(&choice,7,0,0,1);
    feed(&choice,8,1,3,1);
    assert(reading_choice_target(&choice,&action)==7 && action==READ_OPEN_NEXT);
    choice=(ReadingChoice)READING_CHOICE_EMPTY;
    feed(&choice,0,10,1,1);
    assert(reading_choice_target(&choice,&action)==-1 && action==READ_NO_ACTION);
    choice=(ReadingChoice)READING_CHOICE_EMPTY;
    feed(&choice,0,0,0,1);
    feed(&choice,1,10,1,1);
    assert(reading_choice_target(&choice,&action)==0 && action==READ_OPEN_FIRST);

    assert(reading_state((ReadingItem){.page=10,.pages=10,.verified=0})==READ_UNREAD);
    assert(reading_state((ReadingItem){.page=10,.pages=10,.verified=9})==READ_STARTED);
    assert(reading_state((ReadingItem){.page=2,.pages=10,.verified=10})==READ_FINISHED);
    assert(reading_state((ReadingItem){.page=1,.pages=0,.verified=1})==READ_STARTED);
    assert(reading_matches((ReadingItem){.pages=9,.saved=9},READ_DOWNLOADED));
    assert(!reading_matches((ReadingItem){.pages=9,.saved=8},READ_DOWNLOADED));
    assert(!reading_matches((ReadingItem){.pages=9,.saved=-1},READ_DOWNLOADED));
    assert(reading_matches((ReadingItem){.pages=9,.verified=1},READ_IN_PROGRESS));
    assert(!reading_matches((ReadingItem){.pages=9,.verified=9},READ_NOT_STARTED));
    assert(!reading_matches((ReadingItem){.pages=9,.verified=1},READ_NOT_STARTED));
    assert(reading_matches((ReadingItem){.pages=9,.verified=0},READ_NOT_STARTED));
    ReadingItem one_strip = {.index=0,.available=1,.page=1,.pages=1,.started=1};
    assert(reading_state(one_strip)==READ_STARTED);
    assert(reading_matches(one_strip,READ_IN_PROGRESS) && !reading_matches(one_strip,READ_NOT_STARTED));
    one_strip.verified=1;
    assert(reading_state(one_strip)==READ_FINISHED);
    puts("PASS: first/resume/next, no access, incomplete or failed page, completion and downloaded filters");
}
