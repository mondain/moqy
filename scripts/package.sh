#!/usr/bin/env bash
# Package a finished build as <name>.tar.gz with a .sha256 beside it.
# usage: scripts/package.sh <build-dir> <moq5-dir> <name> <output-dir>
set -euo pipefail

if [[ $# -ne 4 ]]; then
    echo "usage: $0 <build-dir> <moq5-dir> <name> <output-dir>" >&2
    exit 2
fi
source_dir="$(cd "$(dirname "$0")/.." && pwd)"
build_dir="$1" moq5_dir="$2" name="$3" output_dir="$4"

work="$(mktemp -d)"
trap 'rm -rf "${work}"' EXIT
root="${work}/${name}"

cmake --install "${build_dir}" --prefix "${root}" --component moqy --strip
cp "${source_dir}/README.md" "${source_dir}/LICENSE" "${root}/"
mkdir -p "${root}/docs" "${root}/assets" "${root}/licenses/moq5"
cp "${source_dir}/docs/cli-guide.md" "${root}/docs/"
cp "${source_dir}"/assets/* "${root}/assets/"
cp "${moq5_dir}/LICENSE.txt" "${root}/licenses/moq5/"

# License files of the Rust crates compiled into libquicst.
cargo metadata --format-version 1 --locked \
    --filter-platform "$(rustc -vV | sed -n 's/^host: //p')" \
    --manifest-path "${source_dir}/quicst/Cargo.toml" > "${work}/metadata.json"
jq -r '.packages[] | select(.source != null)
       | [.name + "-" + .version, .license // "see crate", .manifest_path] | @tsv' \
    "${work}/metadata.json" > "${work}/crates.tsv"
while IFS=$'\t' read -r crate license manifest; do
    printf '%s: %s\n' "${crate}" "${license}" >> "${root}/licenses/rust-crates.txt"
    find "$(dirname "${manifest}")" -maxdepth 1 -type f \
        \( -iname 'LICEN[SC]E*' -o -iname 'COPYING*' -o -iname 'NOTICE*' \) -print0 |
        while IFS= read -r -d '' file; do
            install -D -m 0644 "${file}" "${root}/licenses/${crate}/$(basename "${file}")"
        done
done < "${work}/crates.tsv"

mkdir -p "${output_dir}"
tar -C "${work}" --owner=0 --group=0 --numeric-owner -czf "${output_dir}/${name}.tar.gz" "${name}"
cd "${output_dir}"
sha256sum "${name}.tar.gz" > "${name}.tar.gz.sha256"
echo "${output_dir}/${name}.tar.gz"
