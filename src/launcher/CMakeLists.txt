# The launcher (Launcher.hpp): looks for updates, offers them, then starts
# the viewer on the screen or in VR. Velopack's main program in packaged
# builds; installed beside the viewer.
set(launcher_assets ${CMAKE_CURRENT_BINARY_DIR}/generated/LauncherAssets.hpp)
add_custom_command(
  OUTPUT ${launcher_assets}
  COMMAND ${CMAKE_COMMAND} -DOUTPUT=${launcher_assets} -DNAMESPACE=viewer::launcher_embedded
          "-DENTRIES=kIconPng=${VIEWER_ICON}.png"
          -P ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
  DEPENDS ${VIEWER_ICON}.png ${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake
  COMMENT "Embedding the launcher's icon"
  VERBATIM
)

# The app's code it shares: the settings (to read them), viewerconfig's
# config (is an update required?), the updater, starting the viewer.
set(app ${PROJECT_SOURCE_DIR}/src/app)
add_executable(viewer_launcher
  ${launcher_assets}
  main.cpp
  Launcher.cpp
  ${app}/MediaWhitelist.cpp
  ${app}/CrashReport.cpp
  ${app}/Programs.cpp
  ${app}/SavedLogins.cpp
  ${app}/Settings.cpp
  ${app}/Updater.cpp
  ${app}/ViewerConfig.cpp
  ${app}/ViewerSettings.cpp
  ${app}/Bindings.cpp
)
set_target_properties(viewer_launcher PROPERTIES
  OUTPUT_NAME "${VIEWER_LAUNCHER_EXECUTABLE}"
  WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>)
target_include_directories(viewer_launcher PRIVATE ${app} ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(viewer_launcher PRIVATE
  viewer::core
  viewer::llsd
  viewer::net
  viewer::session
  viewer::gui
  viewer::zlib
  viewer_warnings
)
target_compile_definitions(viewer_launcher PRIVATE VIEWER_VERSION="${PROJECT_VERSION}")

if(WIN32)
  enable_language(RC)
  configure_file(${app}/viewer.rc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/launcher.rc @ONLY)
  set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/generated/launcher.rc
    PROPERTIES OBJECT_DEPENDS ${VIEWER_ICON}.ico)
  target_sources(viewer_launcher PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated/launcher.rc)
endif()

# Packaged builds: it runs Velopack's install and update hooks, and installs
# updates (the viewer's DLL copy, src/app/CMakeLists.txt, serves it too).
if(VIEWER_VELOPACK)
  target_link_libraries(viewer_launcher PRIVATE velopack)
  target_compile_definitions(viewer_launcher PRIVATE VIEWER_VELOPACK=1)
endif()

# It finds the viewer, and the interface's documents, beside itself.
add_dependencies(viewer_launcher viewer_data)
install(TARGETS viewer_launcher RUNTIME DESTINATION . COMPONENT viewer)
