# Changelog of the Nanogram FFmpeg fork

Newest first. The changes of this fork (klaipher/FFmpeg, branch `nanogram`) on top of the official FFmpeg releases; how the
fork differs from upstream right now is in `NANOGRAM-CHANGES.md`. Upstream's own release log is `Changelog`.

## Audio parser configurations (2026-12-31, fe713e7)

A build with only one of the AAC and AC-3 parsers skips bit-rate updates for a frame it cannot parse.

## Build diagnostics (2026-12-31, c9d75fd)

Corrected stack-size, WMV2 and network-disabled build diagnostics.

## videotoolbox: low-power decode hint and decoder-chosen surface format, both opt-in (2026-12-28)

Two new `hwaccel_flags` bits, both off by default. `AV_HWACCEL_FLAG_VIDEOTOOLBOX_1X_REALTIME` passes
`kVTDecodeFrame_1xRealTimePlayback` for the frames decoded while it is set.
`AV_HWACCEL_FLAG_VIDEOTOOLBOX_NATIVE_FORMAT` (8-bit 4:2:0 only) creates the session without a pixel format, with the Core
Animation compatibility key and without the OpenGL(ES) key. Detail in `NANOGRAM-CHANGES.md`.

## release/9.1 up to 91216b5b77 (merge, 2026-12-26)

Merged upstream's stable branch release/9.1 (63 commits after n9.1, no conflicts): VVC and HEVC reference and scaling-window
checks, sample-rate checks in the audio decoders, CAF and IAMF demuxer fixes, `av_bsf` EOF handling, HTTP end of file for
streams of unknown length. `FF_VERSION` stays 9.1 (no 9.1.1 tag yet). Our hevc flush backport is now upstream's own commit.

## videotoolbox: a failed session restart no longer leaves the decoder dead (57f10b1, 2026-12-19)

`ff_videotoolbox_common_end_frame` no longer clears `reconfig_needed` before the session restart succeeds, so a failed restart
(app in the background, session limit, memory pressure) is retried on the next frame and not stuck on `AVERROR_INVALIDDATA`
for the life of the context. After 3 failed restarts (`VTContext.reconfig_failures`) it returns `AVERROR(ENOSYS)`, so the
caller can leave hardware. Applies to H.264, HEVC, VP9 and AV1. Detail in `NANOGRAM-CHANGES.md`.

## Apple audio and data demuxer checks (afc0bbba8c)

Use the SDK E-AC-3 identifier when the macOS deployment macro is absent. Use unsigned
bytes for the AAC descriptor and the AudioToolbox packet-count type at the converter
boundary. Reject a successful conversion that reports more PCM frames than requested
before copying samples. Compile the raw data header reader only with its demuxer.
Check both demuxer configurations and empty, partial, full, oversized and failed output.

## 9.1 series (2026-12-06)

Moved from the official 9.0.2 to the official 9.1 as a new series: the branch was built fresh on the tag n9.1
(74e4393595), then the 9.0.2 series (e9e26f0833) was merged in with the `ours` strategy. The merge keeps the old commits
reachable, so `nanogram` moves forward without a force push; the tree is the 9.1 series alone.

Carried from the 9.0.2 series, cherry-picked with `-x`, each applies to n9.1 unchanged:

- 1a8e2f18d1 avformat/mov: reset `stsd_count` with the extradata arrays (from 893ea7f6e4). A guard: the count is zeroed
  whenever the extradata arrays are replaced or freed.
- 0aeb9835d1 avcodec/videotoolbox: skip attachment rewrites VideoToolbox already set (from 191806c283). Fewer per-frame
  IOSurface round trips on Apple platforms.
- 7019ad470d libopusdec: `osce_complexity` and `osce_bwe` options (from e19b1c1798). Opus speech enhancement and bandwidth
  extension for callers that ask for it; off by default.

New backports, cherry-picked with `-x` (none is in n9.1):

- d56d1aed46 avcodec/hevc: drop the pending output frames when flushing (release/9.1 2df6dab386, master c707d0ca31). Frames
  queued at the end of a stream are no longer returned after a seek.
- e44d17e5f9 avcodec/hevc: initialize inverse quantization tables through QP 75 (release/9.0 4a598d8451, in n9.0.3; master
  c11f95d187). Correct scaling for 12-bit HEVC at QP 74 and 75.
- 2891c7b76e avformat/oggparsevorbis: fix chained streams with headers over 64 KiB (release/9.0 d7643a0fe3, in n9.0.3;
  master 94110fbc39). Chained Ogg Vorbis streams with large comment headers (cover art) keep their audio. The file differs
  between 9.0 and 9.1 around the change; the result matches master 94110fbc39 exactly.

Version file:

- 9f8762487c FF_VERSION: 9.1 (replaces the VERSION file of d84c50bc95, 9.0.2). Since n9.1 `ffbuild/version.sh` reads
  `FF_VERSION` (upstream 72e5fc4b80 renamed `VERSION`, which shadowed the C++ `<version>` header on case-insensitive
  filesystems). Same content as `RELEASE` in n9.1.

Dropped, because n9.1 already contains the same change:

- 2d9f70170a avutil/encryption_info: avoid stack exhaustion freeing init info list: upstream 969c7eb091 (same patch).
- cb6dd4dbf0 avcodec/hevc: reject a slice whose layer is not in the VPS of its SPS: upstream 0e8c740378 (same patch).
- 590627e400 avcodec/aac/aacdec_usac: store the element count only after the elements parsed: master 694934cc05, the commit
  it was cherry-picked from, is in n9.1.

## 9.0.2 series (2026-11-14 to 2026-12-01)

Base: the official tag n9.0.2 (946fcce07b). Merged into the 9.1 series as history only.

- 2026-12-01 590627e400 avcodec/aac/aacdec_usac: store the element count only after the elements parsed (backport of master
  694934cc05: stack buffer overflow on a malformed UsacConfig), with its records in e9e26f0833.
- 2026-11-15 e19b1c1798 libopusdec: `osce_complexity` and `osce_bwe` options.
- 2026-11-14 d84c50bc95 VERSION: 9.0.2.
- 2026-11-14 cb6dd4dbf0 avcodec/hevc: reject a slice whose layer is not in the VPS of its SPS (backport).
- 2026-11-14 2d9f70170a avutil/encryption_info: avoid stack exhaustion freeing init info list (backport).
- 2026-11-14 191806c283 avcodec/videotoolbox: skip attachment rewrites VideoToolbox already set.
- 2026-11-14 893ea7f6e4 avformat/mov: reset `stsd_count` with the extradata arrays.
