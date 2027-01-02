# The Linux CI image (Docs/design/13-Testing.md section 13.8.1). Golden images are bound to its tag.
FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential gcc-13 g++-13 clang-18 clang-format-18 clang-tidy-18 lld-18 libclang-rt-18-dev llvm-18 \
        ninja-build python3 python3-pip git curl ca-certificates xz-utils pkg-config \
        libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
        libwayland-dev libxkbcommon-dev wayland-protocols extra-cmake-modules \
        libdbus-1-dev libasound2-dev libpulse-dev \
        mesa-vulkan-drivers vulkan-tools xvfb xauth \
    && rm -rf /var/lib/apt/lists/* \
    && ln -s /usr/bin/llvm-symbolizer-18 /usr/local/bin/llvm-symbolizer \
    && dpkg-query -W -f='${Version}\n' mesa-vulkan-drivers > /etc/engine-mesa-version

COPY versions.env vulkan-sdk.sha256 /tmp/ci/
RUN . /tmp/ci/versions.env \
    && pip install --no-cache-dir --break-system-packages "cmake==$CMAKE_VERSION" \
    && cd /tmp/ci \
    && archive="vulkansdk-linux-x86_64-$VULKAN_SDK_VERSION.tar.xz" \
    && curl -fsSLO "https://sdk.lunarg.com/sdk/download/$VULKAN_SDK_VERSION/linux/$archive" \
    && grep " $archive\$" vulkan-sdk.sha256 | sha256sum -c - \
    && mkdir /opt/vulkansdk \
    && tar -xf "$archive" -C /opt/vulkansdk --strip-components=1 \
    && rm "$archive"

# What the SDK's setup-env.sh exports. The loader is not in $VULKAN_SDK/lib, so CMake needs its directory too.
ENV VULKAN_SDK=/opt/vulkansdk/x86_64
ENV PATH=$VULKAN_SDK/bin:$PATH \
    CMAKE_PREFIX_PATH=$VULKAN_SDK:$VULKAN_SDK/lib/VulkanLoader \
    LD_LIBRARY_PATH=$VULKAN_SDK/lib/VulkanLoader/lib \
    PKG_CONFIG_PATH=$VULKAN_SDK/lib/VulkanLoader/lib/pkgconfig \
    VK_ADD_LAYER_PATH=$VULKAN_SDK/share/vulkan/explicit_layer.d

# Fail here, with a clear message, rather than in every job that uses the image.
RUN test -f "$VULKAN_SDK/lib/VulkanLoader/lib/libvulkan.so" \
    && test -f "$VULKAN_SDK/include/vulkan/vulkan.hpp" \
    && dxc --version \
    && vulkaninfo --summary
