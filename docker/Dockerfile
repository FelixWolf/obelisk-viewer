# A Debian build environment for ./dist.sh (Linux and Windows packages).
# docker/dist.sh builds and runs it; see that script.
#
# DEBIAN picks the release (docker/dist.sh sets it per package):
# - trixie for Linux: GCC 14 is the oldest with what the viewer uses of C++23
#   (std::print), and its older glibc lets the AppImage run on more systems.
# - forky for Windows: trixie's MinGW-w64 12 headers lack what CEF's wrapper
#   uses (WINTRUST_SIGNATURE_SETTINGS); forky has 14.
ARG DEBIAN=trixie
FROM debian:${DEBIAN}

ARG DEBIAN_FRONTEND=noninteractive

# Toolchains and build tools. Everything else the viewer links is fetched
# and built by CPM (cmake/Dependencies.cmake).
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build pkg-config git ca-certificates curl \
        python3 file binutils glslang-tools \
    # Headers for SDL's backends (it loads the libraries at run time), as the
    # ones its Linux README lists.
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
        libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
        libwayland-dev wayland-protocols libdecor-0-dev \
        libdrm-dev libgbm-dev libgl1-mesa-dev libgles2-mesa-dev libegl1-mesa-dev \
        libasound2-dev libpulse-dev libpipewire-0.3-dev \
        libdbus-1-dev libibus-1.0-dev libudev-dev libusb-1.0-0-dev liburing-dev \
    # curl's and libdatachannel's TLS; keychain's Secret Service.
        libssl-dev libsecret-1-dev libglib2.0-dev \
    # What libcef.so links against: the media host's link needs them to
    # resolve libcef's own references (ldd libcef.so).
        libnss3 libnspr4 libatk1.0-0t64 libatk-bridge2.0-0t64 libatspi2.0-0t64 \
        libcups2t64 libxcomposite1 libxdamage1 libcairo2 libpango-1.0-0 \
    # .NET's own needs, and vpk's for the AppImage.
        libicu-dev squashfs-tools \
    && rm -rf /var/lib/apt/lists/*

# Windows packages only (WINDOWS=1, as docker/dist.sh sets it for forky):
# MinGW-w64 targeting UCRT (as Arch's and MSYS2's do; the viewer uses UCRT
# functions msvcrt lacks), under its own prefix (cmake/toolchains/mingw-w64.cmake).
ARG WINDOWS=0
RUN if [ "$WINDOWS" = 1 ]; then \
        apt-get update && apt-get install -y --no-install-recommends \
            g++-mingw-w64-ucrt64 gcc-mingw-w64-ucrt64 binutils-mingw-w64-x86-64-ucrt \
        && rm -rf /var/lib/apt/lists/*; \
    fi
ENV VIEWER_MINGW_TRIPLE=x86_64-w64-mingw32ucrt

# .NET and vpk, its version matching Velopack's library (cmake/Dependencies.cmake).
ARG VPK_VERSION=1.2.161
ENV DOTNET_ROOT=/opt/dotnet \
    DOTNET_CLI_TELEMETRY_OPTOUT=1 \
    DOTNET_NOLOGO=1 \
    DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1 \
    PATH=/opt/dotnet:/opt/dotnet-tools:$PATH
RUN curl -fsSL https://dot.net/v1/dotnet-install.sh -o /tmp/dotnet-install.sh \
 && bash /tmp/dotnet-install.sh --channel 8.0 --install-dir /opt/dotnet \
 && rm /tmp/dotnet-install.sh \
 && dotnet tool install --tool-path /opt/dotnet-tools vpk --version "$VPK_VERSION" \
 && chmod -R a+rX /opt/dotnet /opt/dotnet-tools

# The source is mounted from the host and owned by someone else.
RUN git config --system --add safe.directory '*'

WORKDIR /src
