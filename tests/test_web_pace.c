#include "pace.h"

#include <assert.h>
#include <math.h>

static int near(double a, double b) { return fabs(a - b) < 0.001; }

int main(void)
{
    /* Media plays a fixed delay after the first arrival. */
    moqy_pace_t pace = {0};
    moqy_pace_arrived(&pace, 5000, 100);
    assert(near(moqy_pace_due(&pace, 5000), 400));
    moqy_pace_arrived(&pace, 5040, 250);
    assert(near(moqy_pace_due(&pace, 5040), 440));

    /* Media that comes too late makes it wait for a full buffer again. */
    moqy_pace_arrived(&pace, 5080, 500);
    assert(near(moqy_pace_due(&pace, 5080), 800));

    /* So does a jump in the timestamps, either way. */
    moqy_pace_arrived(&pace, 90000, 520);
    assert(near(moqy_pace_due(&pace, 90000), 820));
    moqy_pace_arrived(&pace, 0, 540);
    assert(near(moqy_pace_due(&pace, 0), 840));

    /* A start with two seconds of old media is made up for, once a whole window has
     * had time to spare. */
    pace = (moqy_pace_t){0};
    for (int i = 0; i < 50; ++i) moqy_pace_arrived(&pace, i * 40, 0);
    double pts = 2000;
    double now = 0;
    for (; now <= 12000; now += 40, pts += 40) moqy_pace_arrived(&pace, pts, now);
    assert(near(moqy_pace_due(&pace, pts) - now, 300));

    /* A track that comes four seconds at a time holds the other one back,
     * and playback settles. */
    pace = (moqy_pace_t){0};
    double settled = 0;
    for (int t = 0; t <= 60000; t += 40) {
        moqy_pace_arrived(&pace, t, t);
        if (t && t % 4000 == 0) moqy_pace_arrived(&pace, t - 4000, t);
        if (t == 20000) settled = pace.offset;
    }
    assert(near(pace.offset, settled));
    assert(near(moqy_pace_due(&pace, 0), 4300));

    /* The sound card's clock leads. */
    moqy_pace_shift(&pace, 7);
    assert(near(moqy_pace_due(&pace, 0), 4307));

    int columns, rows;
    moqy_fit(200, 50, 16.0 / 9, 0.5, &columns, &rows);
    assert(columns == 177 && rows == 50);
    moqy_fit(80, 50, 16.0 / 9, 0.5, &columns, &rows);
    assert(columns == 80 && rows == 23);
    moqy_fit(1, 1, 16.0 / 9, 0.5, &columns, &rows);
    assert(columns == 1 && rows == 1);
    moqy_fit(80, 24, 0, 0.5, &columns, &rows);
    assert(columns == 80 && rows == 24);
    return 0;
}
