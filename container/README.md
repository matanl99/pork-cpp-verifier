# Pork in a container

The image holds pork and everything it runs: Clang 23, the libstdc++ that
`summaries/std.txt` is written against, CBMC, CaDiCaL, ESBMC with Bitwuzla and
Z3, and Frama-C with Eva. Nothing else has to be installed on the host.

## Build

From the repository root:

```sh
docker build -f container/Dockerfile -t pork .
```

The build takes a while: it compiles CBMC, ESBMC, Bitwuzla and Frama-C. `JOBS`
(default 4) sets the parallel jobs per stage. BuildKit builds the prover stages
side by side, so the total is several times `JOBS`; a C++ job can take 1–2 GB.
`podman build` works the same way.

| Component | Version | Why this one |
|---|---|---|
| Arch Linux snapshot (`ARCH_SNAPSHOT`) | 2026/12/11 | Clang 23.1.5 and GCC 16.2.1, as the corpus is tested with |
| CBMC | 6.11.0 | Default prover |
| CaDiCaL | 3.0.1 with `cadical-3.0.1-tier.patch` | CBMC's SAT solver. 3.1.0 triggers a CBMC 6.11 trace invariant |
| ESBMC | commit `d840437` | `--silver-prover=esbmc`, built against Clang 22 |
| Bitwuzla | commit `47db2d3` | ESBMC's default solver |
| Frama-C | 33.0 (opam) | Eva (`--silver-eva`) |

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
  host are not visible. Build your own image on top instead of mounting the
  host's `/usr/include`, which would mix two standard libraries:

  ```dockerfile
  FROM pork
  RUN pacman -Sy --noconfirm zeromq
  ```

- The image is for x86-64. On other machines it runs under emulation, which is
  slow.

## Licences

The image contains third-party programs under their own licences: LLVM/Clang
(Apache 2.0 with LLVM exception), CBMC, CaDiCaL (MIT), ESBMC, Bitwuzla, Z3
(MIT), Frama-C, and GCC's libstdc++. Check their terms before you publish the
image.
