# The built-in fonts, embedded in the binary: Inter (SIL Open Font License:
# assets/fonts/LICENSE-Inter.txt) and its fallback, DejaVu Sans (Bitstream
# Vera license: assets/fonts/LICENSE-DejaVu.txt), and for emoji Twemoji
# Mozilla (CC-BY 4.0 art, Apache 2.0 build: assets/fonts/LICENSE-Twemoji.txt).
set(font_header ${CMAKE_CURRENT_BINARY_DIR}/generated/EmbeddedFonts.hpp)
set(font_regular ${PROJECT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf)
set(font_fallback ${PROJECT_SOURCE_DIR}/assets/fonts/DejaVuSans.ttf)
set(font_emoji ${PROJECT_SOURCE_DIR}/assets/fonts/TwemojiMozilla.ttf)
add_custom_command(
  OUTPUT ${font_header}
  COMMAND ${CMAKE_COMMAND} -DOUTPUT=${font_header} -DNAMESPACE=viewer::text::embedded
          "-DENTRIES=kInterRegularTtf=${font_regular};kDejaVuSansTtf=${font_fallback};kTwemojiMozillaTtf=${font_emoji}" -P ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
  DEPENDS ${font_regular} ${font_fallback} ${font_emoji} ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
  COMMENT "Embedding fonts"
  VERBATIM
)

add_library(viewer_text STATIC
  ${font_header}
  Clusters.cpp
  Font.cpp
  GlyphAtlas.cpp
  SystemFonts.cpp
  TextLayout.cpp
)
add_library(viewer::text ALIAS viewer_text)

target_include_directories(viewer_text
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated
)
target_link_libraries(viewer_text
  PUBLIC glm::glm
  PRIVATE viewer::stb viewer::harfbuzz viewer_warnings
)
# System fonts: fontconfig is loaded at run time on Linux (dlopen);
# DirectWrite on Windows.
if(WIN32)
  target_link_libraries(viewer_text PRIVATE dwrite)
else()
  target_link_libraries(viewer_text PRIVATE ${CMAKE_DL_LIBS})
endif()

configure_file(${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-Inter.txt
               ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-Inter.txt COPYONLY)
install(FILES ${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-Inter.txt DESTINATION . COMPONENT viewer)
configure_file(${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-DejaVu.txt
               ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-DejaVu.txt COPYONLY)
install(FILES ${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-DejaVu.txt DESTINATION . COMPONENT viewer)
configure_file(${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-Twemoji.txt
               ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LICENSE-Twemoji.txt COPYONLY)
install(FILES ${PROJECT_SOURCE_DIR}/assets/fonts/LICENSE-Twemoji.txt DESTINATION . COMPONENT viewer)
