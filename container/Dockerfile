# Pork with every prover it uses, in one image.
#
#   docker build -f container/Dockerfile -t pork .        (from the repository root)
#   docker run --rm -v "$PWD:$PWD" -w "$PWD" pork src/f.cpp -- -std=c++23
#
# See container/README.md. Versions are pinned so that verdicts match the
# corpus: an Arch Linux Archive snapshot gives the same Clang and libstdc++
# that summaries/std.txt is written against, and each prover is built from a
# fixed release or commit.

ARG ARCH_SNAPSHOT=2026/12/11
# Parallel build jobs per stage (BuildKit builds the prover stages side by side;
# a C++ job takes 1-2 GB). Raise with care.
ARG JOBS=4
# yes: Frama-C with Eva is in the image. no: 3.5 GB instead of 5.5; Silver
# then runs without Eva, which only costs prover time.
ARG EVA=yes

# --- base: a pinned Arch Linux --------------------------------------------
# The full name: Docker and Podman read it the same, whatever registries a
# machine searches for a short one.
FROM docker.io/library/archlinux:base AS base
ARG ARCH_SNAPSHOT
RUN echo "Server = https://archive.archlinux.org/repos/${ARCH_SNAPSHOT}/\$repo/os/\$arch" > /etc/pacman.d/mirrorlist \
 && sed -i 's/^#\?ParallelDownloads.*/ParallelDownloads = 8/' /etc/pacman.conf \
 && pacman -Syyuu --noconfirm \
 && pacman -S --noconfirm --needed gcc clang llvm-libs clang22 llvm22-libs boost-libs z3 gmp cadical tomlplusplus \
 && pacman -Scc --noconfirm

# --- build: compilers and build tools -------------------------------------
FROM base AS build
RUN pacman -S --noconfirm --needed base-devel git cmake ninja python meson llvm llvm22 \
      boost gtest flex bison pkgconf zlib opam graphviz \
 && pacman -Scc --noconfirm

# --- CaDiCaL 3.0.1 with one fix (cbmc's external SAT solver) ---------------
FROM build AS cadical
ARG JOBS
COPY container/cadical-3.0.1-tier.patch /tmp/
RUN git clone --depth 1 --branch rel-3.0.1 https://github.com/arminbiere/cadical.git /src/cadical \
 && cd /src/cadical && git apply /tmp/cadical-3.0.1-tier.patch \
 && ./configure && make -j"$JOBS" \
 && install -Dm755 build/cadical /out/usr/local/bin/cadical \
 && install -Dm644 LICENSE /out/usr/share/licenses/cadical/LICENSE

# --- CBMC 6.11.0 -----------------------------------------------------------
# CBMC builds with -Werror; GCC 16 warns where GCC 15 did not.
FROM build AS cbmc
ARG JOBS
RUN git clone --depth 1 --branch cbmc-6.11.0 https://github.com/diffblue/cbmc.git /src/cbmc \
 && cmake -S /src/cbmc -B /src/cbmc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DWITH_JBMC=OFF \
      "-DCMAKE_CXX_FLAGS=-Wno-error=sfinae-incomplete -Wno-error=unused-but-set-variable -Wno-error=array-bounds -Wno-error=stringop-overflow -Wno-error=dangling-reference" \
 && cmake --build /src/cbmc/build --target cbmc goto-cc goto-instrument -j "$JOBS" \
 && install -Dm755 -t /out/usr/local/bin /src/cbmc/build/bin/cbmc /src/cbmc/build/bin/goto-cc /src/cbmc/build/bin/goto-instrument \
 && install -Dm644 /src/cbmc/LICENSE /out/usr/share/licenses/cbmc/LICENSE

# --- Bitwuzla, then ESBMC (built against Clang 22, as upstream supports) ----
FROM build AS esbmc
ARG JOBS
ARG BITWUZLA_COMMIT=47db2d3975d4fb3a5ca5e5dc98e97c03e4312dd9
ARG ESBMC_COMMIT=d84043799df0c0b63692819614a20ad11ffeef1d
RUN git clone https://github.com/bitwuzla/bitwuzla.git /src/bitwuzla \
 && cd /src/bitwuzla && git checkout "$BITWUZLA_COMMIT" \
 && ./configure.py release --shared --prefix /usr/local \
 && cd build && meson compile -j "$JOBS" && meson install \
 && meson install --destdir /out \
 && install -Dm644 /src/bitwuzla/COPYING /out/usr/share/licenses/bitwuzla/COPYING
