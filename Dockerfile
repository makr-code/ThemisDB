# syntax=docker/dockerfile:1.7
# ThemisDB production Docker build
# Root Dockerfile: canonical entry point for Docker Desktop and buildx.
# Docker assets (config, manifests, compose files) live under ./docker.

ARG THEMIS_EDITION=COMMUNITY
ARG ENABLE_LLM=ON
ARG ENABLE_MCP=ON
ARG ENABLE_GPU=ON
ARG FORCE_CPU_ONLY=OFF
ARG BUILD_TESTS=OFF
ARG BUILD_BENCHMARKS=OFF
ARG LLAMA_CPP_REF=e62fa13c2497b2cd1958cb496e9489e86bbd5182
# Must match the builtin-baseline in all docker/vcpkg-*.json manifests.
# Fetching at this exact commit ensures `git show <baseline>:versions/baseline.json` succeeds
# even with a shallow clone (the baseline commit IS HEAD of the fetched history).
ARG VCPKG_BASELINE=10b7a178346f3f0abef60cecd5130e295afd8da4

FROM ubuntu:24.04 AS base

ARG TARGETARCH
ARG VCPKG_BASELINE

ENV DEBIAN_FRONTEND=noninteractive \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8 \
    CC=/usr/bin/gcc \
    CXX=/usr/bin/g++ \
    VCPKG_ROOT=/opt/vcpkg \
    VCPKG_FORCE_SYSTEM_BINARIES=1 \
    VCPKG_DISABLE_METRICS=1 \
    VCPKG_DOWNLOADS=/opt/vcpkg/downloads \
    VCPKG_ALLOWED_DOWNLOADER_TOOLS=aria2 \
    VCPKG_USE_ARIA2=ON \
    VCPKG_BUILD_TYPE=release \
    VCPKG_MAX_CONCURRENCY=1

RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    set -eux; \
    EXTRA_COMPILERS=""; \
    if [ "${TARGETARCH}" = "amd64" ]; then \
        EXTRA_COMPILERS="gcc-x86-64-linux-gnu g++-x86-64-linux-gnu"; \
    fi; \
    apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git curl ca-certificates pkg-config \
        zip unzip tar wget flex bison python3 perl nasm autoconf automake autoconf-archive libtool \
        aria2 sccache libssl-dev zlib1g-dev libkrb5-dev libvulkan-dev glslc linux-libc-dev \
        libfmt-dev libspdlog-dev nlohmann-json3-dev libyaml-cpp-dev \
        ${EXTRA_COMPILERS} && \
    apt-get upgrade -y --no-install-recommends && \
    apt-get clean && rm -rf /var/lib/apt/lists/* && \
    if [ ! -d "${VCPKG_ROOT}/.git" ]; then \
        rm -rf "${VCPKG_ROOT}" && \
        git init "${VCPKG_ROOT}" && \
        git -C "${VCPKG_ROOT}" fetch --depth=1 https://github.com/microsoft/vcpkg.git "${VCPKG_BASELINE}" && \
        git -C "${VCPKG_ROOT}" checkout FETCH_HEAD; \
    fi && \
    mkdir -p "${VCPKG_DOWNLOADS}" "${VCPKG_ROOT}/buildtrees" "${VCPKG_ROOT}/packages" && \
    cd "${VCPKG_ROOT}" && ./bootstrap-vcpkg.sh -disableMetrics

FROM base AS deps

ARG THEMIS_EDITION
ARG TARGETARCH
ARG TARGETPLATFORM
WORKDIR /build

COPY docker/vcpkg-*.json ./docker/
RUN set -eux; \
    EDITION=$(echo "${THEMIS_EDITION}" | tr '[:upper:]' '[:lower:]'); \
    if [ -f "docker/vcpkg-${EDITION}.json" ]; then \
        cp "docker/vcpkg-${EDITION}.json" /build/vcpkg.json; \
    elif [ -f "docker/vcpkg.json" ]; then \
        cp "docker/vcpkg.json" /build/vcpkg.json; \
    else \
        echo "ERROR: no vcpkg manifest found for edition ${THEMIS_EDITION}"; exit 1; \
    fi; \
    case "${TARGETPLATFORM}" in \
        linux/amd64) echo "x64-linux" > /tmp/triplet.txt ;; \
        linux/arm64) echo "arm64-linux" > /tmp/triplet.txt ;; \
        linux/arm/v7|linux/arm) echo "arm-linux" > /tmp/triplet.txt ;; \
        *) echo "ERROR: Unsupported target platform ${TARGETPLATFORM} (TARGETARCH=${TARGETARCH})"; exit 1 ;; \
    esac

RUN --mount=type=cache,id=themis-vcpkg-downloads-${TARGETARCH},target=/opt/vcpkg/downloads,sharing=locked \
    --mount=type=cache,id=themis-vcpkg-buildtrees-${TARGETARCH},target=/opt/vcpkg/buildtrees,sharing=locked \
    --mount=type=cache,id=themis-vcpkg-packages-${TARGETARCH},target=/opt/vcpkg/packages,sharing=locked \
    --mount=type=cache,id=themis-vcpkg-root-cache-${TARGETARCH},target=/root/.cache,sharing=locked \
    set -eux; \
    TRIPLET=$(cat /tmp/triplet.txt); \
    find /opt/vcpkg/downloads -name '*.part' -delete || true; \
    find /opt/vcpkg/buildtrees -mindepth 1 -maxdepth 1 -exec rm -rf {} + || true; \
    export VCPKG_BINARY_SOURCES="clear;files,/opt/vcpkg/packages,readwrite"; \
    ${VCPKG_ROOT}/vcpkg install \
        --triplet="${TRIPLET}" \
        --x-manifest-root=/build \
        --x-install-root=/build/vcpkg_installed \
        --allow-unsupported \
        --debug \
        --downloads-root=/opt/vcpkg/downloads; \
    ln -sfn /build/vcpkg_installed/${TRIPLET}/include /build/include; \
    ln -sfn /build/vcpkg_installed/${TRIPLET}/lib /build/lib

FROM base AS llama

ARG ENABLE_LLM
ARG LLAMA_CPP_REF
WORKDIR /opt

RUN if [ "${ENABLE_LLM}" = "ON" ]; then \
        git clone https://github.com/ggerganov/llama.cpp.git /opt/llama.cpp && \
        cd /opt/llama.cpp && \
        git checkout "${LLAMA_CPP_REF}" && \
        cmake -S . -B build -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DGGML_CCACHE=OFF \
            -DLLAMA_BUILD_TESTS=OFF \
            -DLLAMA_BUILD_EXAMPLES=OFF \
            -DLLAMA_BUILD_SERVER=OFF \
            -DLLAMA_BUILD_SHARED_LIB=ON && \
        cmake --build build --parallel 1; \
    else \
        mkdir -p /opt/llama.cpp/build/bin; \
    fi

FROM deps AS build

ARG THEMIS_EDITION
ARG ENABLE_LLM
ARG ENABLE_MCP
ARG ENABLE_GPU
ARG FORCE_CPU_ONLY
ARG BUILD_TESTS
ARG BUILD_BENCHMARKS
ARG TARGETARCH
WORKDIR /src

RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    apt-get update && apt-get install -y --no-install-recommends \
        libcurl4-openssl-dev liblz4-dev libzstd-dev libsnappy-dev \
        libtbb-dev libmimalloc-dev libpugixml-dev libgrpc++-dev \
        libprotobuf-dev protobuf-compiler-grpc libzip-dev libsodium-dev && \
    rm -rf /var/lib/apt/lists/*

COPY CMakeLists.txt VERSION LICENSE ./
COPY cmake ./cmake
COPY include ./include
COPY src ./src
COPY proto ./proto
COPY plugins ./plugins
COPY tests ./tests
COPY docker ./docker
COPY --from=deps /build/vcpkg.json ./vcpkg.json
COPY --from=deps /tmp/triplet.txt /tmp/triplet.txt
COPY --from=llama /opt/llama.cpp /src/llama.cpp

RUN --mount=type=cache,id=themis-vcpkg-downloads-${TARGETARCH},target=/opt/vcpkg/downloads,sharing=locked \
    --mount=type=cache,id=themis-vcpkg-buildtrees-${TARGETARCH},target=/opt/vcpkg/buildtrees,sharing=locked \
    --mount=type=cache,id=themis-vcpkg-packages-${TARGETARCH},target=/opt/vcpkg/packages,sharing=locked \
    --mount=type=cache,id=themis-sccache-${TARGETARCH},target=/root/.cache/themisdb/sccache,sharing=locked \
    set -eux; \
    TRIPLET=$(cat /tmp/triplet.txt); \
    EDITION_UPPER=$(echo "${THEMIS_EDITION}" | tr '[:lower:]' '[:upper:]'); \
    ln -sfn /build/vcpkg_installed /src/vcpkg_installed; \
    cmake -S /src -B /src/build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake \
        -DVCPKG_TARGET_TRIPLET=${TRIPLET} \
        -DVCPKG_INSTALLED_DIR=/src/vcpkg_installed \
        -DVCPKG_MANIFEST_MODE=OFF \
        -DVCPKG_MANIFEST_INSTALL=OFF \
        -DCMAKE_PREFIX_PATH="/src/vcpkg_installed/${TRIPLET};/src/vcpkg_installed/${TRIPLET}/share;/src/vcpkg_installed/${TRIPLET}/lib/cmake" \
        -DTHEMIS_COMPILER_CACHE_PROGRAM=/usr/bin/sccache \
        -DTHEMIS_EDITION=${EDITION_UPPER} \
        -DTHEMIS_ENABLE_LLM=${ENABLE_LLM} \
        -DTHEMIS_ENABLE_MCP=${ENABLE_MCP} \
        -DTHEMIS_ENABLE_GPU=${ENABLE_GPU} \
        -DTHEMIS_ENABLE_VULKAN=$([ "${FORCE_CPU_ONLY}" = "ON" ] && echo "OFF" || echo "${ENABLE_GPU}") \
        -DTHEMIS_ENABLE_CUDA=OFF \
        -DTHEMIS_BUILD_TESTS=${BUILD_TESTS} \
        -DTHEMIS_BUILD_CHIMERA=OFF \
        -DTHEMIS_MODELS_MODE=SKIP \
        -DTHEMIS_BUILD_BENCHMARKS=${BUILD_BENCHMARKS} \
        -DTHEMIS_ENABLE_TRACING=OFF \
        -DTHEMIS_STRICT_BUILD=OFF \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON && \
    cmake --build /src/build --parallel $(nproc) --target themis_server && \
    test -f /src/build/bin/themis_server && \
    mkdir -p /src/build/data

RUN set -eux; \
    mkdir -p /src/runtime-llm-libs; \
    if [ "${ENABLE_LLM}" = "ON" ]; then \
        cp -a /src/build/bin/libllama.so* /src/build/bin/libggml*.so* /src/runtime-llm-libs/; \
    fi

FROM ubuntu:24.04 AS runtime

ARG THEMIS_EDITION
ARG ENABLE_MCP
LABEL org.opencontainers.image.title="ThemisDB" \
    org.opencontainers.image.description="ThemisDB ${THEMIS_EDITION} runtime image" \
    org.opencontainers.image.source="https://github.com/makr-code/ThemisDB" \
    org.opencontainers.image.vendor="ThemisDB Project" \
    org.opencontainers.image.version="1.4.0"

ENV DEBIAN_FRONTEND=noninteractive \
    LANG=C.UTF-8 \
    LC_ALL=C.UTF-8 \
    THEMIS_EDITION=${THEMIS_EDITION} \
    LD_LIBRARY_PATH=/opt/themis/lib \
    THEMIS_CONFIG_DIR=/etc/themis/config \
    THEMIS_DATA_DIR=/var/lib/themis/data \
    THEMIS_LOG_DIR=/var/log/themis \
    THEMIS_MODEL_DIR=/opt/themis/models

WORKDIR /opt/themis

COPY scripts/release/runtime-dependencies-ubuntu-24.04.txt /tmp/runtime-dependencies.txt

RUN --mount=type=cache,target=/var/cache/apt,sharing=locked \
    --mount=type=cache,target=/var/lib/apt,sharing=locked \
    apt-get update && \
    tr -d '\r' < /tmp/runtime-dependencies.txt | xargs -r apt-get install -y --no-install-recommends && \
    apt-get install -y --no-install-recommends \
        ca-certificates libssl3t64 zlib1g libstdc++6 libgomp1 libsodium23 libvulkan1 \
        libyaml-cpp0.8 libcurl4t64 liblz4-1 libzstd1 && \
    if [ "${ENABLE_MCP}" = "ON" ] && [ "$(echo "${THEMIS_EDITION}" | tr '[:lower:]' '[:upper:]')" != "MINIMAL" ]; then \
        apt-get install -y --no-install-recommends python3; \
    fi && \
    apt-get upgrade -y --no-install-recommends && \
    apt-get clean && rm -rf /var/lib/apt/lists/* && \
    mkdir -p /opt/themis/lib /etc/themis/config /var/log/themis /var/lib/themis/data /opt/themis/models

COPY --from=build /src/build/bin/themis_server /opt/themis/themis_server
COPY --from=build /src/build/lib/ /opt/themis/lib/
COPY --from=build /src/runtime-llm-libs/ /opt/themis/lib/
COPY --from=build /src/build/data/ /opt/themis/data/
COPY docker/config /etc/themis/config
COPY tools/themisdb-devdb-mcp/themisdb_devdb_mcp.py /opt/themis/bin/themisdb-devdb-mcp.py

RUN set -eux; \
    if [ "${ENABLE_MCP}" != "ON" ] || [ "$(echo "${THEMIS_EDITION}" | tr '[:lower:]' '[:upper:]')" = "MINIMAL" ]; then \
        rm /opt/themis/bin/themisdb-devdb-mcp.py; \
    fi; \
    chmod 755 /opt/themis /opt/themis/lib /var/log/themis /var/lib/themis /var/lib/themis/data; \
    if ! getent group themis >/dev/null; then groupadd -r themis; fi; \
    if ! getent passwd themis >/dev/null; then useradd -r -d /opt/themis -s /bin/false -g themis themis; fi; \
    chown -R themis:themis /opt/themis /etc/themis /var/lib/themis /var/log/themis; \
    mkdir -p /data/runtime /data/logs /data/db /data/provenance; \
    chown -R root:root /opt/themis; chown -R themis:themis /data; \
    ldconfig

USER themis
EXPOSE 8080 18765
ENTRYPOINT ["/opt/themis/themis_server"]
CMD ["--config=/etc/themis/config.yml", "--data-dir=/data"]
