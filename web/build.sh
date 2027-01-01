#!/bin/sh
# Builds the web page into web/dist. Needs Emscripten, and a moq5 checkout that has
# adapters/wasm_wt: ../moq5, or the one that MOQ5_SOURCE_DIR names.
set -eu
moq5=${MOQ5_SOURCE_DIR:-$(dirname "$0")/../../moq5}
moq5=$(cd "$moq5" && pwd)
cd "$(dirname "$0")/.."

emcmake cmake -S web -B build/web -DCMAKE_BUILD_TYPE=Release -DMOQ5_SOURCE_DIR="$moq5"
cmake --build build/web --target moqy --parallel

mkdir -p web/dist
cp web/index.html web/page.js build/web/moqy.js build/web/moqy.wasm web/dist/
cp LICENSE web/dist/LICENSE.txt
cp "$moq5/LICENSE.txt" web/dist/moq5-LICENSE.txt
