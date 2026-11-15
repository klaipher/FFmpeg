/*
 * Opus decoder using libopus
 * Copyright (c) 2012 Nicolas George
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <opus.h>
#include <opus_multistream.h>

#include "libavutil/internal.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/ffmath.h"
#include "libavutil/opt.h"

#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "internal.h"
#include "mathops.h"
#include "libopus.h"
#include "vorbis_data.h"

struct libopus_context {
    AVClass *class;
    OpusMSDecoder *dec;
    int pre_skip;
#ifndef OPUS_SET_GAIN
    union { int i; double d; } gain;
#endif
#ifdef OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST
    int apply_phase_inv;
#endif
    int osce_complexity;
    int osce_bwe;
    /* What libopus_open_decoder() needs to create the decoder again (see libopus_flush()). */
    int channels, nb_streams, nb_coupled, gain_db;
    uint8_t mapping[255];
};

#define OPUS_HEAD_SIZE 19

/* Creates the multistream decoder from the parameters libopus_decode_init stored in the context and applies the gain, the
 * phase inversion option and the speech-enhancement options. Also used by libopus_flush() when bandwidth extension is on. */
static av_cold int libopus_open_decoder(AVCodecContext *avc)
{
    struct libopus_context *opus = avc->priv_data;
    int ret;

    opus->dec = opus_multistream_decoder_create(avc->sample_rate, opus->channels,
                                                opus->nb_streams, opus->nb_coupled,
                                                opus->mapping, &ret);
    if (!opus->dec) {
        av_log(avc, AV_LOG_ERROR, "Unable to create decoder: %s\n",
               opus_strerror(ret));
        return ff_opus_error_to_averror(ret);
    }

#ifdef OPUS_SET_GAIN
    ret = opus_multistream_decoder_ctl(opus->dec, OPUS_SET_GAIN(opus->gain_db));
    if (ret != OPUS_OK)
        av_log(avc, AV_LOG_WARNING, "Failed to set gain: %s\n",
               opus_strerror(ret));
#else
    {
        double gain_lin = ff_exp10(opus->gain_db / (20.0 * 256));
        if (avc->sample_fmt == AV_SAMPLE_FMT_FLT)
            opus->gain.d = gain_lin;
        else
            opus->gain.i = FFMIN(gain_lin * 65536, INT_MAX);
    }
#endif

#ifdef OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST
    ret = opus_multistream_decoder_ctl(opus->dec,
                                       OPUS_SET_PHASE_INVERSION_DISABLED(!opus->apply_phase_inv));
    if (ret != OPUS_OK)
        av_log(avc, AV_LOG_WARNING,
               "Unable to set phase inversion: %s\n",
               opus_strerror(ret));
#endif

    /* Speech enhancement (Opus 1.5+ OSCE: LACE at complexity 6, NoLACE at 7). The decoder default is complexity 0, which
     * keeps the output bit-identical to a build without OSCE; the options are off unless the caller sets them. The
     * complexity is stored in each stream decoder before the OPUS_DECODER_RESET_START member, so OPUS_RESET_STATE in
     * libopus_flush() keeps it. */
    if (opus->osce_complexity > 0) {
        ret = opus_multistream_decoder_ctl(opus->dec,
                                           OPUS_SET_COMPLEXITY(opus->osce_complexity));
        if (ret != OPUS_OK)
            av_log(avc, AV_LOG_WARNING, "Failed to set decoder complexity: %s\n",
                   opus_strerror(ret));
    }
#ifdef OPUS_SET_OSCE_BWE_REQUEST
    /* opus_multistream_decoder_ctl() forwards OPUS_SET_COMPLEXITY to every stream but not OPUS_SET_OSCE_BWE, so apply it
     * to each stream decoder. Only a libopus built with ENABLE_OSCE_BWE accepts it (the request number is defined
     * either way); the others answer OPUS_UNIMPLEMENTED, which is only worth a warning when the caller asked for it. */
    if (opus->osce_bwe) {
        int i;
        for (i = 0; i < opus->nb_streams; i++) {
            OpusDecoder *stream_dec = NULL;
            ret = opus_multistream_decoder_ctl(opus->dec,
                                               OPUS_MULTISTREAM_GET_DECODER_STATE(i, &stream_dec));
            if (ret == OPUS_OK && stream_dec)
                ret = opus_decoder_ctl(stream_dec, OPUS_SET_OSCE_BWE(1));
            if (ret != OPUS_OK) {
                av_log(avc, AV_LOG_WARNING,
                       "Failed to enable bandwidth extension on stream %d: %s\n",
                       i, opus_strerror(ret));
                break;
            }
        }
    }
#endif

    return 0;
}

