# Pork in a container

The image holds pork and everything it runs: Clang 23, the libstdc++ that
`summaries/std.txt` is written against, CBMC, CaDiCaL, ESBMC with Bitwuzla and
Z3, and Frama-C with Eva. The host needs Docker or Podman.

No image is published: you build your own from this Dockerfile. The build
downloads the sources of each tool at the version given below, so the image
does not depend on what is installed on your machine.

## Build

From the root of a clone of this repository (the image contains pork as it
is in that checkout):

```sh
docker build -f container/Dockerfile -t pork .
```

The build takes a while (about 20 minutes on a desktop machine): it compiles CBMC, ESBMC, Bitwuzla and Frama-C. The image is
about 5.5 GB (3.5 GB with `EVA=no`). Build arguments, given as `--build-arg NAME=value`:

| Argument | Default | Effect |
|---|---|---|
| `JOBS` | 4 | Parallel jobs per stage. BuildKit builds the prover stages side by side, so the total is several times `JOBS`; a C++ job can take 1–2 GB. |
| `EVA` | `yes` | `no` leaves out Frama-C, 2 GB of the image. Silver then runs without Eva: the verdicts are the same, proofs that Eva would have settled go to the prover instead. |
| `ARCH_SNAPSHOT` | 2026/12/11 | The Arch Linux Archive date. Change it only together with pork's Clang version: the verdicts are tested against this one. |

| Component | Version | Why this one |
|---|---|---|
| Arch Linux snapshot (`ARCH_SNAPSHOT`) | 2026/12/11 | Clang 23.1.5 and GCC 16.2.1, as the corpus is tested with |
| CBMC | 6.11.0 | Default prover |
| CaDiCaL | 3.0.1 with `cadical-3.0.1-tier.patch` | CBMC's SAT solver. 3.1.0 triggers a CBMC 6.11 trace invariant |
| ESBMC | commit `d840437` | `--silver-prover=esbmc`, built against Clang 22 |
| Bitwuzla | commit `47db2d3` | ESBMC's default solver |
| Frama-C | 33.0 (opam) | Eva (`--silver-eva`) |

## Rootless Podman

From the repository root, build as your regular user. The relative link
`container/Containerfile` points to `Dockerfile`, so both tools use the
same pinned versions and build arguments.

```sh
podman build -f container/Containerfile -t localhost/pork .
```

From your project's root, mount the sources at their original path so that
the compilation database still resolves them. Adjust the memory limit to
fit the host.

```sh
podman run --rm --userns=keep-id --memory=8g -e HOME=/tmp \
  -v "$PWD:$PWD" -w "$PWD" localhost/pork \
  --verdicts-out=verdicts.jsonl src/f.cpp -- -std=c++23
podman run --rm --userns=keep-id --memory=8g -e HOME=/tmp \
  -v "$PWD:$PWD" -w "$PWD" localhost/pork \
  --silver --silver-jobs=1 -p build src/core/*.cpp
```

With `--userns=keep-id`, Pork runs with your user and group IDs and you own
the output files on the host. The temporary home is writable and disappears
with the container. On an enforcing SELinux host use `-v "$PWD:$PWD:Z"` for
a private project directory. This relabels the directory for one container.
Use `:z` if several containers share that directory.

## Run

Mount the sources at the same absolute path, so that paths in
`compile_commands.json` resolve:

```sh
docker run --rm -v "$PWD:$PWD" -w "$PWD" pork src/f.cpp -- -std=c++23
docker run --rm -v "$PWD:$PWD" -w "$PWD" pork --silver -p build src/core/*.cpp
```

Pork's annotation headers are in `/opt/pork/include`:
`-- -std=c++23 -I/opt/pork/include`.

Useful options:

- A shell function saves typing:

  ```sh
  pork() { docker run --rm --memory=16g -v "$PWD:$PWD" -w "$PWD" pork "$@"; }
  ```

- `--memory=16g`: the provers can use a lot of memory on large functions.
  Without a limit they can exhaust the host.
- `-v pork-cache:/cache -e XDG_CACHE_HOME=/cache`: keeps Silver's proof cache
  (`$XDG_CACHE_HOME/pork/silver`) between runs.
- `--user "$(id -u):$(id -g)"`: files that pork writes (`--reasons-out`,
  `--keep-c`) are then owned by you. Set `-e HOME=/tmp` with it, and give the
  cache volume to that user (or use a host directory you own).

## What the verdicts assume

- **The analysed build is the container's.** The programs in the image use
  only the image's libraries, so the host's libstdc++ never mixes with them.
  But pork reads your code with the image's headers (libstdc++ from GCC
  16.2.1), and the verdict holds for the code as Clang 23 and those headers see
  it (see "The analysed build" in [docs/coverage.md](../docs/coverage.md)). If
  your project is built with another standard library on the host:
  - code that compiles there may not compile against GCC 16's headers (a
    header that an older version included indirectly); pork then gives no
    verdict for it, it does not guess;
  - include paths of the host's compiler in `compile_commands.json`
    (`-isystem /usr/lib/gcc/x86_64-linux-gnu/13/include`) do not exist in the
    image;
  - conditions on the library version (`_GLIBCXX_RELEASE`, `__GLIBCXX__`)
    take the image's branch.

  Pork's own knowledge of the standard library (`summaries/std.txt`, the
  Silver models) is written against this libstdc++, which is why the image
  pins it. libc++ and the MSVC STL are not supported, in the image or
  outside it.
- **Headers your project uses must be in the image.** Libraries installed on the
  host are not visible. Build your own image on top (see "Your own
  project's libraries" below) instead of mounting the host's `/usr/include`,
  which would mix two standard libraries.

- The image is for x86-64. On other machines it runs under emulation, which is
  slow.

## Your own project's libraries

A project that includes headers of other libraries needs them in the image.
Write a Dockerfile in your project that starts from the image you built:

```dockerfile
FROM pork
RUN pacman -Sy --noconfirm --needed zeromq boost && pacman -Scc --noconfirm
```

```sh
docker build -t pork-myproject .
docker run --rm -v "$PWD:$PWD" -w "$PWD" pork-myproject -p build src/*.cpp
```

The package mirror in the image is the same pinned snapshot, so the packages
fit the image's libstdc++. Generate `compile_commands.json` on the host as
usual; the image has no build tools.

## Licences

Pork is under MPL 2.0. The image also contains third-party programs under
their own licences: LLVM/Clang (Apache 2.0 with LLVM exception), CBMC
(BSD 4-clause), CaDiCaL (MIT), ESBMC (Apache 2.0 for its own code, BSD
4-clause for the parts from CBMC), Bitwuzla (MIT), Z3 (MIT),
Frama-C (LGPL 2.1) and the OCaml libraries it uses, and GCC's libstdc++
(GPL 3 with the runtime library exception). Their licence texts are in
`/usr/share/licenses/` in the image (Frama-C and the OCaml libraries under
`/usr/share/licenses/opam/`). The image is built for your own use. Read
their terms before you give it to someone else: ESBMC's `COPYING` warns that
its BSD 4-clause parts do not combine with GPL-licensed libraries in a
distributed binary.
