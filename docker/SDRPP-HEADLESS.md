# Headless SDR++ Docker stack

The Compose file builds SDR++ without hardware radio sources. File Source, Radio,
Frequency Manager, NullAudioSink, TETRA Demodulator, Audio Sink and New Audio Sink
are included. Audio Sink and New Audio Sink still need a working audio server or
ALSA device; use NullAudioSink for a headless demo.

From the manager checkout, build the image and then start the persistent service:

    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml build build
    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml up -d --wait

The `sdrpp` service uses Xvfb, software OpenGL and `restart: unless-stopped`.
Both entry points source `scripts/xvfb.sh`: a responsive display is reused, and
lock/socket files are removed only after a dead lock PID and `fuser` prove the
socket has no owner; otherwise the files are preserved and startup fails safely.

Each one-shot builder removes its previous `/src/work/build` tree and empties its
artifact directory before configuring. A failed build therefore cannot leave prior
binaries for a later `--no-deps` E2E invocation. A shared named-volume lock serializes
runtime and E2E rebuilds. The runtime builder
writes only `sdrpp-runtime`; the E2E builder writes only `sdrpp-e2e`. Runtime and
E2E mount those complete build trees read-only at `/src/build`, so an E2E invocation
cannot overwrite the persistent application's binaries or plugins. Configuration
and captures remain in their own named volumes.

Run the reduced test selection supported by this build, or pass one test file:

    docker compose --profile e2e -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml run --rm build-e2e
    docker compose --profile e2e -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml run --rm --no-deps e2e /src/scripts/run-sdrpp-e2e.sh -f test_lsb_startup
    docker compose --profile e2e -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml run --rm --no-deps e2e /src/scripts/run-sdrpp-e2e.sh /src/e2e/test_frequency_manager.py

This Compose build does not expose a full-hardware test configuration. Selecting an
unbuilt module is a test configuration error, not a reason to reuse stale plugins.

Capture the file-source waterfall and take a PNG screenshot after the stack is healthy:

    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml exec sdrpp python3 /src/scripts/capture-waterfall.py
    docker cp "$(docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml ps -q sdrpp):/captures/waterfall.png" ./waterfall.png

The capture helper validates raw procfs setup, the selected `File` source and
filename, then requires File Source input progress, an active Radio to NullAudioSink
stream, FFT rows and NullAudioSink playback samples to advance before writing
`waterfall.png` and `waterfall.json` in the `sdrpp-captures` volume.

The manager wrapper is `scripts/sdrpp-stack.sh` in the paired `sdrpp-infra`
repository, on the same task branch. It provides these entry points:

    scripts/sdrpp-stack.sh up
    scripts/sdrpp-stack.sh test -f test_lsb_startup
    scripts/sdrpp-stack.sh capture
    scripts/sdrpp-stack.sh ps
