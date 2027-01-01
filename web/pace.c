#include "pace.h"

#include <math.h>

/* How far playback stays behind arrival. */
static const double BUFFER = 300;
/* Time to spare beyond the buffer that is not worth a skip. */
static const double SLACK = 500;
/* How long there must be time to spare before playback skips forward. A track
 * may send a group of pictures at a time, and this must outlast one. */
static const double WINDOW = 5000;
/* Timestamps this far out have jumped. */
static const double JUMP = 10000;

static void restart(moqy_pace_t *pace, double pts, double now)
{
    pace->running = true;
    pace->offset = now + BUFFER - pts;
    pace->window_start = now;
    pace->least_spare = INFINITY;
}

void moqy_pace_arrived(moqy_pace_t *pace, double pts, double now)
{
    if (!pace->running) {
        restart(pace, pts, now);
        return;
    }
    double spare = pts + pace->offset - now;
    if (spare < 0 || spare > JUMP) {
        restart(pace, pts, now);
        return;
    }
    if (spare < pace->least_spare) pace->least_spare = spare;
    if (now - pace->window_start < WINDOW) return;
    /* Playback may have begun with old media, which puts it far behind live. */
    if (pace->least_spare > BUFFER + SLACK)
        pace->offset -= pace->least_spare - BUFFER;
    pace->window_start = now;
    pace->least_spare = INFINITY;
}

double moqy_pace_due(const moqy_pace_t *pace, double pts)
{
    return pts + pace->offset;
}

void moqy_pace_shift(moqy_pace_t *pace, double by)
{
    pace->offset += by;
}

void moqy_fit(int max_columns, int max_rows, double aspect, double cell,
              int *columns, int *rows)
{
    if (!(aspect > 0) || !(cell > 0)) {
        *columns = max_columns;
        *rows = max_rows;
        return;
    }
    double wide = fmin(max_columns, max_rows * aspect / cell);
    *columns = (int)fmax(1, floor(wide));
    *rows = (int)fmin(max_rows, fmax(1, round(*columns * cell / aspect)));
}
