#!/usr/bin/env bash
# Installs the pinned LunarG Vulkan SDK on macOS or Linux (Docs/design/13-Testing.md section 13.8.2).
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$here/versions.env"
version="$VULKAN_SDK_VERSION"
root="$HOME/VulkanSDK/$version"

case "$(uname -s)" in
    Darwin)
        platform=mac
        archive="vulkansdk-macos-$version.zip"
        sdk="$root/macOS"
        loader=libvulkan.1.dylib
        checksum=(shasum -a 256)
        ;;
    Linux)
        platform=linux
        archive="vulkansdk-linux-x86_64-$version.tar.xz"
        sdk="$root/x86_64"
        loader=libvulkan.so
        checksum=(sha256sum)
        ;;
    *)
        echo "Unsupported system: $(uname -s)" >&2
        exit 1
        ;;
esac

download="$(mktemp -d)"
curl -fsSL --retry 3 -o "$download/$archive" "https://sdk.lunarg.com/sdk/download/$version/$platform/$archive"
(cd "$download" && grep " $archive\$" "$here/vulkan-sdk.sha256" | "${checksum[@]}" -c -)

if [[ $platform == mac ]]; then
    unzip -q "$download/$archive" -d "$download"
    "$download/vulkansdk-macOS-$version.app/Contents/MacOS/vulkansdk-macOS-$version" \
        --root "$root" --accept-licenses --default-answer --confirm-command install
else
    mkdir -p "$HOME/VulkanSDK"
    tar -xf "$download/$archive" -C "$HOME/VulkanSDK"
fi

# The loader's directory has moved between SDK versions, so it is searched for.
loader_path="$(find "$sdk/lib" -name "$loader" -print | head -n 1)"
if [[ -z $loader_path ]]; then
    echo "No $loader under $sdk/lib" >&2
    exit 1
fi
prefix_path="$sdk:$(dirname "$loader_path")"

if [[ -n ${GITHUB_ENV:-} ]]; then
    printf 'VULKAN_SDK=%s\nCMAKE_PREFIX_PATH=%s\n' "$sdk" "$prefix_path" >> "$GITHUB_ENV"
    echo "$sdk/bin" >> "$GITHUB_PATH"
else
    printf 'export VULKAN_SDK="%s"\nexport CMAKE_PREFIX_PATH="%s"\nexport PATH="%s/bin:$PATH"\n' "$sdk" "$prefix_path" "$sdk"
fi
