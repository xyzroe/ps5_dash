# SPDX-License-Identifier: GPL-3.0-or-later
# Build image for ps5-dash (based on leonida-enhanced-edition/build/Dockerfile).
# clang-18/lld-18 + PS5 Payload SDK (pinned tag + sha256), esbuild for the web front-end.
#   build/build.sh builds this image (tag = hash of this file) and runs `make` inside it.
# Before bumping: gh api repos/ps5-payload-dev/sdk/releases/latest
FROM ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates curl unzip make python3 git file gzip xxd \
      clang-18 lld-18 llvm-18 gcc libc6-dev binutils bsdextrautils \
 && rm -rf /var/lib/apt/lists/*

ARG SDK_TAG=v0.50
ARG SDK_SHA256=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
RUN curl -fsSL -o /tmp/sdk.zip "https://github.com/ps5-payload-dev/sdk/releases/download/${SDK_TAG}/ps5-payload-sdk.zip" \
 && echo "${SDK_SHA256}  /tmp/sdk.zip" | sha256sum -c - \
 && unzip -q /tmp/sdk.zip -d /opt && rm /tmp/sdk.zip \
 && test -x /opt/ps5-payload-sdk/bin/prospero-clang

ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk LLVM_CONFIG=/usr/bin/llvm-config-18
WORKDIR /src
