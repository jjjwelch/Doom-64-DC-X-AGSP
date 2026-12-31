#!/bin/sh
# get_opus.sh -- Opus 1.5.2's source (the music's decoder) into build/, from its own repository
cd "$(dirname "$0")/../.." && mkdir -p build && curl -sSLf https://codeload.github.com/xiph/opus/tar.gz/refs/tags/v1.5.2 | tar xz -C build
