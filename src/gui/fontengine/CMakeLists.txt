# RmlUi's HarfBuzz font engine (its 6.1 sample, Samples/basic/harfbuzz;
# MIT, as RmlUi), changed to shape runs in fallback faces too (emoji
# sequences, scripts only a fallback font has) and to pick the emoji face
# for emoji (FontFaceHandleHarfBuzz::ShapeString, FontProvider). Kept as
# RmlUi wrote it otherwise, so not held to our warnings; it uses RmlUi's
# private Core headers, as the sample does.
add_library(viewer_gui_fontengine STATIC
  FontEngineInterfaceHarfBuzz.cpp
  FontFace.cpp
  FontFaceHandleHarfBuzz.cpp
  FontFaceLayer.cpp
  FontFamily.cpp
  FontProvider.cpp
  FreeTypeInterface.cpp
  TextureLayout.cpp
  TextureLayoutRectangle.cpp
  TextureLayoutRow.cpp
  TextureLayoutTexture.cpp
)
target_include_directories(viewer_gui_fontengine SYSTEM
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${RmlUi_SOURCE_DIR}/Source/Core
)
target_link_libraries(viewer_gui_fontengine
  PUBLIC RmlUi::RmlUi
  PRIVATE freetype viewer::harfbuzz viewer::text
)
