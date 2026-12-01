# Nanogram changes to FFmpeg

Newest first. This fork (klaipher/FFmpeg) is the official FFmpeg release plus the changes listed here; the one source for
Nanogram iOS, macOS and Android.

## Unreleased (branch `osce`, on top of 9.0.2 d84c50b)

- **AAC USAC config: the element count is stored only after every element parsed** (`libavcodec/aac/aacdec_usac.c`).
  Backport of FFmpeg master 694934cc05 (stack buffer overflow on a malformed UsacConfig, regression since baad75cafa); not in
  the 9.0.2 release. Telegram-iOS 13.5 carries the same edit in its vendored FFmpeg 8.1.2. A config that fails part-way no
  longer leaves `usac->nb_elems` covering elements that were never parsed, so `ff_aac_usac_reset_state()` and the decode loop
  only walk parsed elements. Cherry-picked with `-x`; the 9.0.2 file differs only in the loudness block before the store.
- **libopus decoder: speech-enhancement options `osce_complexity` and `osce_bwe`** (and a fresh decoder on seek when `osce_bwe` is on) (`libavcodec/libopusdec.c`).
  - `osce_complexity` (int 0..10, default 0): when above 0, `OPUS_SET_COMPLEXITY` is applied to the multistream decoder after
    `opus_multistream_decoder_create`, which forwards it to every stream decoder. With an Opus 1.5+ libopus built with
    `OPUS_OSCE=ON` that selects LACE (6) or NoLACE (7) on the SILK layer of 16 kHz, 20 ms frames. Default 0 leaves the libopus
    default (also 0), so output is unchanged unless the caller asks. The setting survives the `OPUS_RESET_STATE` of
    `libopus_flush()` (the complexity member sits before `OPUS_DECODER_RESET_START` in the decoder struct, and
    `DecControl.enable_osce_bwe` too).
  - `osce_bwe` (bool, default 0): `OPUS_SET_OSCE_BWE(1)` on each stream decoder, fetched with
    `OPUS_MULTISTREAM_GET_DECODER_STATE`, because `opus_multistream_decoder_ctl` forwards `OPUS_SET_COMPLEXITY` (and gain and
    phase inversion) but not `OPUS_SET_OSCE_BWE`. It extends SILK-only wideband streams to full band and needs
    `osce_complexity >= 4` and a libopus built with `ENABLE_OSCE_BWE`.
  - Seek (`libopus_flush`): with `osce_bwe` on the decoder is created again instead of `OPUS_RESET_STATE`. libopus 1.6.1 keeps the
    bandwidth-extension history across a reset (`DecControl.prev_osce_extended_mode` is before `OPUS_DECODER_RESET_START`, so
    `osce_bwe_reset()` never runs for the first frame after the reset): decoding the same SILK-only stream again after a reset gave a
    different output from frame 0 (87% of the samples differed, max 7900 on 16-bit), a fresh decoder gave the same output every time.
    The decoder creation and its options moved into `libopus_open_decoder()` (called by init and by flush), the stream parameters are
    kept in the context. Without `osce_bwe`, flush still uses `OPUS_RESET_STATE` (LACE/NoLACE state is reset correctly; verified).
  - Guarded by `#ifdef OPUS_SET_OSCE_BWE_REQUEST` (the request number is defined by every libopus 1.5+ header, but a libopus
    without BWE answers `OPUS_UNIMPLEMENTED`: that is a warning, only when the option was set). A libopus without OSCE accepts
    the complexity (no effect). Older headers compile as before.
  - Used by Nanogram's opt-in "Enhance voice messages" switch, on playback decoder opens only (complexity 7 + BWE).
  - Checked on the host against Opus 1.6.1 with and without OSCE: no options, `osce_complexity=0` and a stock libopus decode
    byte-identically; `osce_complexity=6` and `7` change the output of a 30 kbps hybrid and a 30 kbps SILK-WB stream with the same
    length; `osce_bwe=1` changes only the SILK-only stream; the stock libopus logs the BWE warning and decodes normally.
  - Also checked through `avcodec_flush_buffers` (a libavcodec test program on a static host build): decoding a stream, flushing and
    decoding it again gives identical output for complexity 0 and 7, BWE on and off, on the hybrid and the SILK-only fixtures.
