# Generates MapaVersion.h from app/VERSION (full x.y.z).
#
# Invoked two ways from CMakeLists.txt:
#   - at configure time with INCREMENT=OFF (header exists for IDE indexing)
#   - at build time  with INCREMENT=ON  (bumps the patch digit z on every build,
#     written back into app/VERSION)
#
# Required -D arguments:
#   VERSION_FILE   path to the version file (e.g. "1.1.0")
#   OUTPUT_HEADER  path of the header to generate
#   INCREMENT      ON to bump the patch number, OFF to just regenerate

file(READ "${VERSION_FILE}" MAPA_VERSION)
string(STRIP "${MAPA_VERSION}" MAPA_VERSION)

if(NOT MAPA_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
    message(FATAL_ERROR "app/VERSION must contain x.y.z, got '${MAPA_VERSION}'")
endif()
set(MAPA_VERSION_MAJOR ${CMAKE_MATCH_1})
set(MAPA_VERSION_MINOR ${CMAKE_MATCH_2})
set(MAPA_VERSION_PATCH ${CMAKE_MATCH_3})

if(INCREMENT)
    math(EXPR MAPA_VERSION_PATCH "${MAPA_VERSION_PATCH} + 1")
    set(MAPA_VERSION "${MAPA_VERSION_MAJOR}.${MAPA_VERSION_MINOR}.${MAPA_VERSION_PATCH}")
    file(WRITE "${VERSION_FILE}" "${MAPA_VERSION}\n")
endif()

string(TIMESTAMP MAPA_BUILD_DATE "%Y-%m-%d %H:%M")

file(WRITE "${OUTPUT_HEADER}"
"// Auto-generated at build time by cmake/generate_version_header.cmake — do not edit.
// Version comes from app/VERSION; the patch digit auto-increments on every build.
#pragma once

#define MAPA_VERSION_MAJOR  ${MAPA_VERSION_MAJOR}
#define MAPA_VERSION_MINOR  ${MAPA_VERSION_MINOR}
#define MAPA_VERSION_PATCH  ${MAPA_VERSION_PATCH}
#define MAPA_BUILD_DATE     \"${MAPA_BUILD_DATE}\"
#define MAPA_VERSION_STRING \"${MAPA_VERSION}\"
")

if(INCREMENT)
    message(STATUS "MAPA version: ${MAPA_VERSION}")
endif()
