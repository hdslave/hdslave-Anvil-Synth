#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
    echo "Usage: $0 <sp16plugins checkout> <built SP-16 CLAP> <output ZIP>" >&2
    exit 2
fi

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
guide=$repo/docs/control-guides/sp16
version=$(awk '/^#ifdef ANVIL_SP16/ { sp16 = 1 } /^#else/ { sp16 = 0 }
               sp16 && /^#define ANVIL_VERSION/ { gsub(/"/, "", $3); print $3 }' "$repo/src/params.h")
test -n "$version"
if [ "$(basename -- "$3")" != "Anvil-$version-SP-16.zip" ]; then
    echo "Name the ZIP Anvil-$version-SP-16.zip" >&2
    exit 2
fi
if ! grep -Fq "Controls for **$version**" "$guide/README.md"; then
    echo "docs/control-guides/sp16/README.md is not the guide for $version" >&2
    exit 1
fi

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM
mkdir -p "$stage/docs/licenses"

cp "$2" "$stage/Anvil.clap"
# The player's guide, without its way back into the repository.
sed '/^\[Back to the project README\]/d' "$guide/README.md" > "$stage/docs/README.md"
cp "$guide"/*.webp "$stage/docs/"
# The notices for what this build holds: not the MPC page's font nor its preview, and no links to files left behind.
sed -E -e '/^Departure Mono/d' -e '/^The preview compositor/d' \
    -e 's/ \[Original screen study\]\(.*$//' -e 's/ \[Font\]\([^)]*\) ·//' -e 's/ · \[Glyph generator\]\([^)]*\)//' \
    "$repo/THIRD_PARTY.md" | cat -s > "$stage/docs/THIRD_PARTY.md"
if grep -Eq '\((assets|tools|src|docs)/' "$stage/docs/THIRD_PARTY.md"; then
    echo "THIRD_PARTY.md links to a file the ZIP does not have" >&2
    exit 1
fi
cp "$repo"/licenses/*.txt "$stage/docs/licenses/"
rm "$stage/docs/licenses/MIT-melodee-screen.txt" "$stage/docs/licenses/OFL-departure-mono.txt"
# DriftOS verifies the collection licence at this path when it makes a stick.
cp "$repo/LICENSE.txt" "$stage/docs/licenses/LICENSE-hdslave-plugin.txt"
cp "$repo/third_party/clap/LICENSE" "$stage/docs/licenses/MIT-CLAP.txt"

cat > "$stage/docs/INSTALL.txt" <<EOF
hdslave Anvil $version for the SP-16

1. Unzip this file on your computer.
2. On the USB stick you start DriftOS from, open the Plugins folder. If the
   stick has none, make it at the root of the stick.
3. Drag these two into the Plugins folder:
     Anvil.clap
     Anvil   (a folder: this file, the guide and the licenses are in it)
   If the computer asks, replace the older copies of these two.
4. Eject the stick before you pull it out.

In DriftOS, choose Track Type > Plugin > Select Plugin > hdslave Anvil, then
Open UI. README.md explains the controls.

Older releases kept the guide in PluginDocs/hdslave Anvil-docs on the
stick. You can delete that folder.
EOF

sh "$1/template/package.sh" "$stage/Anvil.clap" "$stage/docs" "$3"
