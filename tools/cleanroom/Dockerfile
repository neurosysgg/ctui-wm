# tools/cleanroom: a fresh Arch, with only what README.md tells a stranger
# to install. The build's libraries, then what the suites call (dbus-daemon
# and the python fakes, git, zsh for the launcher's completion, libvirt's
# test driver, a font). ctui-term needs libghostty-vt as well, built with
# Zig outside (docs/term.md), so it is left out here.
FROM archlinux:latest
RUN pacman -Syu --noconfirm --needed \
      base-devel git \
      wayland wayland-protocols freetype2 fontconfig harfbuzz libxkbcommon \
      pam pipewire libsndfile libvirt libxml2 libarchive mbedtls zlib nss \
      sqlite libpng libjpeg-turbo libwebp giflib librsvg fuse3 \
      vulkan-icd-loader vulkan-headers shaderc tinyxxd \
      dbus python python-dbus python-gobject zsh ttf-dejavu \
 && pacman -Scc --noconfirm
RUN useradd -m stranger
USER stranger
WORKDIR /home/stranger
