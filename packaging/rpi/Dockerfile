# Cross-build environment for Raspberry Pi OS (DIST=trixie or bookworm).
# The compiler runs natively on the build machine; Qt and the other target
# libraries are Debian's arm64/armhf packages, which are the ones Raspberry
# Pi OS installs, so the .deb's dependencies resolve on the Pi.
ARG DIST=trixie
FROM debian:${DIST}
ARG ARCH=arm64
ARG TRIPLET=aarch64-linux-gnu
ENV DEBIAN_FRONTEND=noninteractive
RUN dpkg --add-architecture ${ARCH} && apt-get update && apt-get install -y --no-install-recommends \
        cmake ninja-build file dpkg-dev pkgconf \
        g++-${TRIPLET} \
        qt6-base-dev qt6-base-dev-tools qt6-serialport-dev \
        qt6-base-dev:${ARCH} qt6-serialport-dev:${ARCH} \
        libgl-dev:${ARCH} libegl-dev:${ARCH} libvulkan-dev:${ARCH} libxkbcommon-dev:${ARCH} \
    && if [ "$(. /etc/os-release; echo $VERSION_CODENAME)" = bookworm ]; then \
        apt-get install -y --no-install-recommends libqt6opengl6-dev libqt6opengl6-dev:${ARCH}; fi \
    && rm -rf /var/lib/apt/lists/*
