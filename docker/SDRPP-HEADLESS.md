# Headless SDR++ Docker stack

The Compose file builds SDR++ without hardware radio sources. File Source, Radio,
Frequency Manager, NullAudioSink, TETRA Demodulator, Audio Sink and New Audio Sink
are included. Audio Sink and New Audio Sink still need a working audio server or
ALSA device; use NullAudioSink for a headless demo.

From the manager checkout:

    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml up -d

The `sdrpp` service uses Xvfb, software OpenGL and `restart: unless-stopped`.
The one-shot `build` service must finish successfully before `sdrpp` starts.
Named volumes preserve the build, configuration and captures across restarts.

Run existing tests through the same image:

    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml run --rm e2e /src/scripts/run-sdrpp-e2e.sh -f test_lsb_startup
    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml run --rm e2e /src/scripts/run-sdrpp-e2e.sh /src/e2e/test_frequency_manager.py

Capture the file-source waterfall and take a PNG screenshot:

    docker compose -f repos/SDRPlusPlusBrown/docker/sdrpp-compose.yaml exec sdrpp python3 /src/scripts/capture-waterfall.py
    docker cp sdrpp-dev-sdrpp-1:/captures/waterfall.png ./waterfall.png

The capture helper reads the recording metadata, checks that FFT rows advance,
and writes `waterfall.png` and `waterfall.json` in the `sdrpp-captures` volume.

The manager wrapper provides the same repeatable entry points:

    scripts/sdrpp-stack.sh up
    scripts/sdrpp-stack.sh test -f test_lsb_startup
    scripts/sdrpp-stack.sh capture
    scripts/sdrpp-stack.sh ps