static av_cold int libopus_decode_init(AVCodecContext *avc)
{
    struct libopus_context *opus = avc->priv_data;
    int ret, channel_map = 0, gain_db = 0, nb_streams, nb_coupled, channels;
    uint8_t mapping_arr[8] = { 0, 1 }, *mapping;

    channels = avc->extradata_size >= 10 ? avc->extradata[9] : (avc->ch_layout.nb_channels == 1) ? 1 : 2;
    if (channels <= 0) {
        av_log(avc, AV_LOG_WARNING,
               "Invalid number of channels %d, defaulting to stereo\n", channels);
        channels = 2;
    }

    avc->sample_rate    = 48000;
    avc->sample_fmt     = avc->request_sample_fmt == AV_SAMPLE_FMT_FLT ?
                          AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S16;
    av_channel_layout_uninit(&avc->ch_layout);
    if (channels > 8) {
        avc->ch_layout.order       = AV_CHANNEL_ORDER_UNSPEC;
        avc->ch_layout.nb_channels = channels;
    } else {
        av_channel_layout_copy(&avc->ch_layout, &ff_vorbis_ch_layouts[channels - 1]);
    }

    if (avc->extradata_size >= OPUS_HEAD_SIZE) {
        opus->pre_skip = AV_RL16(avc->extradata + 10);
        gain_db     = sign_extend(AV_RL16(avc->extradata + 16), 16);
        channel_map = AV_RL8 (avc->extradata + 18);
    }
    if (avc->extradata_size >= OPUS_HEAD_SIZE + 2 + channels) {
        nb_streams = avc->extradata[OPUS_HEAD_SIZE + 0];
        nb_coupled = avc->extradata[OPUS_HEAD_SIZE + 1];
        if (nb_streams + nb_coupled != channels)
            av_log(avc, AV_LOG_WARNING, "Inconsistent channel mapping.\n");
        mapping = avc->extradata + OPUS_HEAD_SIZE + 2;
    } else {
        if (channels > 2 || channel_map) {
            av_log(avc, AV_LOG_ERROR,
                   "No channel mapping for %d channels.\n", channels);
            return AVERROR(EINVAL);
        }
        nb_streams = 1;
        nb_coupled = channels > 1;
        mapping    = mapping_arr;
    }

    if (channels > 2 && channels <= 8) {
        const uint8_t *vorbis_offset = ff_vorbis_channel_layout_offsets[channels - 1];
        int ch;

        /* Remap channels from Vorbis order to ffmpeg order */
        for (ch = 0; ch < channels; ch++)
            mapping_arr[ch] = mapping[vorbis_offset[ch]];
        mapping = mapping_arr;
    }

    opus->channels   = channels;
    opus->nb_streams = nb_streams;
    opus->nb_coupled = nb_coupled;
    opus->gain_db    = gain_db;
    memcpy(opus->mapping, mapping, channels);

    ret = libopus_open_decoder(avc);
    if (ret < 0)
        return ret;

    /* Decoder delay (in samples) at 48kHz */
    avc->delay = opus->pre_skip;

    return 0;
}

static av_cold int libopus_decode_close(AVCodecContext *avc)
{
    struct libopus_context *opus = avc->priv_data;

    if (opus->dec) {
        opus_multistream_decoder_destroy(opus->dec);
        opus->dec = NULL;
    }
    return 0;
}

#define MAX_FRAME_SIZE (960 * 6)

