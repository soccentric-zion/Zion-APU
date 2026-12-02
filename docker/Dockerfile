# Reproducible build/test environment for Zion-APU (x86_64 host + aarch64 cross).
# Base image and FlatBuffers are pinned by tag; bump them deliberately.
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git ca-certificates \
        g++-aarch64-linux-gnu \
        clang-format clang-tidy cppcheck gcovr lcov \
        libgtest-dev python3 curl file \
    && apt-get clean

# FlatBuffers is built from a pinned tag so flatc and the runtime headers always match.
ARG FLATBUFFERS_TAG=v24.3.25
RUN git clone --depth 1 --branch ${FLATBUFFERS_TAG} https://github.com/google/flatbuffers.git /opt/flatbuffers-src \
    && cmake -S /opt/flatbuffers-src -B /opt/flatbuffers-src/build -G Ninja -DFLATBUFFERS_BUILD_TESTS=OFF \
         -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
    && cmake --build /opt/flatbuffers-src/build \
    && cmake --install /opt/flatbuffers-src/build

WORKDIR /workspace
