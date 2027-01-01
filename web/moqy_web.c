/* moqy in a web page: the same receiver and renderer as the terminal client. The
 * browser carries the session and decodes; see page.js for what it lends. The
 * page calls the moqy_web_* functions, all on its one thread. */
#include "namespace.h"
#include "pace.h"
#include "render.h"

#include <moq/endpoint.h>
#include <moq/media_receiver.h>

#include <emscripten.h>

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAX_TRACKS = 32, WAVE_ROWS = 5, WAVE_SAMPLES = 4096, WAVE_COLUMNS = 160,
    MAX_WAITING = 512, MAX_UNDECODED = 300, MAX_SIDE = 16384
};

/* What the page does for us. None of these call back before they return. */
EM_JS(void, page_say, (const char *text, int bad), {
    Module.page.say(UTF8ToString(text), bad !== 0);
});
EM_JS(void, page_track, (const char *text), { Module.page.track(UTF8ToString(text)); });
EM_JS(void, page_open_video, (int id, const char *codec, const uint8_t *config, int length), {
    Module.page.openVideo(id, UTF8ToString(codec), HEAPU8.slice(config, config + length));
});
EM_JS(void, page_open_audio, (int id, const char *codec, int rate, int channels,
                              const uint8_t *config, int length), {
    Module.page.openAudio(id, UTF8ToString(codec), rate, channels,
                          HEAPU8.slice(config, config + length));
});
EM_JS(void, page_close_decoder, (int id), { Module.page.closeDecoder(id); });
/* Returns how many chunks wait to be decoded. */
EM_JS(int, page_decode, (int id, double pts_us, int key, const uint8_t *data, int length), {
    return Module.page.decode(id, pts_us, key !== 0, HEAPU8.slice(data, data + length));
});
/* The sound card's clock in milliseconds, or -1 when it does not run. */
EM_JS(double, page_card_clock, (void), { return Module.page.cardClock(); });
/* How long until what is played now is heard. */
EM_JS(double, page_card_delay, (void), { return Module.page.cardDelay(); });
EM_JS(void, page_play, (double at, int rate, int channels, int frames, const float *samples), {
    Module.page.play(at, rate, channels, frames, samples);
});
EM_JS(void, page_hush, (void), { Module.page.hush(); });
EM_JS(void, page_draw, (const char *picture, const char *wave), {
    Module.page.draw(UTF8ToString(picture), UTF8ToString(wave));
});

typedef struct track {
    moq_media_track_t *handle;
    const moq_media_track_desc_t *desc;
    bool video;
    bool usable;
    int decoder;          /* what the page calls its decoder, or 0 when not playing */
    bool decoded;         /* this decoder has given something */
    bool need_key;
    bool warned;
    uint8_t *config;      /* what the decoder was set up with */
    size_t config_length;
} track_t;

/* Decoded media that is not due yet, oldest first. */
typedef struct waiting {
    double pts;
    void *data;
    size_t count;
} waiting_t;

typedef struct queue {
    waiting_t items[MAX_WAITING];
    size_t first;
    size_t count;
} queue_t;

typedef struct app {
    moq_endpoint_t *endpoint;
    moq_media_receiver_t *receiver;
    char *name;
    moq_bytes_t parts[MAX_TRACKS];
    track_t tracks[MAX_TRACKS];
    size_t track_count;
    bool catalog;
    bool playing;
    bool waveform;
    int columns;
    int rows;
    double cell;
    moqy_pace_t pace;
    queue_t pictures;     /* text */
    queue_t waves;        /* samples of one channel */
    char *picture;        /* what shows now */
    int16_t recent[WAVE_SAMPLES];
    size_t recent_count;
    double card_end;      /* when the card runs out of sound, by its clock */
    double last_draw;
    unsigned long long frames;
    unsigned long long audio_blocks;
} app_t;

static app_t *app;
/* Never reused, so what an old decoder still gives finds no track. */
static int last_decoder;

static void say(bool bad, const char *format, ...)
{
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    page_say(text, bad);
}

/* -- Waiting media ----------------------------------------------------- */

static void queue_drop(queue_t *queue)
{
    free(queue->items[queue->first].data);
    queue->first = (queue->first + 1) % MAX_WAITING;
    queue->count--;
}

static void queue_clear(queue_t *queue)
{
    while (queue->count) queue_drop(queue);
}

