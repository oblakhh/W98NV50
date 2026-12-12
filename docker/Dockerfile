# SPDX-License-Identifier: MIT
#
# The build image of W98NV50 (docs/build.md "The build container"): make,
# gcc, libc6-dev and python3 (the Linux side and make test), git (make
# doc-check, VERSION.TXT), MinGW-w64 for i686 in its win32 thread variant
# (nv50hal.dll, nv50cpl.dll, nv50gl.dll, the 32-bit guest tools), Open
# Watcom 2 in /opt/watcom (nv50core.vxd, nv50.drv, the Win16 and DOS
# tools, DOS/32A from its binw/), zip (make baremetal). Nothing of the
# repository is copied into the image: the checkout is mounted at /work.
#
#   docker build -t w98nv50-build -f docker/Dockerfile docker/
#   docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
#       -v "$PWD:/work" w98nv50-build make baremetal
#
# Pinned: the base image by its digest, the MinGW-w64 packages by their
# versions in the release pocket of Ubuntu 26.04 (the reference host's),
# and the Open Watcom archive by its release tag and sha256 (GitHub's
# published digest of the asset). Change a tag and its digest together.

FROM ubuntu:resolute-20261123@sha256:a8417def3fc37c2d8cf513fe69ef871d415a45a27847779fae461c5047710edd

ARG MINGW_GCC=13.2.0-6ubuntu1+26.1
ARG MINGW_BINUTILS=2.45.90.20260125-1ubuntu1+13.3
ARG MINGW_RUNTIME=13.0.0-2ubuntu1
ARG OW_TAG=2026-11-01-Build
ARG OW_SHA256=89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48

# gcc-mingw-w64-i686-win32 alone (not the gcc-mingw-w64-i686 metapackage,
# which also brings the posix variant): i686-w64-mingw32-gcc is then the
# win32 one, which links no winpthreads (docs/build.md "Requirements")
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        make gcc libc6-dev python3 git zip \
        ca-certificates curl xz-utils \
        gcc-mingw-w64-i686-win32="${MINGW_GCC}" \
        gcc-mingw-w64-i686-win32-runtime="${MINGW_GCC}" \
        gcc-mingw-w64-base="${MINGW_GCC}" \
        binutils-mingw-w64-i686="${MINGW_BINUTILS}" \
        mingw-w64-i686-dev="${MINGW_RUNTIME}" \
        mingw-w64-common="${MINGW_RUNTIME}" \
 && rm -rf /var/lib/apt/lists/* \
 && i686-w64-mingw32-gcc -v 2>&1 | grep -q '^Thread model: win32$' \
 && command -v i686-w64-mingw32-windres >/dev/null

# Open Watcom 2 snapshot (the archive unpacks binl64/, binw/, h/, lib386/
# ... at its top level). The build runs the x86-64 Linux binaries (binl64)
# and binds DOS/32A from binw/.
RUN curl -fsSL -o /tmp/ow.tar.xz \
        "https://github.com/open-watcom/open-watcom-v2/releases/download/${OW_TAG}/ow-snapshot.tar.xz" \
 && echo "${OW_SHA256}  /tmp/ow.tar.xz" | sha256sum -c - \
 && mkdir -p /opt/watcom \
 && tar -xJf /tmp/ow.tar.xz -C /opt/watcom \
 && rm /tmp/ow.tar.xz \
 && test -x /opt/watcom/binl64/wcc386 && test -f /opt/watcom/binw/dos32a.exe

ENV WATCOM=/opt/watcom
WORKDIR /work
