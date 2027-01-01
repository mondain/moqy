#ifndef MOQY_PACE_H
#define MOQY_PACE_H

#include <stdbool.h>

/* Decides when media is due: a fixed delay behind its arrival, so that an uneven
 * network does not show. All times are milliseconds, and the page's time is an
 * input. Zeroed is a fresh one. */
typedef struct moqy_pace {
    bool running;
    double offset;       /* media time plus this is page time */
    double window_start; /* the least time to spare since then, over all tracks */
    double least_spare;
} moqy_pace_t;

/* Records media that arrived with timestamp `pts`. */
void moqy_pace_arrived(moqy_pace_t *pace, double pts, double now);

/* The page time at which `pts` is due. Meaningful once media has arrived. */
double moqy_pace_due(const moqy_pace_t *pace, double pts);

/* Makes everything due this much later, to follow the sound card's clock. */
void moqy_pace_shift(moqy_pace_t *pace, double by);

/* Finds the largest picture with this aspect ratio that fits in the room there
 * is. `cell` is a character's width over its height. */
void moqy_fit(int max_columns, int max_rows, double aspect, double cell,
              int *columns, int *rows);

#endif