/* Takes ownership of `data`. */
static void queue_add(queue_t *queue, double pts, void *data, size_t count)
{
    if (queue->count == MAX_WAITING) queue_drop(queue);
    queue->items[(queue->first + queue->count++) % MAX_WAITING] =
        (waiting_t){pts, data, count};
}

/* Passes over all that is due but the last of it. True when that is there. */
static bool queue_due(queue_t *queue, double now)
{
    bool due = false;
    while (queue->count &&
           moqy_pace_due(&app->pace, queue->items[queue->first].pts) <= now) {
        due = true;
        size_t next = (queue->first + 1) % MAX_WAITING;
        if (queue->count == 1 ||
            moqy_pace_due(&app->pace, queue->items[next].pts) > now)
            break;
        queue_drop(queue);
    }
    return due;
}

/* -- Tracks ------------------------------------------------------------ */

static bool has_prefix(moq_bytes_t codec, const char *prefix)
{
    size_t length = strlen(prefix);
    return codec.data && codec.len >= length && !memcmp(codec.data, prefix, length);
}

/* The codec as browsers spell it, or false when moqy does not play it. */
static bool codec_name(const track_t *track, char *out, size_t capacity)
{
    static const char *const video[] = {"avc1", "avc3", "hvc1", "hev1", "av01"};
    moq_bytes_t codec = track->desc->codec;
    if (codec.len >= capacity) return false;
    bool known = false;
    if (track->video) {
        for (size_t i = 0; i < sizeof(video) / sizeof(*video); ++i)
            known = known || has_prefix(codec, video[i]);
    } else if (has_prefix(codec, "opus") || has_prefix(codec, "Opus")) {
        snprintf(out, capacity, "opus");
        return true;
    } else {
        known = has_prefix(codec, "mp4a");
    }
    if (known) snprintf(out, capacity, "%.*s", (int)codec.len, (const char *)codec.data);
    return known;
}

static bool set_config(track_t *track, moq_bytes_t config)
{
    uint8_t *copy = malloc(config.len ? config.len : 1);
    if (!copy) return false;
    if (config.len) memcpy(copy, config.data, config.len);
    free(track->config);
    track->config = copy;
    track->config_length = config.len;
    return true;
}

static void open_decoder(track_t *track)
{
    const moq_media_track_desc_t *desc = track->desc;
    char codec[64];
    if (!codec_name(track, codec, sizeof(codec))) return;
    if (track->decoder) page_close_decoder(track->decoder);
    track->decoder = ++last_decoder;
    track->decoded = false;
    track->need_key = track->video;
    const uint8_t *config = track->config;
    int length = (int)track->config_length;
    if (track->video) {
        /* Only an avcC or hvcC record, which begin with a version of 1, says how
         * the stream is packed. Anything else comes in the stream as well. */
        bool record = length && config[0] == 1 && !has_prefix(desc->codec, "av01");
        page_open_video(track->decoder, codec, config, record ? length : 0);
        return;
    }
    int rate = desc->cmaf && desc->cmaf->samplerate ? (int)desc->cmaf->samplerate
             : desc->has_samplerate ? (int)desc->samplerate : 48000;
    int channels = desc->cmaf ? (int)desc->cmaf->channel_count : 0;
    if (!channels && desc->channel_config.len == 1)
        channels = desc->channel_config.data[0] - '0';
    if (channels < 1 || channels > 8) channels = 2;
    bool opus = !strcmp(codec, "opus");
    page_open_audio(track->decoder, codec, rate, channels, config, opus ? 0 : length);
}

static void close_track(track_t *track)
{
    if (track->decoder) page_close_decoder(track->decoder);
    track->decoder = 0;
    track->usable = false;
    free(track->config);
    track->config = NULL;
    track->config_length = 0;
}

static track_t *find_track(const moq_media_track_t *handle)
{
    for (size_t i = 0; i < app->track_count; ++i)
        if (app->tracks[i].handle == handle) return &app->tracks[i];
    return NULL;
}

static track_t *find_decoder(int id)
{
    for (size_t i = 0; app && id && i < app->track_count; ++i)
        if (app->tracks[i].decoder == id) return &app->tracks[i];
    return NULL;
}

