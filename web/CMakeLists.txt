# The web page: moqy as WebAssembly. Needs Emscripten; build.sh runs this.
cmake_minimum_required(VERSION 3.20)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../CMakeLists.txt" _version
     REGEX "^project\\(moqy VERSION ")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" _version "${_version}")
project(moqy_web VERSION "${_version}" LANGUAGES C)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "the web page needs Emscripten: run web/build.sh, or emcmake cmake")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(MOQ5_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../moq5" CACHE PATH
    "Path to a moq5 source checkout with draft-22 support")
if(NOT EXISTS "${MOQ5_SOURCE_DIR}/adapters/wasm_wt/CMakeLists.txt")
    message(FATAL_ERROR "MOQ5_SOURCE_DIR must have the browser adapter (adapters/wasm_wt)")
endif()

set(MOQ_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MOQ_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(MOQ_BUILD_SIM OFF CACHE BOOL "" FORCE)
set(MOQ_BUILD_MSF ON CACHE BOOL "" FORCE)
set(MOQ_BUILD_SERVICE ON CACHE BOOL "" FORCE)
set(MOQ_BUILD_WASM_WT_MANAGED ON CACHE BOOL "" FORCE)
add_subdirectory("${MOQ5_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/moq5" EXCLUDE_FROM_ALL)

# moqy.js, which page.js imports, and moqy.wasm.
add_executable(moqy moqy_web.c pace.c ../src/namespace.c ../src/render.c)
target_include_directories(moqy PRIVATE . ../src)
target_link_libraries(moqy PRIVATE moq::service)
# EM_JS takes its arguments in ways that -Wpedantic does not like.
target_compile_options(moqy PRIVATE -Wall -Wextra)
target_compile_definitions(moqy PRIVATE MOQY_VERSION="${PROJECT_VERSION}")
target_link_options(moqy PRIVATE
    --no-entry -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1
    "-sEXPORTED_FUNCTIONS=_malloc,_free"
    "-sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString,HEAPU8,HEAPF32")
