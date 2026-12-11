# Synthetic A/V synchronization sample

An original MIT sample with generated patterns and soft triangle pulses.
It exercises a real XRGB display plane and an OS handle-audio stream. It does
not fetch or decode video, contain copyrighted media, or measure720p decoder
throughput. It starts **silent**; launching the package does not start tones.
No PC sound, Pi access or external service is used to build or run its host tests.

Build and package from the SDK root:

    python tools/pin.py package samples/avsync

The manifest needs SDKrc15 because its ELF requests that integrated ABI table.
A hardware run/listening comparison remains a separate, explicitly coordinated
console test. This work has only been tested offline and cross-built.

## Controls

- Enter / padA / Space: start the synthetic pulse, then pause/resume.
- Left/Right: move video PTS by5ms, limited to-100..100ms. Positive selects a
  later video frame, advancing the visual sequence relative to audio.
- L: deliberately stall the app for120ms to expose drop/underrun recovery.
- R: destroy/recreate the timeline on the next start and clear counters.
  The chosen calibration offset remains. Esc: close the stream and exit.

Each one-second cycle has a white flash on its first30fps frame and an880Hz
triangle pulse for the same33.333ms. The pulse is modest amplitude with5ms
edge fades. A moving bar and colour blocks make skipped video frames visible.
The controls and counters refresh at display cadence; pattern PTS stays30fps.

## Clock recipe and honest limits

The current ABI's `voice.frames_played` counts source frames **mixed ahead**.
It is not measured HDMI/DAC play-out and does not report the TV's audio/display
latencies. This sample calls it an **audio mixed-clock estimate**, keeps the
uncertainty visible, and exposes a manual video-PTS offset. Host success cannot
establish audible/visible lip-sync. A later hardware test must measure or tune
that offset and record the output mode, kernel lead and TV processing.

The audio producer owns a250ms ring, fills toward80ms in bounded work (at most
16writes per frame), and uses RESUME with35ms re-prime. It generates the next
PCM block only after the previous block's accepted suffix is accounted for.
It never treats a partial write as a full write. The OS owns mixing/refill.
No FOLLOW clock-rate correction is enabled: the mixed source counter is the
master timeline. Actual underruns freeze/re-anchor estimates on recovery.

Video chooses the latest frame due at the audio sample phase plus user offset.
It retains the rational48kHz sample phase until frame selection; converting
1600samples to33333us first would incorrectly select frame0 instead of frame1
and delay it one display refresh. PTS/DTS-style time values are microseconds;
this sample's generated content has no frame reordering or decoder DTS delay.
A real player must retain demuxer PTS/DTS, decode in DTS order, present in PTS
order and respect the decoder's frame-lease lifetime.

The app cleans the framebuffer, commits its actual plane with WAIT, records
the result and return timestamp, and only then swaps buffers. Old displayed
BOs are not freed during normal use. Teardown destroys the audio handle,
unbinds display planes and frees both framebuffer BOs. Pause/overlay gaps and
backwards boot clocks after suspension re-anchor wall comparisons without
pretending that paused time was played audio.

## Telemetry

- **Shown/dropped:** selected video frames and skipped due frame indices.
- **Present skew:** selected videoPTS minus extrapolated mixed-clock estimate
  at the display_commit return. This includes unknown physical output latency.
- **Late:** first presentation more than one30fps frame past its configured
  deadline, with the intentional video offset excluded from the fault count.
- **Wall drift/max absolute drift:** audio mixed-clock interval minus monotonic
  wall interval since the current anchor, not a measured physical A/V error.
- **Anchors:** pause, recovery, long-gap or clock-discontinuity re-anchors.
- **Partial writes/underruns:** producer backpressure and the OS voice counter.

## Repeatable offline checks

    python tests/host/run_avsync.py

Strict C warnings and UBSan trap instrumentation check exact30/60Hz scheduling,
1000ppm drift, late/drop accounting, offsets, pause/reboot anchors, pulse timing,
maximum amplitude and byte-exact bounded PCM writes with zero progress/errors.
A deterministic fake-device tour runs the **production app plus actual libpin
framebuffer/audio C wrappers**. It verifies silent start, real plane descriptors
and generated pixels, exact accepted PCM prefixes, pause/overlay/stall/reset,
and resource cleanup on display failure or unavailable audio. No sound is played.

The generated media/ PNGs are standard SDK placeholder artwork, not playback
assets. All visible playback content and PCM are computed from timestamps.
