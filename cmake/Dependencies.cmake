# Every third-party dependency, pinned. Keep all CPMAddPackage calls here so
# versions can be audited and bumped in one place.

# --- SDL3 ------------------------------------------------------------------
CPMAddPackage(
  NAME SDL3
  GITHUB_REPOSITORY libsdl-org/SDL
  # The development branch (3.5), pinned, for its GPU OpenXR support
  # (SDL_openxr.h), which no release has yet; back to a release (3.6) when
  # one does.
  GIT_TAG fda4ece2775c80faf42e548c1631b4dd91b74469
  OPTIONS
    "SDL_SHARED OFF"
    "SDL_STATIC ON"
    "SDL_TEST_LIBRARY OFF"
    "SDL_EXAMPLES OFF"
    "SDL_TESTS OFF"
    "SDL_INSTALL OFF"
)

# --- Dear ImGui (docking branch) -----------------------------------------
# ImGui ships no CMake build, so we download it and define the target ourselves.
CPMAddPackage(
  NAME imgui
  GITHUB_REPOSITORY ocornut/imgui
  GIT_TAG v1.93.0-docking
  DOWNLOAD_ONLY YES
)
if(imgui_ADDED)
  add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
  )
  target_include_directories(imgui SYSTEM PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${imgui_SOURCE_DIR}/misc/cpp
  )
  target_link_libraries(imgui PUBLIC SDL3::SDL3)
  target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
endif()

# --- OpenJPEG: the viewer's JPEG 2000 decoder (behind viewer::image::J2kDecoder)
CPMAddPackage(
  NAME openjpeg
  GITHUB_REPOSITORY uclouvain/openjpeg
  GIT_TAG v2.5.4
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "BUILD_STATIC_LIBS ON"
    "BUILD_CODEC OFF"
    "BUILD_TESTING OFF"
    "BUILD_DOC OFF"
)
if(openjpeg_ADDED)
  # OpenJPEG's in-tree target does not export its include dirs.
  add_library(openjpeg_iface INTERFACE)
  target_link_libraries(openjpeg_iface INTERFACE openjp2)
  target_include_directories(openjpeg_iface SYSTEM INTERFACE
    ${openjpeg_SOURCE_DIR}/src/lib/openjp2
    ${openjpeg_BINARY_DIR}/src/lib/openjp2
  )
  add_library(OpenJPEG::openjp2 ALIAS openjpeg_iface)
endif()

# --- zstd: supercompression for the KTX2 texture cache ----------------------
CPMAddPackage(
  NAME zstd
  GITHUB_REPOSITORY facebook/zstd
  GIT_TAG v1.5.7
  SOURCE_SUBDIR build/cmake
  OPTIONS
    "ZSTD_BUILD_PROGRAMS OFF"
    "ZSTD_BUILD_SHARED OFF"
    "ZSTD_BUILD_STATIC ON"
    "ZSTD_BUILD_TESTS OFF"
    "ZSTD_LEGACY_SUPPORT OFF"
)
if(zstd_ADDED)
  add_library(zstd_iface INTERFACE)
  target_link_libraries(zstd_iface INTERFACE libzstd_static)
  target_include_directories(zstd_iface SYSTEM INTERFACE ${zstd_SOURCE_DIR}/lib)
  add_library(zstd::zstd ALIAS zstd_iface)
endif()

# --- doctest: unit tests ----------------------------------------------------
if(VIEWER_BUILD_TESTS)
  CPMAddPackage(
    NAME doctest
    GITHUB_REPOSITORY doctest/doctest
    GIT_TAG v2.5.3
    OPTIONS "DOCTEST_WITH_TESTS OFF" "DOCTEST_NO_INSTALL ON"
  )
endif()

# --- tinyxml2: LLSD+XML parsing and writing ---------------------------------
CPMAddPackage(
  NAME tinyxml2
  GITHUB_REPOSITORY leethomason/tinyxml2
  GIT_TAG 11.0.0
  OPTIONS
    "tinyxml2_BUILD_TESTING OFF"
    "BUILD_SHARED_LIBS OFF"
)

# --- libcurl: the first HttpClient backend (behind viewer::net::HttpClient) --
# HTTP(S) only. TLS comes from the platform: Schannel on Windows, OpenSSL elsewhere.
if(WIN32)
  set(VIEWER_CURL_TLS "CURL_USE_SCHANNEL ON")
