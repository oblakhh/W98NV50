# Plan: test what we ship

Here you find the plan for building every kit we test in the build
image, so that the kit a release publishes is the kit that ran on the
cards. It belongs to [roadmap.md](../roadmap.md) item 4. The image is
`docker/Dockerfile` ([build.md](../build.md) "The build container").

## The situation (measured 2026-12-20)

- CI and the release workflow build the kit inside the image: Ubuntu
  26.04 by digest, MinGW by package version, Open Watcom by release
  tag and checksum.
- A kit for the VM or the test PC is built on the host, with the host's
  own compilers. The host has the image's MinGW packages, version for
  version. Its Open Watcom snapshot is one day older (Oct 31 against
  Nov 1 2026).
- The kit of one commit and one `SOURCE_DATE_EPOCH`, built in the image
  and on the host, has 53 files. 50 are byte for byte the same. Three
  differ:
  - `NV50.DRV` in one byte, a time stamp in its version resource,
  - `VERSION.TXT` in the build time, which comes from the clock,
  - `BENCH\GLTEST.EXE` in the order of its code, which follows the
    host's locale.
- Nothing keeps it that way. A package update on the host or a new
  Open Watcom snapshot changes the host's builds without a word.

## Goal

The kit a release publishes is the kit that was tested, provably: the
same bytes, shown by a checksum.

## Steps

### S1. One command builds in the image

A script `tools/build/ctr.sh <make target ...>` runs a make target
inside the image. It builds the image when it is missing or when
`docker/Dockerfile` changed (the image's tag carries the file's
checksum), runs as the calling user, mounts the checkout (and the main
`.git` for a worktree) and sets `SOURCE_DATE_EPOCH` from the commit, as
CI does.

`make win98`, `make deploy` and `make baremetal` on the host go through
it by default. `W98NV50_HOST_BUILD=1` keeps the host's compilers for a
machine without Docker. `make`, `make test` and `make hw-test` stay on
the host: they need the card, and none of their output ships.

**Exit**: `make baremetal` on the host gives the image's files, and
`make deploy` and `tools/remote/winupdate.sh` send those.

### S2. The kit is the same every time

- `VERSION.TXT` takes its time from the commit, in UTC.
- The zip files get fixed file times and a fixed order.
- The two host-only differences (`NV50.DRV`'s byte, `GLTEST.EXE`'s
  order) are fixed at the root, so that a host build stays a fair
  cross-check.

**Exit**: two builds of one commit, on the host and in CI, give zips
with the same SHA-256.

### S3. The release checks it

- CI writes the kit's checksums into its log and keeps them with the
  artifact.
- A script `tools/build/kit-verify.sh` takes a CI run or a downloaded
  zip, builds the same commit in the image and compares.
- `winupdate.sh` and `deploy.sh` print the commit and the checksum of
  what they send.
- [build.md](../build.md) "Releases" gets the rule: merge only when CI's
  kit has the checksum of the kit that passed on the cards.

**Exit**: for one release three checksums agree: CI's artifact, the
local image build, and what ran on the test PC.

### S4. Documents

`docs/build.md` (the image is the way to build, the host's compilers
the fallback), `docker/README.md`, `docs/toolchain.md` "Versions",
`CONTRIBUTING.md` and the build lines of `CLAUDE.md`.

## Until then

A release is tested on the snapshot's kit or on a build of the same
commit, as [build.md](../build.md) "Releases" step 3 says.

## Risks and limits

- Docker must run on the build host. Without it the fallback is the
  host's compilers, and the checksum rule catches a difference.
- The first image build needs the network: the Ubuntu packages and the
  Open Watcom archive.
- The host's Linux-side tools (`nv50tool`, the card tests) stay host
  builds. They are test tools and do not ship.
- A changed pin in the image is a new compiler. It needs the full
  gates, as any toolchain change does.