/* Plays the first usable track of a kind, unless one plays already. */
static void choose(bool video)
{
    for (size_t i = 0; i < app->track_count; ++i)
        if (app->tracks[i].video == video && app->tracks[i].decoder) return;
    for (size_t i = 0; i < app->track_count; ++i) {
        track_t *track = &app->tracks[i];
        if (track->video != video || !track->usable) continue;
        moq_result_t rc = moq_media_receiver_subscribe_track(app->receiver,
                                                              track->handle, NULL);
        if (rc == MOQ_OK && !set_config(track, track->desc->codec_config))
            rc = MOQ_ERR_NOMEM;
        if (rc == MOQ_OK) {
            open_decoder(track);
            return;
        }
        track->usable = false;
        say(true, "track subscribe failed: %s", moq_strerror(rc));
    }
}

static void add_track(const moq_media_track_event_t *event)
{
    const moq_media_track_desc_t *desc = event->desc;
    moq_media_type_t type = desc->info.media_type;
    if (app->track_count == MAX_TRACKS ||
        (type != MOQ_MEDIA_TYPE_VIDEO && type != MOQ_MEDIA_TYPE_AUDIO))
        return;
    track_t *track = &app->tracks[app->track_count++];
    *track = (track_t){.handle = event->track, .desc = desc,
                       .video = type == MOQ_MEDIA_TYPE_VIDEO};
    char codec[64];
    bool known = codec_name(track, codec, sizeof(codec));
    bool encrypted = (desc->cmaf && desc->cmaf->has_cenc) ||
                     desc->content_protection_ref_id_count;
    track->usable = known && !encrypted;

    char size[32] = "";
    if (track->video && desc->has_width && desc->has_height)
        snprintf(size, sizeof(size), " %ux%u", (unsigned)desc->width, (unsigned)desc->height);
    char text[512];
    snprintf(text, sizeof(text), "%.*s: %s %.*s%s%s", (int)desc->name.len,
             (const char *)desc->name.data, track->video ? "video" : "audio",
             (int)desc->codec.len, (const char *)desc->codec.data, size,
             encrypted ? " (encrypted)" : known ? "" : " (unsupported)");
    page_track(text);
}

static bool any_usable(void)
{
    for (size_t i = 0; i < app->track_count; ++i)
        if (app->tracks[i].usable) return true;
    return false;
}

static void poll_tracks(void)
{
    moq_media_track_event_t event;
    bool changed = false;
    while (moq_media_receiver_poll_track(app->receiver, &event, sizeof(event)) == MOQ_OK) {
        if (event.kind == MOQ_MEDIA_TRACK_ADDED && event.desc) {
            add_track(&event);
            changed = true;
        } else if (event.kind == MOQ_MEDIA_CATALOG_READY) {
            app->catalog = true;
            changed = true;
        } else if (event.kind == MOQ_MEDIA_TRACK_REMOVED ||
                   event.kind == MOQ_MEDIA_TRACK_ENDED ||
                   event.kind == MOQ_MEDIA_TRACK_LOCAL_FAILURE) {
            track_t *track = find_track(event.track);
            if (track) close_track(track);
            changed = true;
        }
    }
    if (!changed || !app->catalog) return;
    choose(true);
    choose(false);
    if (!any_usable())
        say(!app->playing, app->playing ? "The broadcast has ended"
                                        : "The broadcast has no track that moqy can play");
}

/* -- Receiving --------------------------------------------------------- */

static void feed(track_t *track, double pts_us, bool key, const uint8_t *data, size_t length)
{
    if (track->need_key && !key) return;
    track->need_key = false;
    int undecoded = page_decode(track->decoder, pts_us, key, data, (int)length);
    /* The browser cannot keep up: go on from the next key frame. */
    if (track->video && undecoded > MAX_UNDECODED) track->need_key = true;
}

/* LOC may carry the decoder's configuration with the media, not in the catalog. */
static void take_config(track_t *track, const moq_loc_metadata_t *loc)
{
    bool present = loc->present & (track->video ? MOQ_LOC_METADATA_HAS_VIDEO_CONFIG
                                                : MOQ_LOC_METADATA_HAS_AUDIO_CONFIG);
    moq_bytes_t config = track->video ? loc->video_config : loc->audio_config;
    if (!present || !config.len ||
        (config.len == track->config_length &&
         !memcmp(config.data, track->config, config.len)))
        return;
    if (set_config(track, config)) open_decoder(track);
}

