# Works out the viewer's version from the nearest git tag (v<major>.<minor>.<patch>,
# with an optional -suffix such as v1.1.0-beta, which is dropped), before
# project() so project(VERSION) can use it.
#
#   VIEWER_VERSION_OVERRIDE   set to use a version without git (e.g. a source
#                             tarball): -DVIEWER_VERSION_OVERRIDE=1.2.3
#
# Sets VIEWER_GIT_VERSION to the numeric version, or 0.0.0 when there is no
# tag to read. A new tag is only picked up when CMake configures again.

set(VIEWER_VERSION_OVERRIDE "" CACHE STRING
  "Version to build as instead of the one from the latest git tag")

set(_viewer_version_source "")
if(VIEWER_VERSION_OVERRIDE)
  set(_viewer_version_source "${VIEWER_VERSION_OVERRIDE}")
else()
  find_package(Git QUIET)
  if(GIT_FOUND)
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" describe --tags --match "v[0-9]*" --abbrev=0
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      OUTPUT_VARIABLE _viewer_version_source
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
  endif()
endif()

if(_viewer_version_source MATCHES "^v?([0-9]+\\.[0-9]+\\.[0-9]+)")
  set(VIEWER_GIT_VERSION "${CMAKE_MATCH_1}")
else()
  message(WARNING
    "No version tag (v<major>.<minor>.<patch>) found; building as 0.0.0. "
    "Tag a release or pass -DVIEWER_VERSION_OVERRIDE=x.y.z.")
  set(VIEWER_GIT_VERSION "0.0.0")
endif()

message(STATUS "Viewer version: ${VIEWER_GIT_VERSION}")
