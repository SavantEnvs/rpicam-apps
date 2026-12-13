# syntax=docker/dockerfile:1.7
#
# Commit image for rpicam-apps (savantenvs integration). Build from the repo root:
#   DOCKER_BUILDKIT=1 docker build -f mayhem/Dockerfile --build-arg COMMIT=$(git rev-parse HEAD) -t rpicam-apps .
FROM ghcr.io/savantenvs/base:20261023

ARG COMMIT
ARG REPO_URL
ARG SOURCE_DATE_EPOCH
ARG SANITIZER_FLAGS
ARG COVERAGE_FLAGS=
ARG MAYHEM_JOBS=

USER root
RUN [ -n "$SOURCE_DATE_EPOCH" ] && repro-sources-list.sh || true ; \
    apt-get update && apt-get install -yq --no-install-recommends \
        libboost-program-options-dev libboost-dev libexif-dev libtiff-dev libpng-dev libjpeg-dev \
        meson ninja-build pkg-config python3-yaml python3-ply python3-jinja2 libyaml-dev libudev-dev \
 && rm -rf /var/lib/apt/lists/*

# libcamera: rpicam-apps tracks the Raspberry Pi fork of libcamera (controls::rpi, current control
# names); Debian's libcamera-dev 0.4 does not build it. Built once from a pinned tarball (sha256),
# source kept in /opt/toolchains/deps/libcamera-<ver>/src, built out of tree with -gdwarf-3, and
# uninstrumented like any apt library. The rpi/vc4 pipeline is enabled only because that is what
# generates the controls::rpi vendor controls rpicam-apps uses; no IPA modules, no apps. udev is on:
# its device enumerator starts with zero cameras in a container, where the sysfs fallback fails
# (no /sys/bus/media) and RPiCamApp's camera manager, which Options::Parse starts, would throw.
# libcamera only builds as a shared library (its meson.build uses shared_library()), so it is
# installed to /usr/local (like an apt library) rather than as a static lib under deps/.
ARG LIBCAMERA_TAG=v0.8.0+rpt20261104
ARG LIBCAMERA_SHA256=eff8605adb87fbca0cb200aaeb3dacbebbdc6d78582bb7ef53ad38e127654bb9
RUN d=/opt/toolchains/deps/libcamera-0.8.0+rpt20261104 && mkdir -p "$d/src" /tmp/lc-build \
 && curl -fsSL -o /tmp/lc.tgz "https://github.com/raspberrypi/libcamera/archive/refs/tags/$(echo "$LIBCAMERA_TAG" | sed 's/+/%2B/').tar.gz" \
 && echo "${LIBCAMERA_SHA256}  /tmp/lc.tgz" | sha256sum -c - \
 && tar -xzf /tmp/lc.tgz --strip-components=1 -C "$d/src" \
 && cd "$d/src" && meson setup /tmp/lc-build --prefix=/usr/local --libdir=lib -Dbuildtype=plain \
        -Dc_args="-O2 -g -gdwarf-3" -Dcpp_args="-O2 -g -gdwarf-3" \
        -Dpipelines=rpi/vc4 -Dipas=[] -Dcam=disabled -Dqcam=disabled -Dgstreamer=disabled -Dv4l2=false \
        -Ddocumentation=disabled -Dtest=false -Dlc-compliance=disabled -Dpycamera=disabled -Dtracing=disabled \
 && ninja -C /tmp/lc-build install && ldconfig \
 && cd / && rm -rf /tmp/lc-build /tmp/lc.tgz && chmod -R a+rX "$d"

USER mayhem
WORKDIR /mayhem
COPY --chown=2000:2000 . /mayhem

RUN if [ -x /opt/mayhem/ccache/prefill ]; then /opt/mayhem/ccache/prefill bash mayhem/build.sh; \
    else bash mayhem/build.sh; fi

RUN if [ -f mayhem/test.sh ]; then bash mayhem/test.sh; else echo "no mayhem/test.sh"; fi

LABEL org.opencontainers.image.source="${REPO_URL}" \
      org.opencontainers.image.revision="${COMMIT}" \
      rlenv.tier="commit" \
      rlenv.source_date_epoch="${SOURCE_DATE_EPOCH}" \
      rlenv.user="mayhem"

USER mayhem
WORKDIR /mayhem
