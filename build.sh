#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

BREW="$(brew --prefix)"
SSL_PREFIX="$(brew --prefix openssl@3)"

if [ ! -d chiaki-ng-src ]; then
  git clone --depth 1 --branch v1.10.1 --recurse-submodules https://github.com/streetpea/chiaki-ng.git chiaki-ng-src
fi

if [ ! -d .venv ]; then
  python3 -m venv .venv
  .venv/bin/pip install --quiet protobuf
fi

if [ ! -f chiaki-build/lib/libchiaki.a ]; then
  PATH="$ROOT/.venv/bin:$PATH" cmake -S chiaki-ng-src -B chiaki-build -G Ninja \
    -DCHIAKI_ENABLE_GUI=OFF \
    -DCHIAKI_ENABLE_CLI=OFF \
    -DCHIAKI_ENABLE_TESTS=OFF \
    -DCHIAKI_ENABLE_STEAMDECK_NATIVE=OFF \
    -DOPENSSL_ROOT_DIR="$SSL_PREFIX"
  cmake --build chiaki-build --target chiaki-lib
fi

clang -O2 -Wall -Wextra \
  -Ichiaki-ng-src/lib/include \
  -Ichiaki-build/lib/include \
  -Ichiaki-ng-src/third-party/jerasure/include \
  vpad/gt7_vpad.c \
  $(find chiaki-build -name "*.a" | sort) \
  -L"$SSL_PREFIX/lib" -lssl -lcrypto \
  -L"$BREW/lib" -lopus -lminiupnpc -ljson-c -levent -lnghttp2 -lidn2 \
  -lz -lpthread \
  -framework CoreFoundation -framework CoreServices \
  -framework SystemConfiguration -framework Security \
  -o vpad/gt7_vpad

echo "Built: $ROOT/vpad/gt7_vpad"