static bool feed_object(track_t *track, const moq_media_object_t *object, double now)
{
    if (object->status != MOQ_OBJECT_NORMAL) return true;
    double pts = (double)object->presentation_time_us;
    if (object->packaging != MOQ_MEDIA_PACKAGING_CMAF) {
        if (!object->payload.len) return false;
        take_config(track, &object->metadata.loc);
        /* LOC timestamps are optional. Without one it plays as it comes. */
        if (!object->has_capture_time && !object->metadata.has_time_us)
            pts = floor(now * 1000);
        moqy_pace_arrived(&app->pace, pts / 1000, now);
        feed(track, pts, !track->video || object->keyframe, object->payload.data,
             object->payload.len);
        return true;
    }
    if (!object->fragment.data || object->mdat_offset > object->fragment.len ||
        object->mdat_len > object->fragment.len - object->mdat_offset ||
        !object->samples || !object->sample_count || !track->desc->info.timescale)
        return false;
    /* By its first sample: a long object is not late for being long. */
    moqy_pace_arrived(&app->pace, pts / 1000, now);
    const uint8_t *data = object->fragment.data + object->mdat_offset;
    double unit = 1e6 / track->desc->info.timescale;
    double decode_time = (double)object->decode_time_us;
    size_t offset = 0;
    for (size_t i = 0; i < object->sample_count; ++i) {
        const moq_cmaf_sample_t *sample = &object->samples[i];
        if (!sample->size || sample->size > object->mdat_len - offset) return false;
        /* sample_depends_on is 2 for a picture that needs no other. */
        bool key = i == 0 ? object->keyframe : (sample->flags >> 24 & 3) == 2;
        feed(track, floor(decode_time + sample->composition_offset * unit),
             !track->video || key, data + offset, sample->size);
        decode_time += sample->duration * unit;
        offset += sample->size;
    }
    return offset == object->mdat_len;
}

static void poll_objects(double now)
{
    moq_media_object_t object;
    while (moq_media_receiver_poll_object(app->receiver, &object, sizeof(object)) == MOQ_OK) {
        track_t *track = find_track(object.track);
        if (track && track->decoder && !feed_object(track, &object, now) && !track->warned) {
            say(true, "Some media of a track could not be unpacked");
            track->warned = true;
        }
        moq_media_object_cleanup(&object);
    }
}

/* -- Showing ----------------------------------------------------------- */

static bool shows_wave(void)
{
    return app->waveform || page_card_clock() < 0;
}

static void draw(double now)
{
    char wave[(WAVE_COLUMNS + 1) * WAVE_ROWS + 1];
    wave[0] = '\0';
    if (shows_wave()) {
        int columns = app->columns < WAVE_COLUMNS ? app->columns : WAVE_COLUMNS;
        moqy_waveform(app->recent, app->recent_count, columns, wave, sizeof(wave));
    }
    page_draw(app->picture ? app->picture : "", wave);
    app->last_draw = now;
}

static void say_playing(void)
{
    if (app->playing) return;
    app->playing = true;
    say(false, "Playing");
}

static void show_due(double now)
{
    bool changed = false;
    if (queue_due(&app->pictures, now)) {
        waiting_t *item = &app->pictures.items[app->pictures.first];
        free(app->picture);
        app->picture = item->data;
        item->data = NULL;
        queue_drop(&app->pictures);
        app->frames++;
        changed = true;
    }
    if (queue_due(&app->waves, now)) {
        waiting_t *item = &app->waves.items[app->waves.first];
        memcpy(app->recent, item->data, item->count * sizeof(int16_t));
        app->recent_count = item->count;
        queue_drop(&app->waves);
        changed = changed || now - app->last_draw >= 100;
    }
    if (!changed) return;
    draw(now);
    say_playing();
}

/* -- What the page calls ----------------------------------------------- */

static void finish(void)
{
    if (!app) return;
    for (size_t i = 0; i < app->track_count; ++i) close_track(&app->tracks[i]);
    page_hush();
    if (app->receiver) moq_media_receiver_destroy(app->receiver);
    if (app->endpoint) {
        moq_endpoint_stop(app->endpoint);
        moq_endpoint_destroy(app->endpoint);
    }
    queue_clear(&app->pictures);
    queue_clear(&app->waves);
    free(app->picture);
    free(app->name);
    free(app);
    app = NULL;
}

EMSCRIPTEN_KEEPALIVE const char *moqy_web_version(void) { return MOQY_VERSION; }

EMSCRIPTEN_KEEPALIVE void moqy_web_resize(int columns, int rows, double cell)
{
    if (!app) return;
    app->columns = columns < 1 ? 1 : columns > 1000 ? 1000 : columns;
    app->rows = rows < 1 ? 1 : rows > 500 ? 500 : rows;
    app->cell = cell;
}

