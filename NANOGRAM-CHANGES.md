# Nanogram changes to FFmpeg

Newest first. This fork (klaipher/FFmpeg) is the official FFmpeg release plus the changes listed here; the one source for
Nanogram iOS, macOS and Android. The dated history of the series is in `CHANGELOG.md` (upstream's own log is `Changelog`).

## AAC and AC-3 parser selection

In libavcodec/aac_ac3_parser.c, a frame for a disabled parser returns the consumed byte count before updating the running average or frame count. This prevents a read of an uninitialized bit rate. The change is suitable for upstream. Check AAC-only, AC-3-only and combined builds on sync.

## Build diagnostics (2026-12-31, c9d75fd)

`configure` uses Clang's `-Wframe-larger-than=122880` for the existing 120 KiB threshold because Apple Clang 21
reported GCC's `-Wstack-usage` as unknown during the build. GCC keeps its stack-usage check.
`libavcodec/h263dec.c` emits the `frame_end` label only with the WMV2 decoder because the decoder owns the only jump.
`libavformat/Makefile` includes `os_support.o` with `CONFIG_NETWORK`, matching the network guard around the whole
implementation. This avoids an empty object in the archive and retains the platform socket helpers in network builds.

All three changes can go upstream. On sync, check the warning options selected for Clang and GCC, check for clean
builds with WMV2 and networking disabled, and check that networking builds include `os_support.o`. With WMV2 enabled,
FFmpeg's `fate-vsynth1-wmv2` covers the decoder and encoder path.
[Clang diagnostic reference](https://releases.llvm.org/21.1.0/tools/clang/docs/DiagnosticsReference.html#wframe-larger-than)

## VideoToolbox: low-power hint and decoder-chosen surface format (2026-12-28)

`libavcodec/avcodec.h`, `options_table.h`, `videotoolbox.c`. Two opt-in `AVCodecContext.hwaccel_flags` bits (the field is
already copied to frame threads); callers that set nothing behave as before.

- `AV_HWACCEL_FLAG_VIDEOTOOLBOX_1X_REALTIME` (1 << 16, option value `videotoolbox_1x_realtime`): read on every frame;
  adds `kVTDecodeFrame_1xRealTimePlayback` ("a low-power mode that can not decode faster than 1x realtime"). The caller
  sets it only for steady playback at about 1x. WebKit sets the same flag under the same kind of rule
  (`VideoMediaSampleRenderer.mm`).
- `AV_HWACCEL_FLAG_VIDEOTOOLBOX_NATIVE_FORMAT` (1 << 17, `videotoolbox_native_format`): read at session creation and
  only when the requested format is 8-bit 4:2:0. The session asks for no pixel format, with
  `kCVPixelBufferIOSurfaceCoreAnimationCompatibilityKey`; the OpenGL(ES) compatibility key is left out, because with it
  and no format VideoToolbox returns BGRA. A surface format FFmpeg has no name for (compressed, `&8v0`) keeps the frames
  context's `sw_format`, so such frames cannot be read with the CPU or `av_hwframe_transfer_data`: only for frames that go
  to a display layer. 10-bit is excluded: its packed surfaces did not read back identical in chroma.

Checked on macOS 27.3 (M4) with H.264, HEVC and VP9 clips: the same pixels with each flag, set, clear and toggled per
packet. Power was not measured.

## Apple audio and data demuxer checks (afc0bbba8c)

Use the SDK E-AC-3 identifier when the macOS deployment macro is absent. Use unsigned
bytes for the AAC descriptor and the AudioToolbox packet-count type at the converter
boundary. Reject a successful conversion that reports more PCM frames than requested
before copying samples. Compile the raw data header reader only with its demuxer.
Check both demuxer configurations and empty, partial, full, oversized and failed output.

## Current series: official n9.1 (branch `nanogram`)

Base: the official tag n9.1 (74e4393595). The series was built fresh on the tag, not rebased: the earlier 9.0.2 series
(up to e9e26f0833) is merged in with the `ours` strategy, so its commits stay reachable and the branch moves forward without
a force push, but its tree contributes nothing. The tree of `nanogram` is n9.1, the stable branch release/9.1 up to
91216b5b77 (merged 2026-12-26) and the commits below.

### Carried from the 9.0.2 series

- **avformat/mov: reset `stsd_count` with the extradata arrays** (`libavformat/mov.c`; was 893ea7f6e4). The count indexes the
  per-entry extradata arrays; the patch also zeroes it right before new arrays are allocated, so it can never describe arrays
  that were freed. n9.1's failure path already zeroes it before the frees, so the second reset there is redundant; the patch
  is kept unchanged as a guard. Applies to n9.1 as is.
- **avcodec/videotoolbox: skip attachment rewrites VideoToolbox already set** (`libavcodec/videotoolbox.c`, Apple only; was
  191806c283). VideoToolbox already tags its output buffers with the stream colours. When they match what
  `av_vt_pixbuf_set_attachments()` would write, only the chroma location is written, instead of rewriting every attachment
  and reading them back on each frame. The wait for asynchronous frames after `VTDecompressionSessionDecodeFrame()` is
  skipped when the frame has already arrived. Both remove per-frame IOSurface round trips. `videotoolbox.c` is unchanged
  between n9.0.2 and n9.1.
- **libopus decoder: speech-enhancement options `osce_complexity` and `osce_bwe`** (`libavcodec/libopusdec.c`; was
  e19b1c1798). Details below. `libopusdec.c` is unchanged between n9.0.2 and n9.1, so the patch is identical.
- **FF_VERSION: 9.1** (was the file `VERSION`, 9.0.2, in d84c50bc95). Since n9.1 `ffbuild/version.sh` takes the release
  version from `FF_VERSION` (upstream 72e5fc4b80 renamed `VERSION`); without it a git checkout reports a commit hash.
  Android's build_ffmpeg.sh and the Mac version test read it.

### Backports not in n9.1

- **avcodec/hevc: drop the pending output frames when flushing** (`libavcodec/hevc/hevcdec.c`; no difference left since the
  merge of release/9.1). From release/9.1 2df6dab386
  (master c707d0ca31), after the n9.1 tag. At the end of a stream all remaining frames move to the output FIFO at once; a
  flush (a seek) before the caller had read them all still returned them afterwards.
- **avcodec/hevc: initialize inverse quantization tables through QP 75** (`libavcodec/hevc/cabac.c`). From release/9.0
  4a598d8451 (in n9.0.3; master c11f95d187). QP 74 and 75, valid in 12-bit HEVC, used a wrong inverse quantization scale.
- **avformat/oggparsevorbis: fix chained streams with headers over 64 KiB** (`libavformat/oggparsevorbis.c`). From release/9.0
  d7643a0fe3 (in n9.0.3; master 94110fbc39). A chained Ogg Vorbis stream whose comment header is larger than 64 KiB (cover
  art) lost the audio of the new stream and everything after it. The file around the change differs between 9.0 and 9.1; the
  result is byte-identical to master 94110fbc39.

### Dropped from the 9.0.2 series (n9.1 already has them)

- avutil/encryption_info: avoid stack exhaustion freeing init info list (was 2d9f70170a): upstream 969c7eb091, the same patch.
- avcodec/hevc: reject a slice whose layer is not in the VPS of its SPS (was cb6dd4dbf0): upstream 0e8c740378, the same patch.
- avcodec/aac/aacdec_usac: store the element count only after the elements parsed (was 590627e400, a cherry-pick of master
  694934cc05): 694934cc05 itself is in n9.1.

### libopus decoder: `osce_complexity` and `osce_bwe` in detail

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

## videotoolbox: a failed session restart no longer leaves the decoder dead

- `ff_videotoolbox_common_end_frame` cleared `reconfig_needed` before `videotoolbox_start`. If the restart failed (app in the
  background, session limit, memory pressure), the flag stayed false and the session NULL: every later frame returned
  `AVERROR_INVALIDDATA` for the life of the context. The flag is now cleared only after a successful start; a failed start
  returns `AVERROR_EXTERNAL` and the next frame retries.
- `VTContext.reconfig_failures` counts failed restarts since the last good one. At 3 the function returns `AVERROR(ENOSYS)`
  without restarting, so a caller can tell a dead hardware path from a transient error and switch to software.
- Applies to H.264, HEVC, VP9 and AV1 (all use `ff_videotoolbox_common_end_frame`). Not host-testable (needs a VideoToolbox session).
