# docker/

Here you find the build image of W98NV50: one image with every tool
`make`, `make test`, `make win98` and `make baremetal` need, so the
project builds the same way on any x86-64 Linux machine with Docker and
in CI. What it holds, its pins and how CI and the releases use it are in
[docs/build.md](../docs/build.md) "The build container", the versions of
its compilers in [docs/toolchain.md](../docs/toolchain.md) "Versions".

| File | What |
| --- | --- |
| `Dockerfile` | the image: Ubuntu 26.04 pinned by digest, with make, gcc, python3, git, zip, MinGW-w64 for i686 (win32 thread variant) at pinned package versions, and Open Watcom 2 in `/opt/watcom` from a pinned snapshot, its sha256 checked |

## Use

The repository is not copied into the image. You mount your checkout at
`/work`, the working directory, and run the container as yourself, so
everything the build writes (`build/`, `install/out/`) belongs to you.
`HOME=/tmp` gives the tools a writable home, since your user ID has no
entry in the image.

    docker build -t w98nv50-build -f docker/Dockerfile docker/
    docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$PWD:/work" w98nv50-build make -j2 baremetal

Any other target works the same way (`make test`, `make clean`). The kit
is then `install/out/W98NV50-<version>.zip`. Building the image needs
the network once: the Ubuntu packages and the Open Watcom archive from
GitHub.

In a git worktree, `.git` is a file that points into the main
checkout's `.git/`. Mount that directory too, at the same path, or
`make doc-check` and the kit's `VERSION.TXT` find no commits:

    docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$PWD:$PWD" -v "$MAIN/.git:$MAIN/.git:ro" -w "$PWD" \
        w98nv50-build make test

where `$MAIN` is the main checkout.
