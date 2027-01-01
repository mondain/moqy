# moqy

`moqy` is a Linux terminal client that subscribes to MoQT media using draft 22.
It decodes video with FFmpeg and displays it as grayscale ASCII. Audio plays
through SDL's default output device. If no device opens, a five-line waveform
appears below the video. `--waveform` selects the waveform instead of speaker
playback.

## Preview

![Big Buck Bunny playing as terminal ASCII video with an audio waveform](assets/big-buck-bunny-terminal.gif)

Fifteen seconds of [Big Buck Bunny](https://download.blender.org/peach/bigbuckbunny_movies/BigBuckBunny_320x180.mp4.zip),
published with `moqxr` through a Red5 relay and played by moqy 0.1.0 in a
160x59 terminal with `--waveform`. The clip's contrast was raised for ASCII;
the [CLI guide](docs/cli-guide.md#4-try-a-public-video-with-moqxr) has the
commands. (c) copyright 2008, Blender Foundation /
www.bigbuckbunny.org. [Creative Commons Attribution 3.0](https://peach.blender.org/about/).

## Download

Each [release](https://github.com/mondain/moqy/releases) has a Linux x86_64
build made on Ubuntu 24.04. It uses the system's FFmpeg 6 and SDL2 libraries,
so it runs on Ubuntu 24.04 and distributions based on it; elsewhere, build from
source. Set `VERSION` to the release you want:

```sh
sudo apt install libavcodec60 libavutil58 libswscale7 libswresample4 libsdl2-2.0-0
VERSION=0.1.2
NAME="moqy-v$VERSION-linux-x86_64"
curl -fLO "https://github.com/mondain/moqy/releases/download/v$VERSION/$NAME.tar.gz"
curl -fLO "https://github.com/mondain/moqy/releases/download/v$VERSION/$NAME.tar.gz.sha256"
sha256sum -c "$NAME.tar.gz.sha256"
tar -xzf "$NAME.tar.gz"
"./$NAME/bin/moqy" --version
```

Keep `bin` and `lib` together: `moqy` loads the quicst library from `lib`.

## Quick start

moqy uses [quicst](https://github.com/mondain/quicst) for QUIC and
WebTransport. CMake builds it from crates.io (`quicst-capi` 0.6.1, pinned in
`quicst/`), so no quicst checkout is needed. Build from this checkout with a
`moq5` checkout that has the quicst adapter alongside `moqy`:

```sh
cmake -S . -B build \
  -DMOQ5_SOURCE_DIR="$PWD/../moq5"
cmake --build build -j
./build/moqy --help
```

Then, from an interactive terminal, subscribe to the exact namespace your
publisher uses:

```sh
./build/moqy moqt://moq-relay.red5.net:4433 demo/bbb
```

Press Ctrl-C to quit. The relay address is a tested example; `demo/bbb` only
produces media while a compatible publisher is publishing that namespace.
See the [CLI guide](docs/cli-guide.md) for dependency setup, a complete
publisher example, WebTransport, audio options, and troubleshooting.

## Web page

moqy also runs in a browser, at
[mondain.github.io/moqy](https://mondain.github.io/moqy/). `web/` has the page.
It is the same receiver (`moq5`) and the same ASCII renderer as WebAssembly; the
browser supplies WebTransport, the decoders and the sound. To build it, install
[Emscripten](https://emscripten.org) and use the same `moq5` branch as above,
which has the browser adapter:

```sh
MOQ5_SOURCE_DIR="$PWD/../moq5" ./web/build.sh
python3 -m http.server -d web/dist
```

Then open `http://localhost:8000`. `?url=...&namespace=...` fills in the form.

The relay must be an `https://` address that speaks draft 22 over WebTransport,
with a certificate that the browser trusts; a page cannot use `moqt://` or skip
verification. Which codecs play depends on the browser: H.264, AV1, AAC and Opus
play in Chrome 159 and Firefox 162 on Linux, while HEVC needs a browser and
machine that decode it. Of several qualities, the page plays the first that the
browser can decode. A public page may reach a
relay with a private address only if you allow it: the browser asks for access
to the local network, or has it in the page's site settings.

A push to `main` publishes the page with GitHub Pages
(`.github/workflows/pages.yml`).

## Build requirements

Requires CMake 3.20+, Rust 1.91 or newer (CMake builds quicst's C library with
`cargo`, downloading from crates.io on the first run), a moq5 checkout with
draft-22 service support and the quicst adapter, FFmpeg development libraries
(`libavcodec`, `libavutil`, `libswscale`, `libswresample`), SDL2 development
files, and pkg-config. `../moq5` is the default moq5 location. picoquic and
picotls are not needed. Run `ctest --test-dir build --output-on-failure` to
check the local decode and render tests after building.

The moq5 source must define `MOQ_VERSION_DRAFT_22`. The quicst adapter is not in
openmoq/moq5; for now, use the
[feat/quicst-backend](https://github.com/mondain/moq5/tree/feat/quicst-backend)
branch of the mondain/moq5 fork (see the CLI guide).

## CLI

```text
./build/moqy <moqt://host:port|https://host:port/path> <namespace> \
  [--waveform] [--insecure-skip-verify]
./build/moqy --help | --version
```

`moqt://` selects native QUIC; `https://` selects WebTransport and needs the
relay's WebTransport path. Namespace components are separated by `/` and must
match the publisher exactly. Certificate verification is enabled by default.
Use `--insecure-skip-verify` only for a local relay with a self-signed
certificate. Standard output must be an interactive terminal.

The current client subscribes to one namespace and uses its media catalog to
discover tracks. Supported clear codecs are H.264, HEVC, AV1, AAC, and Opus
when the local FFmpeg build supplies their decoders. It accepts raw/LOC
packets and single-`mdat` CMAF objects. Encrypted tracks and unsupported
codecs are skipped; multi-chunk CMAF objects may fail to decode. The publisher
must support draft 22 and provide a compatible catalog. The tested publisher
example uses `moqxr`.

## Releasing

The version is the one in `project(moqy VERSION ...)` in `CMakeLists.txt`, and
`moqy --version` prints it. To release, set it in a pull request, merge that,
then tag the merge commit on `main`:

```sh
git switch main && git pull
git tag -a v0.1.2 -m "moqy 0.1.2"
git push origin v0.1.2
```

The tag must be `v` plus that version. The Build workflow then builds, tests,
and packages it, and publishes the GitHub release.