/* Draws the sound instead of playing it, or not any more. */
EMSCRIPTEN_KEEPALIVE void moqy_web_waveform(int on)
{
    if (!app) return;
    app->waveform = on != 0;
    app->card_end = 0;
    page_hush();
    queue_clear(&app->waves);
    draw(emscripten_get_now());
}

/* Says why when it returns 0. */
EMSCRIPTEN_KEEPALIVE int moqy_web_start(const char *url, const char *name, int waveform)
{
    finish();
    if (strncmp(url, "https://", 8)) {
        say(true, "A web page can only use WebTransport: the relay must be an https:// address");
        return 0;
    }
    app = calloc(1, sizeof(*app));
    if (app) app->name = strdup(name);
    if (!app || !app->name) {
        finish();
        say(true, "out of memory");
        return 0;
    }
    app->waveform = waveform != 0;
    moqy_web_resize(80, 24, 0.5);
    int part_count = moqy_split_namespace(app->name, app->parts, MAX_TRACKS);
    if (part_count < 0) {
        finish();
        say(true, "invalid namespace");
        return 0;
    }

    moq_endpoint_cfg_t config;
    moq_endpoint_cfg_init_sized(&config, sizeof(config));
    config.url.data = (const uint8_t *)url;
    config.url.len = strlen(url);
    config.backend = MOQ_TRANSPORT_BACKEND_BROWSER;
    static const moq_version_t draft22 = MOQ_VERSION_DRAFT_22;
    config.versions.struct_size = sizeof(config.versions);
    config.versions.policy = MOQ_VERSION_POLICY_EXACT;
    config.versions.versions = &draft22;
    config.versions.version_count = 1;
    moq_result_t rc = moq_endpoint_connect(&config, &app->endpoint);
    if (rc == MOQ_OK) {
        moq_media_receiver_cfg_t receive;
        moq_media_receiver_cfg_init_live(&receive);
        receive.namespace_.parts = app->parts;
        receive.namespace_.count = (size_t)part_count;
        receive.auto_subscribe = false;
        rc = moq_media_receiver_attach(app->endpoint, &receive, &app->receiver);
    }
    if (rc != MOQ_OK) {
        finish();
        if (rc == MOQ_ERR_UNSUPPORTED)
            say(true, "This browser has no WebTransport");
        else
            say(true, "connect failed: %s", moq_strerror(rc));
        return 0;
    }
    say(false, "Connecting");
    return 1;
}

EMSCRIPTEN_KEEPALIVE void moqy_web_stop(void)
{
    if (!app) return;
    unsigned long long frames = app->frames;
    unsigned long long blocks = app->audio_blocks;
    finish();
    say(false, "Stopped. Displayed %llu frames, decoded %llu audio blocks", frames, blocks);
}

static void say_why_closed(void)
{
    moq_endpoint_terminal_t terminal;
    memset(&terminal, 0, sizeof(terminal));
    moq_endpoint_get_terminal(app->endpoint, &terminal, sizeof(terminal));
    uint64_t code = moq_media_receiver_fatal_code(app->receiver);
    if (!moq_endpoint_negotiated_version(app->endpoint))
        say(true, "Could not connect. The relay must speak MoQ Transport draft 22 over "
                  "WebTransport, with a certificate that the browser trusts. For a relay "
                  "with a private address, the browser must let this page reach the local "
                  "network");
    else if (terminal.reason == MOQ_ENDPOINT_TERMINAL_PROTOCOL)
        say(true, "The session failed (code %llu)", (unsigned long long)terminal.detail_code);
    else if (code && !app->catalog)
        say(true, "The relay has no such broadcast, or its catalog is no use (code %llu)",
            (unsigned long long)code);
    else if (code)
        say(true, "receiver failed (code %llu)", (unsigned long long)code);
    else if (terminal.reason == MOQ_ENDPOINT_TERMINAL_CLEAN)
        say(false, "The relay closed the session");
    else
        say(true, "The connection was lost");
}

