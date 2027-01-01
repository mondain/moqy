#include "decode.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    moq_media_track_desc_t desc = {0};
    static const char codec[] = "avc1.64001f";
    desc.info.media_type = MOQ_MEDIA_TYPE_VIDEO;
    desc.codec.data = (const uint8_t *)codec;
    desc.codec.len = strlen(codec);
    moqy_decoder_t *decoder = moqy_decoder_create(&desc, NULL, NULL, NULL);
    assert(decoder != NULL);
    moqy_decoder_destroy(decoder);

    static const char unknown[] = "made-up";
    desc.codec.data = (const uint8_t *)unknown;
    desc.codec.len = strlen(unknown);
    assert(moqy_decoder_create(&desc, NULL, NULL, NULL) == NULL);

    /* Opus in MP4 comes with a dOps box, which FFmpeg does not take. */
    static const uint8_t dops[] = {0, 2, 1, 56, 0, 0, 187, 128, 0, 0, 0};
    moq_media_track_desc_t opus = {0};
    opus.info.media_type = MOQ_MEDIA_TYPE_AUDIO;
    opus.codec = (moq_bytes_t){(const uint8_t *)"opus", 4};
    opus.codec_config = (moq_bytes_t){dops, sizeof(dops)};
    decoder = moqy_decoder_create(&opus, NULL, NULL, NULL);
    assert(decoder != NULL);
    moqy_decoder_destroy(decoder);
    return 0;
}