else()
  set(VIEWER_CURL_TLS "CURL_USE_OPENSSL ON")
endif()
CPMAddPackage(
  NAME curl
  GITHUB_REPOSITORY curl/curl
  GIT_TAG curl-8_23_0
  OPTIONS
    "BUILD_CURL_EXE OFF"
    "BUILD_SHARED_LIBS OFF"
    "BUILD_STATIC_LIBS ON"
    "BUILD_TESTING OFF"
    "BUILD_EXAMPLES OFF"
    "BUILD_LIBCURL_DOCS OFF"
    "BUILD_MISC_DOCS OFF"
    "ENABLE_CURL_MANUAL OFF"
    "CURL_DISABLE_INSTALL ON"
    "CURL_DISABLE_DICT ON"
    "CURL_DISABLE_FILE ON"
    "CURL_DISABLE_FTP ON"
    "CURL_DISABLE_GOPHER ON"
    "CURL_DISABLE_IMAP ON"
    "CURL_DISABLE_IPFS ON"
    "CURL_DISABLE_LDAP ON"
    "CURL_DISABLE_MQTT ON"
    "CURL_DISABLE_POP3 ON"
    "CURL_DISABLE_RTSP ON"
    "CURL_DISABLE_SMTP ON"
    "CURL_DISABLE_TELNET ON"
    "CURL_DISABLE_TFTP ON"
    "CURL_DISABLE_WEBSOCKETS ON"
    "CURL_USE_LIBPSL OFF"
    "CURL_USE_LIBSSH2 OFF"
    "CURL_USE_LIBSSH OFF"
    "USE_LIBIDN2 OFF"
    "USE_NGHTTP2 OFF"
    "CURL_BROTLI OFF"
    "CURL_ZSTD OFF"
    "CURL_ZLIB OFF"
    "${VIEWER_CURL_TLS}"
)

# --- GLM: vector/matrix math (header-only) -----------------------------------
CPMAddPackage(
  NAME glm
  GITHUB_REPOSITORY g-truc/glm
  GIT_TAG 1.0.3
  DOWNLOAD_ONLY YES
)
if(glm_ADDED)
  add_library(viewer_glm INTERFACE)
  target_include_directories(viewer_glm SYSTEM INTERFACE ${glm_SOURCE_DIR})
  # Right-handed, depth 0..1 (SDL GPU's convention on every backend).
  target_compile_definitions(viewer_glm INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)
  add_library(glm::glm ALIAS viewer_glm)
endif()

# --- glslang: compiles our GLSL shaders to SPIR-V at build time ---------------
# Uses an installed glslangValidator / glslang when there is one; otherwise
# builds glslang's command-line compiler from source.
option(VIEWER_BUNDLED_GLSLANG "Always build glslang instead of using an installed one" OFF)
if(NOT VIEWER_BUNDLED_GLSLANG)
  find_program(VIEWER_GLSLANG_EXECUTABLE NAMES glslangValidator glslang)
endif()
if(VIEWER_BUNDLED_GLSLANG OR NOT VIEWER_GLSLANG_EXECUTABLE)
  CPMAddPackage(
    NAME glslang
    GITHUB_REPOSITORY KhronosGroup/glslang
    GIT_TAG 16.6.0
    OPTIONS
      "ENABLE_OPT OFF"
      "ENABLE_HLSL OFF"
      "ENABLE_SPVREMAPPER OFF"
      "ENABLE_GLSLANG_BINARIES ON"
      "GLSLANG_TESTS OFF"
      "GLSLANG_ENABLE_INSTALL OFF"
      "BUILD_EXTERNAL OFF"
      "BUILD_SHARED_LIBS OFF"
  )
  set(VIEWER_GLSLANG_EXECUTABLE $<TARGET_FILE:glslang-standalone>)
  set(VIEWER_GLSLANG_DEPENDS glslang-standalone)
endif()
message(STATUS "Shader compiler: ${VIEWER_GLSLANG_EXECUTABLE}")

