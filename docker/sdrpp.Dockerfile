FROM debian:trixie

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    cmake \
    ffmpeg \
    g++ \
    libfftw3-dev \
    libgl1-mesa-dev \
    libgl1-mesa-dri \
    libglfw3-dev \
    liborc-0.4-dev \
    libpulse-dev \
    libvolk-dev \
    libsndfile-dev \
    librtaudio-dev \
    portaudio19-dev \
    libzstd-dev \
    patch \
    make \
    pkg-config \
    psmisc \
    python3 \
    unzip \
    util-linux \
    xvfb \
    x11-utils \
    xauth \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . /src
