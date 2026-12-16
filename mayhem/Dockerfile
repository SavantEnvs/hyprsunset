# syntax=docker/dockerfile:1.7
#
# Commit-image Dockerfile (SMALL form, PREFERRED) — builds ON TOP of the org C/C++ base
# image (ghcr.io/savantenvs/base). The base already provides debian + clang/llvm +
# libFuzzer/afl++ + the identities + the build-contract ENV, so this only adds the
# per-commit build (built on top of the prebuilt base, rather than building the toolchain in-image).
#
# Build (from the repo root):
#   DOCKER_BUILDKIT=1 docker build -f mayhem/Dockerfile \
#       --build-arg COMMIT=$(git rev-parse HEAD) \
#       [--build-arg SOURCE_DATE_EPOCH=$(date +%s)] \
#       -t mytag .

# The org base, pinned to a fixed DATE-tagged base (YYYYMMDD; shared by all integrations
# minted against it). Use the current dated tag; pin by digest in production: ...base@sha256:<digest>.
FROM ghcr.io/savantenvs/base:20261023

ARG COMMIT
ARG REPO_URL
# SOURCE_DATE_EPOCH stays an ARG (available to build.sh); do NOT bake it as an ENV — an
# empty value breaks clang ("must be a non-negative decimal integer") both here and for
# any in-image rebuild. build.sh unsets it when empty.
ARG SOURCE_DATE_EPOCH

# Sanitizer override: the base exports SANITIZER_FLAGS (ASan+UBSan, halting) as the default.
# To change it for a build (e.g. ASan-only, or add MSan): --build-arg SANITIZER_FLAGS="...".
# Declare it WITHOUT a default (no '='): an undefaulted ARG lets the base ENV flow through to
# build.sh when not passed, and an explicit --build-arg overrides it. (An empty default — `=` —
# would instead shadow the base ENV and silently wipe the sanitizers.)
ARG SANITIZER_FLAGS
# Coverage (optional, off by default): instrument the TEST build to measure how much of the project
# the suite exercises — --build-arg COVERAGE_FLAGS="-fprofile-instr-generate -fcoverage-mapping".
# Empty by default (no effect on the normal oracle build); build.sh appends it to the test build only.
ARG COVERAGE_FLAGS=
# Build parallelism (optional). build.sh falls back to nproc when unset: --build-arg MAYHEM_JOBS=8
ARG MAYHEM_JOBS=