RUN git clone https://github.com/esbmc/esbmc.git /src/esbmc \
 && cd /src/esbmc && git checkout "$ESBMC_COMMIT" \
 && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=Off \
      -DLLVM_DIR=/usr/lib/llvm22/lib/cmake/llvm -DClang_DIR=/usr/lib/llvm22/lib/cmake/clang \
      -DENABLE_Z3=On -DENABLE_BITWUZLA=On -DBitwuzla_DIR=/usr/local \
      -DDOWNLOAD_DEPENDENCIES=On -DENABLE_BUNDLE_LIBC_32BIT=OFF -DESBMC_BUNDLE_LIBC_32BIT=OFF \
      -DCMAKE_INSTALL_PREFIX=/usr/local \
 && cmake --build build -j "$JOBS" \
 && DESTDIR=/out cmake --install build \
 && install -Dm644 COPYING /out/usr/share/licenses/esbmc/COPYING

# --- Frama-C 33.0 (Eva) through opam --------------------------------------
# With EVA=no the stage only leaves an empty switch directory behind.
# The licence texts of Frama-C and of the OCaml libraries it links are kept
# in /out/usr/share/licenses/opam/<package>/ before the docs are removed.
FROM build AS framac
ARG JOBS
ARG EVA
ENV OPAMROOT=/opt/opam OPAMYES=1 OPAMCONFIRMLEVEL=unsafe-yes
RUN mkdir -p /out/usr/share/licenses \
 && if [ "$EVA" = yes ]; then \
      opam init --bare --disable-sandboxing --no-setup \
   && opam switch create default ocaml-base-compiler.5.4.1 \
   && opam install --switch default -j "$JOBS" frama-c.33.0 \
   && for d in /opt/opam/default/doc/*/; do \
        pkg=$(basename "$d"); \
        find "$d" -maxdepth 2 -type f \( -iname 'LICEN[CS]E*' -o -iname 'COPYING*' -o -iname 'COPYRIGHT*' \) \
          -exec install -Dm644 -t "/out/usr/share/licenses/opam/$pkg" {} + ; \
      done \
   && opam clean --all-switches --download-cache --logs --repo-cache \
   && rm -rf /opt/opam/default/.opam-switch/sources /opt/opam/default/doc /opt/opam/default/man /opt/opam/repo ; \
    elif [ "$EVA" != no ]; then echo "EVA must be yes or no" >&2; exit 1; fi \
 && mkdir -p /opt/opam/default

# --- pork ------------------------------------------------------------------
# Built at /opt/pork/src: the binary finds contracts/ by that path.
FROM build AS pork
ARG JOBS
COPY . /opt/pork/src
RUN cd /opt/pork/src && rm -rf build \
 && cmake --preset release && cmake --build --preset release --target pork -j "$JOBS"

# --- the image -------------------------------------------------------------
FROM base
ARG EVA
LABEL org.opencontainers.image.title="pork" \
      org.opencontainers.image.description="Pork with Clang 23, CBMC, CaDiCaL, ESBMC and (EVA=yes) Frama-C/Eva" \
      org.opencontainers.image.licenses="MPL-2.0"
COPY --from=cadical /out/ /
COPY --from=cbmc /out/ /
COPY --from=esbmc /out/ /
COPY --from=framac /opt/opam/default /opt/opam/default
COPY --from=framac /out/usr/share/licenses/ /usr/share/licenses/
COPY --from=pork /opt/pork/src/build/release/pork /usr/local/bin/pork
COPY --from=pork /opt/pork/src/contracts /opt/pork/src/contracts
COPY --from=pork /opt/pork/src/include /opt/pork/include
COPY LICENSE NOTICE /opt/pork/
COPY LICENSE NOTICE /usr/share/licenses/pork/
# {fmt}: a header-only-capable library that code analysed for STN-170 uses.
# The snapshot is pinned, so -Sy cannot mix versions.
RUN pacman -Sy --noconfirm --needed fmt && pacman -Scc --noconfirm
# Arch does not search /usr/local/lib (Bitwuzla, for ESBMC).
# Each tool is run once, so a broken build fails here and not at the user.
RUN echo /usr/local/lib > /etc/ld.so.conf.d/usr-local.conf && ldconfig \
 && if [ "$EVA" = yes ]; then ln -s /opt/opam/default/bin/frama-c /usr/local/bin/frama-c && frama-c -version; fi \
 && pork --version && cbmc --version && esbmc --version && cadical --version && cc --version \
 && command -v prlimit setsid
ENTRYPOINT ["pork"]