/* Call it from a timer. Returns 0 once there is nothing more to do. */
EMSCRIPTEN_KEEPALIVE int moqy_web_tick(void)
{
    if (!app) return 0;
    double now = emscripten_get_now();
    bool had_catalog = app->catalog;
    poll_tracks();
    poll_objects(now);
    show_due(now);
    if (moq_media_receiver_is_fatal(app->receiver) ||
        moq_endpoint_is_closed(app->endpoint)) {
        say_why_closed();
        finish();
        return 0;
    }
    static bool was_established;
    bool established = moq_endpoint_state(app->endpoint) == MOQ_ENDPOINT_ESTABLISHED;
    if (established && !was_established && !app->catalog)
        say(false, "Connected. Waiting for the broadcast");
    was_established = established;
    if (app->catalog && !had_catalog && any_usable())
        say(false, "Waiting for the first picture or sound");
    return 1;
}

/* A decoded picture. `step` is the bytes from one pixel to the next: 1 for
 * brightness alone, or 4 for red, green, blue and something. */
EMSCRIPTEN_KEEPALIVE void moqy_web_picture(int id, double pts, int width, int height,
                                           int stride, int step, double aspect,
                                           uint8_t *pixels)
{
    track_t *track = find_decoder(id);
    if (!track || width < 1 || height < 1 || width > MAX_SIDE || height > MAX_SIDE) return;
    track->decoded = true;
    if (step == 4) {
        /* To the brightness that video has, in place. */
        for (int y = 0; y < height; ++y) {
            const uint8_t *from = pixels + (size_t)y * stride;
            uint8_t *to = pixels + (size_t)y * width;
            for (int x = 0; x < width; ++x, from += 4)
                to[x] = (uint8_t)(16 + ((66 * from[0] + 129 * from[1] + 25 * from[2] + 128) >> 8));
        }
        stride = width;
    }
    int rows = app->rows - (shows_wave() ? WAVE_ROWS : 0);
    int columns;
    moqy_fit(app->columns, rows < 1 ? 1 : rows, aspect, app->cell, &columns, &rows);
    size_t capacity = ((size_t)columns + 1) * rows + 1;
    char *text = malloc(capacity);
    if (!text) return;
    if (moqy_ascii_frame(pixels, width, height, stride, columns, rows, text, capacity))
        queue_add(&app->pictures, pts, text, 1);
    else
        free(text);
}

static void keep_wave(double pts, int channels, int frames, const float *samples)
{
    size_t count = frames < WAVE_SAMPLES ? (size_t)frames : WAVE_SAMPLES;
    int16_t *mono = malloc(count * sizeof(*mono));
    if (!mono) return;
    for (size_t i = 0; i < count; ++i) {
        float sum = 0;
        for (int c = 0; c < channels; ++c) sum += samples[(size_t)c * frames + i];
        mono[i] = (int16_t)(fmaxf(-1, fminf(1, sum / channels)) * 32767);
    }
    queue_add(&app->waves, pts, mono, count);
}

/* Decoded sound: all samples of one channel, then all of the next. */
EMSCRIPTEN_KEEPALIVE void moqy_web_sound(int id, double pts, int rate, int channels,
                                         int frames, const float *samples)
{
    track_t *track = find_decoder(id);
    if (!track || rate < 1 || channels < 1 || frames < 1) return;
    track->decoded = true;
    app->audio_blocks++;
    double card = page_card_clock();
    if (shows_wave()) {
        keep_wave(pts, channels, frames, samples);
        return;
    }
    double at = card + moqy_pace_due(&app->pace, pts) - emscripten_get_now() - page_card_delay();
    double off = app->card_end - at;
    if (app->card_end > card && fabs(off) <= 40) {
        /* One block right after the other, and the picture follows the card. */
        moqy_pace_shift(&app->pace, off / 10);
        at = app->card_end;
    } else if (app->card_end > at) {
        page_hush();          /* playback skipped forward */
    }
    if (at < card) return;    /* too late */
    page_play(at, rate, channels, frames, samples);
    app->card_end = at + 1000.0 * frames / rate;
    say_playing();
}

/* A decoder broke down, or never could decode this. */
EMSCRIPTEN_KEEPALIVE void moqy_web_broke(int id, const char *why)
{
    track_t *track = find_decoder(id);
    if (!track) return;
    if (track->decoded) {
        open_decoder(track);
        return;
    }
    close_track(track);
    moq_media_receiver_unsubscribe_track(app->receiver, track->handle);
    char text[512];
    snprintf(text, sizeof(text), "%.*s does not play here: %s", (int)track->desc->name.len,
             (const char *)track->desc->name.data, why);
    page_track(text);
    choose(track->video);
    if (!any_usable()) say(true, "The browser cannot decode this broadcast");
}