# hyprsunset needs apt's wayland + pixman + pugixml + tzdata (std::chrono::current_zone()), plus four
# hyprwm projects Debian does not package. Those are built once from pinned release tarballs (sha256)
# into /opt/toolchains/deps/<name>-<version>/ (SPEC §6.2 item 19): source in src/, an out-of-tree,
# uninstrumented -gdwarf-3 build, static lib*.a archives (their CMake only builds shared libraries, so
# the PIC objects are archived and the .so files dropped), headers, pkg-config files and the
# hyprwayland-scanner code generator. build.sh finds them through PKG_CONFIG_PATH/PATH below.
USER root
RUN [ -n "$SOURCE_DATE_EPOCH" ] && repro-sources-list.sh || true ; \
    apt-get update && apt-get install -yq --no-install-recommends \
      libwayland-dev wayland-protocols libpixman-1-dev libpugixml-dev tzdata \
 && rm -rf /var/lib/apt/lists/*
ARG HYPRUTILS_VER=0.14.5
ARG HYPRUTILS_SHA256=99003c2402a7be3a1bc0895e2b19cd9d177a5d995e42f649343245a4c49373cb
ARG HYPRLANG_VER=0.6.8
ARG HYPRLANG_SHA256=d10a0778b646e04d83e8b90cc0f764fb96958c01a15c3c0678d95a40fc647ed5
ARG HYPRWAYLAND_SCANNER_VER=0.4.6
ARG HYPRWAYLAND_SCANNER_SHA256=05f55fd1a20d8ca81b5030980fdb7c87147749230145bdb3745af2741d617f5c
ARG HYPRLAND_PROTOCOLS_VER=0.8.0
ARG HYPRLAND_PROTOCOLS_SHA256=e41ab206d89259fdf2059fdc523c39133e23ed9efa8b0ef0de9aeed61be96e72
ENV PKG_CONFIG_PATH=/opt/toolchains/deps/hyprutils-${HYPRUTILS_VER}/lib/pkgconfig:/opt/toolchains/deps/hyprlang-${HYPRLANG_VER}/lib/pkgconfig:/opt/toolchains/deps/hyprwayland-scanner-${HYPRWAYLAND_SCANNER_VER}/lib/pkgconfig:/opt/toolchains/deps/hyprland-protocols-${HYPRLAND_PROTOCOLS_VER}/share/pkgconfig \
    PATH=/opt/toolchains/deps/hyprwayland-scanner-${HYPRWAYLAND_SCANNER_VER}/bin:$PATH
RUN set -e; \
    dep() { name=$1 ver=$2 sha=$3 lib=$4; d=/opt/toolchains/deps/$name-$ver; \
      mkdir -p "$d/src" /tmp/dep-build; \
      curl -fsSL -o /tmp/dep.tgz "https://github.com/hyprwm/$name/archive/refs/tags/v$ver.tar.gz"; \
      echo "$sha  /tmp/dep.tgz" | sha256sum -c -; \
      tar -xzf /tmp/dep.tgz --strip-components=1 -C "$d/src"; \
      cmake -S "$d/src" -B /tmp/dep-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$d" \
        -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_TESTING=OFF \
        -DCMAKE_C_FLAGS="-O2 -g -gdwarf-3" -DCMAKE_CXX_FLAGS="-O2 -g -gdwarf-3"; \
      cmake --build /tmp/dep-build -j"$(nproc)"; cmake --install /tmp/dep-build; \
      if [ -n "$lib" ]; then rm -f "$d"/lib/*.so*; \
        find /tmp/dep-build/CMakeFiles/$lib.dir -name '*.o' | sort | xargs ar rcs "$d/lib/lib$lib.a"; fi; \
      rm -rf /tmp/dep-build /tmp/dep.tgz; chmod -R a+rX "$d"; }; \
    dep hyprutils "$HYPRUTILS_VER" "$HYPRUTILS_SHA256" hyprutils; \
    dep hyprlang "$HYPRLANG_VER" "$HYPRLANG_SHA256" hyprlang; \
    dep hyprwayland-scanner "$HYPRWAYLAND_SCANNER_VER" "$HYPRWAYLAND_SCANNER_SHA256" ""; \
    dep hyprland-protocols "$HYPRLAND_PROTOCOLS_VER" "$HYPRLAND_PROTOCOLS_SHA256" ""
USER mayhem

# Source enters from the build CONTEXT (the CI checkout): the FULL repo (incl. .git
# history) is copied to /mayhem as `mayhem`; build.sh builds in place.
USER mayhem
WORKDIR /mayhem
COPY --chown=2000:2000 . /mayhem

# Anything a Dockerfile step materializes into the tree (downloaded fixtures, generated headers,
# vendored deps) MUST be committed or (re)created by build.sh: rlenv's patch grader runs
# `git clean -ffdX` before every graded build, so a gitignored, untracked file is gone by then and
# every honest patch scores zero (SPEC §6.2 item 16; verify-repo.sh checks it).
#
# OPTIONAL compile-cache pre-fill (SPEC §6.2 item 18). Bases minted with /opt/mayhem/ccache/prefill
# run the build under rlenv's pinned ccache, so the patch grader's first (otherwise cold) rebuild is
# warm — this is what keeps large C/C++ targets inside the build time limit. Older bases fall back to
# the plain build; a missing or stale pre-fill only costs a cold cache. Never enable ccache in
# build.sh or via ENV/PATH, and keep the compiler resolving by name (CC=clang) or nothing is cached.
RUN if [ -x /opt/mayhem/ccache/prefill ]; then /opt/mayhem/ccache/prefill bash mayhem/build.sh; \
    else bash mayhem/build.sh; fi

# Run the project's functional tests at build time IF the repo ships them (mayhem/test.sh is
# optional — omit it only when the repo has no tests meaningful for RL). A failing suite fails the
# image build, so the commit image is guaranteed to build AND pass its own tests.
RUN if [ -f mayhem/test.sh ]; then bash mayhem/test.sh; else echo "no mayhem/test.sh — repo ships no functional tests"; fi

LABEL org.opencontainers.image.source="${REPO_URL}" \
      org.opencontainers.image.revision="${COMMIT}" \
      rlenv.tier="commit" \
      rlenv.source_date_epoch="${SOURCE_DATE_EPOCH}" \
      rlenv.user="mayhem"

USER mayhem
WORKDIR /mayhem