static int libopus_decode(AVCodecContext *avc, AVFrame *frame,
                          int *got_frame_ptr, AVPacket *pkt)
{
    struct libopus_context *opus = avc->priv_data;
    int ret, nb_samples;

    frame->nb_samples = MAX_FRAME_SIZE;
    if ((ret = ff_get_buffer(avc, frame, 0)) < 0)
        return ret;

    if (avc->sample_fmt == AV_SAMPLE_FMT_S16)
        nb_samples = opus_multistream_decode(opus->dec, pkt->data, pkt->size,
                                             (opus_int16 *)frame->data[0],
                                             frame->nb_samples, 0);
    else
        nb_samples = opus_multistream_decode_float(opus->dec, pkt->data, pkt->size,
                                                   (float *)frame->data[0],
                                                   frame->nb_samples, 0);

    if (nb_samples < 0) {
        av_log(avc, AV_LOG_ERROR, "Decoding error: %s\n",
               opus_strerror(nb_samples));
        return ff_opus_error_to_averror(nb_samples);
    }

#ifndef OPUS_SET_GAIN
    {
        int i = avc->ch_layout.nb_channels * nb_samples;
        if (avc->sample_fmt == AV_SAMPLE_FMT_FLT) {
            float *pcm = (float *)frame->data[0];
            for (; i > 0; i--, pcm++)
                *pcm = av_clipf(*pcm * opus->gain.d, -1, 1);
        } else {
            int16_t *pcm = (int16_t *)frame->data[0];
            for (; i > 0; i--, pcm++)
                *pcm = av_clip_int16(((int64_t)opus->gain.i * *pcm) >> 16);
        }
    }
#endif

    frame->nb_samples = nb_samples;
    *got_frame_ptr    = 1;

    return pkt->size;
}

static void libopus_flush(AVCodecContext *avc)
{
    struct libopus_context *opus = avc->priv_data;

    if (opus->osce_bwe) {
        /* libopus keeps the bandwidth-extension history across OPUS_RESET_STATE (the decoder control's previous extended mode
         * is not cleared, so osce_bwe_reset() never runs for the first frame after a seek and the first frames decode
         * differently from a fresh decoder). Start from a new decoder instead. */
        OpusMSDecoder *old = opus->dec;
        opus->dec = NULL;
        if (libopus_open_decoder(avc) >= 0) {
            opus_multistream_decoder_destroy(old);
        } else {
            opus->dec = old;
            opus_multistream_decoder_ctl(opus->dec, OPUS_RESET_STATE);
        }
    } else {
        opus_multistream_decoder_ctl(opus->dec, OPUS_RESET_STATE);
    }
    /* The stream can have been extracted by a tool that is not Opus-aware.
       Therefore, any packet can become the first of the stream. */
    avc->internal->skip_samples = opus->pre_skip;
}


#define OFFSET(x) offsetof(struct libopus_context, x)
#define FLAGS AV_OPT_FLAG_AUDIO_PARAM | AV_OPT_FLAG_DECODING_PARAM
static const AVOption libopusdec_options[] = {
#ifdef OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST
    { "apply_phase_inv", "Apply intensity stereo phase inversion", OFFSET(apply_phase_inv), AV_OPT_TYPE_BOOL, { .i64 = 1 }, 0, 1, FLAGS },
#endif
    { "osce_complexity", "libopus decoder complexity for speech enhancement (6 = LACE, 7 = NoLACE; 0 = leave the libopus default, no enhancement)", OFFSET(osce_complexity), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 10, FLAGS },
    { "osce_bwe", "libopus OSCE bandwidth extension of SILK-only wideband streams (needs osce_complexity >= 4 and a libopus built with ENABLE_OSCE_BWE)", OFFSET(osce_bwe), AV_OPT_TYPE_BOOL, { .i64 = 0 }, 0, 1, FLAGS },
    { NULL },
};

static const AVClass libopusdec_class = {
    .class_name = "libopusdec",
    .item_name  = av_default_item_name,
    .option     = libopusdec_options,
    .version    = LIBAVUTIL_VERSION_INT,
};


const FFCodec ff_libopus_decoder = {
    .p.name         = "libopus",
    CODEC_LONG_NAME("libopus Opus"),
    .p.type         = AVMEDIA_TYPE_AUDIO,
    .p.id           = AV_CODEC_ID_OPUS,
    .priv_data_size = sizeof(struct libopus_context),
    .init           = libopus_decode_init,
    .close          = libopus_decode_close,
    FF_CODEC_DECODE_CB(libopus_decode),
    .flush          = libopus_flush,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_CHANNEL_CONF,
    .caps_internal  = FF_CODEC_CAP_NOT_INIT_THREADSAFE |
                      FF_CODEC_CAP_INIT_CLEANUP,
    CODEC_SAMPLEFMTS(AV_SAMPLE_FMT_FLT, AV_SAMPLE_FMT_S16),
    .p.priv_class   = &libopusdec_class,
    .p.wrapper_name = "libopus",
};