# --- zlib: inflating mesh assets (zlib-compressed LLSD) ----------------------
CPMAddPackage(
  NAME zlib
  GITHUB_REPOSITORY madler/zlib
  GIT_TAG v1.3.2
  DOWNLOAD_ONLY YES
)
if(zlib_ADDED)
  # Built from its sources directly, so its CMake options don't matter.
  add_library(viewer_zlib STATIC
    ${zlib_SOURCE_DIR}/adler32.c ${zlib_SOURCE_DIR}/compress.c ${zlib_SOURCE_DIR}/crc32.c
    ${zlib_SOURCE_DIR}/deflate.c ${zlib_SOURCE_DIR}/infback.c ${zlib_SOURCE_DIR}/inffast.c
    ${zlib_SOURCE_DIR}/inflate.c ${zlib_SOURCE_DIR}/inftrees.c ${zlib_SOURCE_DIR}/trees.c
    ${zlib_SOURCE_DIR}/uncompr.c ${zlib_SOURCE_DIR}/zutil.c
  )
  target_include_directories(viewer_zlib SYSTEM PUBLIC ${zlib_SOURCE_DIR})
  set_target_properties(viewer_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(viewer::zlib ALIAS viewer_zlib)
endif()

# --- stb_truetype: font loading and glyph rasterizing (viewer::text) ---------
CPMAddPackage(
  NAME stb
  GITHUB_REPOSITORY nothings/stb
  GIT_TAG 9600522de53973336fa033a289858a4354cbb04c
  DOWNLOAD_ONLY YES
)
if(stb_ADDED)
  add_library(viewer_stb INTERFACE)
  target_include_directories(viewer_stb SYSTEM INTERFACE ${stb_SOURCE_DIR})
  add_library(viewer::stb ALIAS viewer_stb)
endif()

# --- tinygltf: glTF models (VR controllers' models: viewer app) ---------------
# Header-only; its bundled json.hpp (nlohmann) parses. Images are decoded by
# the viewer's own stb (TINYGLTF_NO_STB_IMAGE and an image loader).
CPMAddPackage(
  NAME tinygltf
  GITHUB_REPOSITORY syoyo/tinygltf
  GIT_TAG v2.9.7
  DOWNLOAD_ONLY YES
)
if(tinygltf_ADDED)
  add_library(viewer_tinygltf INTERFACE)
  target_include_directories(viewer_tinygltf SYSTEM INTERFACE ${tinygltf_SOURCE_DIR})
  add_library(viewer::tinygltf ALIAS viewer_tinygltf)
endif()

# --- SMAA: the antialiasing shaders and their lookup textures (viewer::render) -
# SMAA.hlsl is compiled as GLSL (SMAA_GLSL_4); Textures/AreaTex.h and
# SearchTex.h are the precomputed area and search textures.
CPMAddPackage(
  NAME smaa
  GITHUB_REPOSITORY iryoku/smaa
  GIT_TAG 71c806a838bdd7d517df19192a20f0c61b3ca29d
  DOWNLOAD_ONLY YES
)

# --- libogg and libvorbis: decoding sounds (viewer::audio) -------------------
# The reference decoder: Second Life's oldest sounds use Vorbis features
# (floor 0) lighter decoders leave out.
CPMAddPackage(
  NAME ogg
  GITHUB_REPOSITORY xiph/ogg
  GIT_TAG v1.3.5
  OPTIONS
    # Asks for an old CMake that current ones refuse otherwise.
    "CMAKE_POLICY_VERSION_MINIMUM 3.5"
    "BUILD_SHARED_LIBS OFF"
    "INSTALL_DOCS OFF"
    "BUILD_TESTING OFF"
)
CPMAddPackage(
  NAME vorbis
  GITHUB_REPOSITORY xiph/vorbis
  GIT_TAG v1.3.7
  OPTIONS
    "CMAKE_POLICY_VERSION_MINIMUM 3.5"
    "BUILD_SHARED_LIBS OFF"
    "BUILD_TESTING OFF"
)

# --- miniaudio: sound output, mixing and 3D positioning (viewer::audio) -----
# One header, compiled once in src/audio/MiniaudioImpl.c; its own decoders
# aren't used (Ogg Vorbis goes through stb_vorbis).
CPMAddPackage(
  NAME miniaudio
  GITHUB_REPOSITORY mackron/miniaudio
  GIT_TAG 0.11.22
  DOWNLOAD_ONLY YES
)
if(miniaudio_ADDED)
  add_library(viewer_miniaudio INTERFACE)
  target_include_directories(viewer_miniaudio SYSTEM INTERFACE ${miniaudio_SOURCE_DIR})
  add_library(viewer::miniaudio ALIAS viewer_miniaudio)
endif()

# --- Opus: voice's codec (viewer::voice) --------------------------------------
CPMAddPackage(
  NAME opus
  GITHUB_REPOSITORY xiph/opus
  GIT_TAG v1.6.1
  EXCLUDE_FROM_ALL YES
  SYSTEM YES
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "OPUS_BUILD_SHARED_LIBRARY OFF"
    "OPUS_BUILD_TESTING OFF"
    "OPUS_BUILD_PROGRAMS OFF"
    "OPUS_INSTALL_PKG_CONFIG_MODULE OFF"
    "OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF"
)

# --- SpeexDSP: the microphone's echo, noise and level (viewer::voice) ---------
# Its build is autotools; the few sources wanted are built directly.
CPMAddPackage(
  NAME speexdsp
  GITHUB_REPOSITORY xiph/speexdsp
  GIT_TAG SpeexDSP-1.2.1
  DOWNLOAD_ONLY YES
)
if(speexdsp_ADDED)
  set(speexdsp_generated ${CMAKE_BINARY_DIR}/speexdsp/include)
  # What its configure would write from speexdsp_config_types.h.in.
  file(WRITE ${speexdsp_generated}/speex/speexdsp_config_types.h.tmp
"#include <stdint.h>
typedef int16_t spx_int16_t;
typedef uint16_t spx_uint16_t;
typedef int32_t spx_int32_t;
typedef uint32_t spx_uint32_t;
")
  file(COPY_FILE ${speexdsp_generated}/speex/speexdsp_config_types.h.tmp
       ${speexdsp_generated}/speex/speexdsp_config_types.h ONLY_IF_DIFFERENT)
  add_library(viewer_speexdsp STATIC
    ${speexdsp_SOURCE_DIR}/libspeexdsp/mdf.c
    ${speexdsp_SOURCE_DIR}/libspeexdsp/preprocess.c
    ${speexdsp_SOURCE_DIR}/libspeexdsp/filterbank.c
    ${speexdsp_SOURCE_DIR}/libspeexdsp/fftwrap.c
    ${speexdsp_SOURCE_DIR}/libspeexdsp/smallft.c
  )
  target_include_directories(viewer_speexdsp SYSTEM PUBLIC
    ${speexdsp_SOURCE_DIR}/include ${speexdsp_generated}/speex)
  target_compile_definitions(viewer_speexdsp PRIVATE FLOATING_POINT USE_SMALLFT EXPORT=)
  set_target_properties(viewer_speexdsp PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(viewer::speexdsp ALIAS viewer_speexdsp)
endif()

# --- Mbed TLS (Windows): DTLS for voice --------------------------------------
# Elsewhere it's OpenSSL, as curl's. Schannel (curl's on Windows) can't do
# what WebRTC needs (DTLS-SRTP).
if(WIN32)
  file(WRITE ${CMAKE_BINARY_DIR}/mbedtls/viewer_mbedtls_config.h.tmp
"#define MBEDTLS_SSL_DTLS_SRTP
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_PTHREAD
")
  file(COPY_FILE ${CMAKE_BINARY_DIR}/mbedtls/viewer_mbedtls_config.h.tmp
       ${CMAKE_BINARY_DIR}/mbedtls/viewer_mbedtls_config.h ONLY_IF_DIFFERENT)
  CPMAddPackage(
    NAME mbedtls
    GITHUB_REPOSITORY Mbed-TLS/mbedtls
    GIT_TAG v3.6.8
    EXCLUDE_FROM_ALL YES
    SYSTEM YES
    OPTIONS
      "ENABLE_PROGRAMS OFF"
      "ENABLE_TESTING OFF"
      "USE_SHARED_MBEDTLS_LIBRARY OFF"
      "USE_STATIC_MBEDTLS_LIBRARY ON"
      "MBEDTLS_FATAL_WARNINGS OFF"
      "DISABLE_PACKAGE_CONFIG_AND_INSTALL ON"
      "MBEDTLS_USER_CONFIG_FILE ${CMAKE_BINARY_DIR}/mbedtls/viewer_mbedtls_config.h"
  )
  # What libdatachannel and libsrtp look for (imported, so their install
  # rules don't want it exported).
  if(mbedtls_ADDED)
    add_library(MbedTLS::MbedTLS INTERFACE IMPORTED GLOBAL)
    target_link_libraries(MbedTLS::MbedTLS INTERFACE mbedtls mbedx509 mbedcrypto)
    file(WRITE ${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/mbedtls-config.cmake
"set(MBEDTLS_INCLUDE_DIRS \"${mbedtls_SOURCE_DIR}/include\")
set(MBEDTLS_LIBRARIES MbedTLS::MbedTLS)
")
  endif()
  set(VIEWER_RTC_TLS "USE_MBEDTLS ON")
else()
  set(VIEWER_RTC_TLS "USE_MBEDTLS OFF")
endif()

# --- libdatachannel: WebRTC's transport (behind viewer::voice::Peer) ---------
# ICE, DTLS, SRTP and data channels; the audio itself is ours (Opus, above).
CPMAddPackage(
  NAME libdatachannel
  GITHUB_REPOSITORY paullouisageneau/libdatachannel
  GIT_TAG v0.24.8
  # Not its JSON library (only its WebSocket examples' and tests').
  GIT_SUBMODULES "deps/plog;deps/usrsctp;deps/libjuice;deps/libsrtp"
  EXCLUDE_FROM_ALL YES
  SYSTEM YES
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "BUILD_SHARED_DEPS_LIBS OFF"
    # libSRTP's, whose warnings are errors (MinGW has some).
    "ENABLE_WARNINGS_AS_ERRORS OFF"
    "NO_WEBSOCKET ON"
    "NO_EXAMPLES ON"
    "NO_TESTS ON"
    "${VIEWER_RTC_TLS}"
)

# --- keychain: the system credential store (saved logins) -------------------
# Secret Service through libsecret on Linux (GNOME Keyring, KWallet), the
# Keychain on macOS, the Credential Manager on Windows.
CPMAddPackage(
  NAME keychain
  GITHUB_REPOSITORY hrantzsch/keychain
  GIT_TAG v1.3.1
  OPTIONS "BUILD_TESTS OFF"
)

# --- FreeType: RmlUi's font engine rasterizes with it -----------------------
CPMAddPackage(
  NAME freetype
  GITHUB_REPOSITORY freetype/freetype
  GIT_TAG VER-2-13-3
  OPTIONS
    "FT_DISABLE_ZLIB ON"
    "FT_DISABLE_BZIP2 ON"
    "FT_DISABLE_PNG ON"
    "FT_DISABLE_HARFBUZZ ON"
    "FT_DISABLE_BROTLI ON"
    "BUILD_SHARED_LIBS OFF"
    "SKIP_INSTALL_ALL ON"
)

# --- HarfBuzz: text shaping (emoji sequences, ligatures, scripts that join) --
# Built from its single-file amalgamation, with FreeType (the interface's
# font engine shapes FreeType faces; world text shapes from font data).
CPMAddPackage(
  NAME harfbuzz
  GITHUB_REPOSITORY harfbuzz/harfbuzz
  GIT_TAG 15.1.0
  DOWNLOAD_ONLY YES
)
if(harfbuzz_ADDED)
  add_library(viewer_harfbuzz STATIC ${harfbuzz_SOURCE_DIR}/src/harfbuzz.cc)
  target_include_directories(viewer_harfbuzz SYSTEM PUBLIC ${harfbuzz_SOURCE_DIR}/src)
  target_compile_definitions(viewer_harfbuzz PRIVATE HAVE_FREETYPE=1)
  target_link_libraries(viewer_harfbuzz PUBLIC freetype)
  set_target_properties(viewer_harfbuzz PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(viewer::harfbuzz ALIAS viewer_harfbuzz)
endif()

# --- LunaSVG: RmlUi's SVG plugin draws <svg> images with it (icons) ---------
# 3.x: RmlUi 6.3's SVG plugin uses its 3.x API. Its rasterizer (plutovg) is
# bundled, and both mark their static builds for their users themselves.
CPMAddPackage(
  NAME lunasvg
  GITHUB_REPOSITORY sammycage/lunasvg
  GIT_TAG v3.5.0
  SYSTEM YES
  OPTIONS "BUILD_SHARED_LIBS OFF" "LUNASVG_BUILD_EXAMPLES OFF"
)
if(TARGET lunasvg AND NOT TARGET lunasvg::lunasvg)
  add_library(lunasvg::lunasvg ALIAS lunasvg)
endif()

# --- RmlUi: the viewer's own interface (HTML/CSS-like documents) -------------
# Its font engine takes FreeType as the target above (not an installed one).
if(TARGET freetype AND NOT TARGET Freetype::Freetype)
  add_library(Freetype::Freetype ALIAS freetype)
endif()
CPMAddPackage(
  NAME RmlUi
  GITHUB_REPOSITORY mikke89/RmlUi
  GIT_TAG 6.3
  SYSTEM YES # its headers aren't held to our warnings
  OPTIONS
    "BUILD_SHARED_LIBS OFF"
    "RMLUI_FONT_ENGINE freetype"
    "RMLUI_SAMPLES OFF"
    "RMLUI_PRECOMPILED_HEADERS OFF"
    # Its bundled hash map (robin_hood.h) lacks <cstdint> for current GCC.
    "RMLUI_THIRDPARTY_CONTAINERS OFF"
    "CMAKE_DISABLE_FIND_PACKAGE_Freetype ON"
    # SVG images, with the LunaSVG above (not an installed one).
    "RMLUI_SVG_PLUGIN ON"
    "CMAKE_DISABLE_FIND_PACKAGE_lunasvg ON"
)

# --- OpenXR loader (Windows): what SDL opens for VR --------------------------
# SDL loads openxr_loader.dll at run time (no linking). Linux has it from the
# system's OpenXR package; Windows has none (VR runtimes don't install one),
# so the Khronos loader ships beside the viewer. Prebuilt (MSVC, but only
# loaded through its C interface; it needs only system DLLs).
if(WIN32)
  if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    message(FATAL_ERROR "OpenXR loader: only x64 Windows set up")
  endif()
  CPMAddPackage(
    NAME openxr_loader
    URL https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/download/release-1.1.65/openxr_loader_windows-1.1.65.zip
    URL_HASH SHA256=859d7de35b7a968112db770b09ed8bddeed3cb16fd8ae070643a857676bea6fd
    DOWNLOAD_ONLY YES
  )
  set(VIEWER_OPENXR_LOADER_DLL "${openxr_loader_SOURCE_DIR}/x64/bin/openxr_loader.dll"
      CACHE INTERNAL "")
endif()

# --- Velopack: installer and updater hooks (./dist.sh) -----------------------
# Off for everyday builds; ./dist.sh turns it on. Its prebuilt C library:
# a DLL on Windows (MSVC-built, but C-only, so MinGW links it; it needs only
# system DLLs), a static library on Linux.
option(VIEWER_VELOPACK "Link Velopack's app hooks (packaged builds; ./dist.sh)" OFF)
if(VIEWER_VELOPACK)
  set(VIEWER_VELOPACK_VERSION 1.2.161)
  CPMAddPackage(
    NAME velopack
    URL https://github.com/velopack/velopack/releases/download/${VIEWER_VELOPACK_VERSION}/velopack_libc_${VIEWER_VELOPACK_VERSION}.zip
    URL_HASH SHA256=31de8f2cf05a47bd5328a9f98b0c41aec1582156f6075f1058b26941f7f17c20
    DOWNLOAD_ONLY YES
  )
  if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    add_library(velopack SHARED IMPORTED GLOBAL)
    set_target_properties(velopack PROPERTIES
      IMPORTED_LOCATION "${velopack_SOURCE_DIR}/lib/velopack_libc_win_x64_msvc.dll"
      IMPORTED_IMPLIB "${velopack_SOURCE_DIR}/lib/velopack_libc_win_x64_msvc.dll.lib")
    # The name its import library links against (and so what has to be
    # beside the viewer), not the file's in the zip.
    set(VIEWER_VELOPACK_DLL_NAME velopack_libc.dll CACHE INTERNAL "")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    add_library(velopack STATIC IMPORTED GLOBAL)
    set_target_properties(velopack PROPERTIES
      IMPORTED_LOCATION "${velopack_SOURCE_DIR}/lib-static/velopack_libc_linux_x64_gnu.a")
    find_package(Threads REQUIRED)
    target_link_libraries(velopack INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m)
  else()
    message(FATAL_ERROR "VIEWER_VELOPACK: no Velopack library for ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR} here")
  endif()
  target_include_directories(velopack INTERFACE "${velopack_SOURCE_DIR}/include")
  # The zip has no license; it is the repository's (MIT), at the same tag.
  set(velopack_license "${CMAKE_BINARY_DIR}/velopack-LICENSE")
  file(DOWNLOAD
    https://raw.githubusercontent.com/velopack/velopack/${VIEWER_VELOPACK_VERSION}/LICENSE
    "${velopack_license}"
    EXPECTED_HASH SHA256=91845db83551c877ebbb1118e0fb92e4e527290d23b995c55dcd438b3293943f)
endif()

# --- CEF (Chromium Embedded Framework): media on prims ----------------------
# Only the media host (src/media/host) links it; the viewer talks to that
# program (src/media), so CEF can be replaced without touching the viewer.
# The "minimal" binary distribution, pinned with its hash: libcef, its
# resources, and the source of its C++ wrapper (built here, as CEF says).
# x64 Linux and Windows (MinGW: CEF's C interface is a plain DLL, and its
# wrapper builds from source).
set(VIEWER_CEF_VERSION "158.0.6+g23f1736+chromium-158.0.8127.89")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(viewer_cef_platform linux64)
  set(viewer_cef_hash c0bac72cf0bc15e49940d5e59768c6c83f5a0b883e7ae01b025bf3bb6963db07)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND WIN32)
  set(viewer_cef_platform windows64)
  set(viewer_cef_hash 1da0b9fe0e915bd41448939f944003d848f8d9e4d15c7d85d7a17cce656b1a9a)
endif()
if(viewer_cef_platform)
  set(viewer_media_default ON)
else()
  set(viewer_media_default OFF)
endif()
option(VIEWER_MEDIA "Build the media host (CEF) for media on prims" ${viewer_media_default})
if(VIEWER_MEDIA)
  if(NOT viewer_cef_platform)
    message(FATAL_ERROR "VIEWER_MEDIA: only set up for x64 Linux and Windows")
  endif()
  string(REPLACE "+" "%2B" cef_url_version "${VIEWER_CEF_VERSION}")
  CPMAddPackage(
    NAME cef
    URL https://cef-builds.spotifycdn.com/cef_binary_${cef_url_version}_${viewer_cef_platform}_minimal.tar.bz2
    URL_HASH SHA256=${viewer_cef_hash}
    DOWNLOAD_ONLY YES
  )
  set(VIEWER_CEF_DIR "${cef_SOURCE_DIR}" CACHE INTERNAL "")

  # libcef_dll_wrapper: the C++ classes over libcef's C interface. Built
  # without our warnings, and always as a release build (libcef is one).
  file(GLOB_RECURSE cef_wrapper_sources CONFIGURE_DEPENDS "${cef_SOURCE_DIR}/libcef_dll/*.cc")
  list(FILTER cef_wrapper_sources EXCLUDE REGEX "/(bootstrap|sandbox|test_mode)/")
  if(WIN32)
    list(FILTER cef_wrapper_sources EXCLUDE REGEX "_(mac|linux)\\.cc$")
  else()
    list(FILTER cef_wrapper_sources EXCLUDE REGEX "_(mac|win)\\.cc$")
  endif()
  add_library(viewer_cef_wrapper STATIC ${cef_wrapper_sources})
  target_include_directories(viewer_cef_wrapper SYSTEM PUBLIC "${cef_SOURCE_DIR}")
  target_compile_definitions(viewer_cef_wrapper PUBLIC WRAPPING_CEF_SHARED PRIVATE NDEBUG)
  target_compile_options(viewer_cef_wrapper PRIVATE -w)
  if(WIN32)
    add_library(viewer_libcef SHARED IMPORTED GLOBAL)
    set_target_properties(viewer_libcef PROPERTIES
      IMPORTED_LOCATION "${cef_SOURCE_DIR}/Release/libcef.dll"
      IMPORTED_IMPLIB "${cef_SOURCE_DIR}/Release/libcef.lib")
    # As CEF's own build has them (cef_variables.cmake). MinGW: its headers
    # spell <Softpub.h> in lower case, and one file forgets <cstdint>.
    target_compile_definitions(viewer_cef_wrapper PUBLIC
      NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000007)
    target_compile_options(viewer_cef_wrapper PRIVATE -include cstdint)
    target_include_directories(viewer_cef_wrapper PRIVATE
      "${PROJECT_SOURCE_DIR}/src/media/host/mingw")
    target_link_libraries(viewer_cef_wrapper PUBLIC viewer_libcef wintrust crypt32)
  else()
    add_library(viewer_libcef SHARED IMPORTED GLOBAL)
    set_target_properties(viewer_libcef PROPERTIES IMPORTED_LOCATION "${cef_SOURCE_DIR}/Release/libcef.so")
    find_package(Threads REQUIRED)
    target_link_libraries(viewer_cef_wrapper PUBLIC viewer_libcef Threads::Threads ${CMAKE_DL_LIBS})
  endif()
endif()

# --- The licenses of the libraries above that ship in the viewer ------------
# (cmake/Licenses.cmake; the About page lists them). Not glslang (a build
# tool) or doctest (the tests').
viewer_license("SDL" "${SDL3_SOURCE_DIR}/LICENSE.txt")
viewer_license("Dear ImGui" "${imgui_SOURCE_DIR}/LICENSE.txt")
viewer_license("RmlUi" "${RmlUi_SOURCE_DIR}/LICENSE.txt")
viewer_license("HarfBuzz" "${harfbuzz_SOURCE_DIR}/COPYING")
viewer_license("LunaSVG" "${lunasvg_SOURCE_DIR}/LICENSE")
viewer_license("PlutoVG" "${lunasvg_SOURCE_DIR}/plutovg/LICENSE")
# Dual-licensed: we take the FreeType License.
viewer_license("FreeType" "${freetype_SOURCE_DIR}/docs/FTL.TXT")
viewer_license("OpenJPEG" "${openjpeg_SOURCE_DIR}/LICENSE")
# Dual-licensed (BSD or GPLv2): we take the BSD license.
viewer_license("Zstandard" "${zstd_SOURCE_DIR}/LICENSE")
viewer_license("zlib" "${zlib_SOURCE_DIR}/LICENSE")
viewer_license("curl" "${curl_SOURCE_DIR}/COPYING")
viewer_license("TinyXML-2" "${tinyxml2_SOURCE_DIR}/LICENSE.txt")
viewer_license("GLM" "${glm_SOURCE_DIR}/copying.txt")
viewer_license("stb" "${stb_SOURCE_DIR}/LICENSE")
viewer_license("tinygltf" "${tinygltf_SOURCE_DIR}/LICENSE")
viewer_license("SMAA" "${smaa_SOURCE_DIR}/LICENSE.txt")
viewer_license("miniaudio" "${miniaudio_SOURCE_DIR}/LICENSE")
viewer_license("libogg" "${ogg_SOURCE_DIR}/COPYING")
viewer_license("libvorbis" "${vorbis_SOURCE_DIR}/COPYING")
viewer_license("Opus" "${opus_SOURCE_DIR}/COPYING")
viewer_license("SpeexDSP" "${speexdsp_SOURCE_DIR}/COPYING")
viewer_license("libdatachannel" "${libdatachannel_SOURCE_DIR}/LICENSE")
viewer_license("libjuice" "${libdatachannel_SOURCE_DIR}/deps/libjuice/LICENSE")
viewer_license("libSRTP" "${libdatachannel_SOURCE_DIR}/deps/libsrtp/LICENSE")
viewer_license("usrsctp" "${libdatachannel_SOURCE_DIR}/deps/usrsctp/LICENSE.md")
viewer_license("plog" "${libdatachannel_SOURCE_DIR}/deps/plog/LICENSE")
viewer_license("keychain" "${keychain_SOURCE_DIR}/LICENSE")
if(WIN32)
  # Dual-licensed (Apache 2.0 or GPLv2): its LICENSE has both.
  viewer_license("Mbed TLS" "${mbedtls_SOURCE_DIR}/LICENSE")
  viewer_license("OpenXR loader" "${openxr_loader_SOURCE_DIR}/share/doc/openxr/LICENSE")
endif()
if(VIEWER_VELOPACK)
  viewer_license("Velopack" "${velopack_license}")
endif()
if(VIEWER_MEDIA)
  # Chromium's own and its many libraries' are in CREDITS.html, beside the
  # media host (too long for the About page).
  viewer_license("Chromium Embedded Framework" "${cef_SOURCE_DIR}/LICENSE.txt")
endif()
