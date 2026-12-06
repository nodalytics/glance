cmake_minimum_required(VERSION 3.24)
project(glance LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(GLANCE_OCR "build the tesseract OCR reader (needs tesseract-dev)" ON)
# Screen grab + synthetic input (control, milestone M2): the X11 backend uses
# XGetImage + XTest from the distro's libx11-dev / libxext-dev. Like OCR above,
# it is a configure-time option: on a machine without the headers the build
# still succeeds and the null backend is used (the server then reports
# "no display" at runtime). Windows/macOS backends go here too (SendInput,
# CGEvent) when glance moves off Linux.
option(GLANCE_X11 "build the X11 screen/input backend (needs libx11-dev libxext-dev)" ON)
# Windows (GDI BitBlt + SendInput, core/src/screen_win.cpp) and macOS
# (CoreGraphics capture + CGEvent, core/src/screen_mac.cpp) backends: same
# optional pattern, each only ever ON on its own OS; turning one off falls
# back to the null backend.
option(GLANCE_WIN32 "build the Win32 screen/input backend (user32/gdi32/dwmapi, Windows only)" ON)
option(GLANCE_MACOS "build the macOS screen/input backend (CoreGraphics, Apple only)" ON)
# Decode COLOUR PNG with Google Wuffs on the untrusted POST /capture path:
# ~1.6x faster than stb on full frames AND memory-safe by construction (so the
# untrusted decode boundary is safe by design, not just by the stb mitigations).
# Gray PNG and JPEG stay on stb (byte-identical luma + fallback). ON by default;
# turn OFF to drop the dependency and the ~256 KB it adds to `glance`. See
# core/src/image_io_wuffs.cpp and tools/decodebench.cpp.
option(GLANCE_WUFFS "decode colour PNG with Google Wuffs (memory-safe, faster) instead of stb" ON)

# #41 (toward dropping OpenCV): use glance's own TM_SQDIFF_NORMED (match_own.cpp)
# in template_match instead of cv::matchTemplate. OFF by default (OpenCV stays the
# path) until proven on the card-vision gates and fast enough; matchtest always
# verifies our result against OpenCV's regardless of this switch.
option(GLANCE_OWN_MATCH "use glance's own TM_SQDIFF_NORMED instead of cv::matchTemplate (#41)" OFF)

include(FetchContent)
# Single-header deps, pinned to kestrel's known-good json build
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
                     URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_Declare(httplib GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git GIT_TAG v0.67.0)
# stb: single-header PNG/JPEG decode + PNG encode (core/src/image_io.cpp). This
# is what lets glance_core drop OpenCV's imgcodecs module (and the ~130 runtime
# shared libraries it drags in for TIFF/WebP/OpenEXR/GDAL/... that glance never
# uses). Pinned to an exact upstream commit, like httplib above; the repo has no
# CMakeLists, so MakeAvailable just populates it and we add it as a SYSTEM
# include dir below.
# SECURITY: stb decodes UNTRUSTED network bytes (POST /capture, /recognize-card).
# This commit is stb_image v2.34 / stb_image_write v1.19 — past the heap-overflow
# CVE fixes of the v2.27/2.28 era. Do not downgrade below that. The decode-side
# mitigations (format-signature + dimension/pixel caps + try/catch) live in
# core/src/image_io.cpp.
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git
                     GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(json stb)

# Wuffs (prototype PNG decoder, GLANCE_WUFFS). Fetch just the single amalgamated
# release file, pinned by exact SHA256 (DOWNLOAD_NO_EXTRACT: it is one .c file,
# not an archive). Emitted in core/src/image_io_wuffs.cpp only.
if(GLANCE_WUFFS)
  FetchContent_Declare(wuffs
    URL https://raw.githubusercontent.com/google/wuffs/v0.3.3/release/c/wuffs-v0.3.c
    URL_HASH SHA256=ca10c422ebd4bf9f2cc469bafec4d5606eed3db0db7cbe21cb5232249ac0fe68
    DOWNLOAD_NO_EXTRACT TRUE)
  FetchContent_MakeAvailable(wuffs)
endif()

# OpenCV: the distro's prebuilt package (libopencv-dev), NOT a source build.
# The from-source 5.1.0 we previously Fetched is what made builds slow and disk
# heavy (a full OpenCV build on a 2-core CI runner), and from-source 5.1.0 once
# aborted with `malloc(): corrupted top size` on two AVX-512 AMD hosts (NOT
# proven to be OpenCV's fault — a correct probe later showed the prebuilt
# 4.6 computes matchTemplate/minMaxLoc exactly right, so the abort was in our
# test code — see global memory, Nov 2026). Either way: the distro package
# (4.6 on Ubuntu 24.04; 4.x elsewhere) is already built and tuned by the
# maintainer, so we never compile OpenCV at build time.
# Prebuilt per OS: libopencv-dev (Linux), `brew install opencv` (macOS), the
# official prebuilt Windows package (choco `opencv`; point OpenCV_DIR at its
# build/x64/vc*/lib). A 5.x package (e.g. a newer Homebrew bottle) is accepted
# too: OpenCV's version file only matches within one major version, so retry
# without a version and check the floor by hand.
# No imgcodecs: glance decodes/encodes PNG+JPEG itself (core/src/image_io.cpp,
# backed by stb), so it links only core + imgproc (matchTemplate, cvtColor,
# resize, threshold, ...). Dropping the imgcodecs component is what removes the
# TIFF/WebP/OpenEXR/GDAL/... runtime libraries. On the Windows prebuilt this is
# a no-op for linkage (opencv_world bundles every module), but it keeps the
# requested-component list honest across all three OSes.
find_package(OpenCV 4.5 QUIET COMPONENTS core imgproc photo)
if(NOT OpenCV_FOUND)
  find_package(OpenCV REQUIRED COMPONENTS core imgproc photo)
  if(OpenCV_VERSION VERSION_LESS 4.5)
    message(FATAL_ERROR "glance needs OpenCV >= 4.5, found ${OpenCV_VERSION}")
  endif()
endif()
# OpenCV_LIBS = the requested modules' imported targets: opencv_core;... on a
# per-module install, opencv_world on the Windows prebuilt (a single-library
# "world" build that exports no per-module targets).
set(GLANCE_OPENCV_LIBS ${OpenCV_LIBS})
# OpenCV 5 split contour geometry (contourArea, boundingRect, matchShapes —
# used by core/card_vision.cpp) into a new `geometry` module.
if(OpenCV_VERSION VERSION_GREATER_EQUAL 5.0)
  find_package(OpenCV REQUIRED COMPONENTS core imgproc photo geometry)
  set(GLANCE_OPENCV_LIBS ${OpenCV_LIBS})
endif()
message(STATUS "glance: OpenCV ${OpenCV_VERSION} (${GLANCE_OPENCV_LIBS})")

find_package(Threads REQUIRED)

set(HAS_OCR OFF)
if(GLANCE_OCR)
  find_program(TESSERACT_BIN tesseract)
  if(TESSERACT_BIN)
    set(HAS_OCR ON)
    set(TESSERACT_BIN_PATH "${TESSERACT_BIN}" CACHE STRING "tesseract binary for OCR")
    message(STATUS "glance: OCR enabled via ${TESSERACT_BIN}")
  else()
    message(STATUS "glance: no tesseract binary, OCR disabled (install tesseract for reading pots/stacks)")
  endif()
endif()

# X11 screen/input backend for the control surface (POST /grab /click /key
# /sequence). Same pattern as OCR above: never required, detected here so the
# whole build falls back to the null backend when the dev headers are absent.
# libxext-dev does NOT ship X11/extensions/XTest.h on Ubuntu (it only has
# xtestext1.h) — that header is in libxtst-dev, and XTestFake*Event live in
# libXtst.so (X11::Xtst), not libXext. Linux only; other platforms get their
# own backend under the same flag scheme.
set(HAS_X11 OFF)
if(GLANCE_X11 AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(X11 QUIET)
  find_path(GLANCE_X11_XLIB_H X11/Xlib.h)
  find_path(GLANCE_X11_XTEST_H X11/extensions/XTest.h)
  if(X11_FOUND AND X11_XTest_FOUND AND GLANCE_X11_XLIB_H AND GLANCE_X11_XTEST_H)
    set(HAS_X11 ON)
    message(STATUS "glance: X11 control enabled (libX11 + XTest from the distro)")
  else()
    message(STATUS "glance: no X11 development headers, control falls back to the null backend (install libx11-dev libxext-dev libxtst-dev)")
  endif()
endif()

# Win32 backend: system libraries only (always present with the Windows SDK /
# MinGW), so it is ON whenever we target Windows.
set(HAS_WIN32 OFF)
if(GLANCE_WIN32 AND WIN32)
  set(HAS_WIN32 ON)
  message(STATUS "glance: Win32 control enabled (GDI + SendInput)")
endif()

# macOS backend: CoreGraphics + CoreFoundation frameworks from the SDK.
set(HAS_MACOS OFF)
if(GLANCE_MACOS AND APPLE)
  find_library(GLANCE_COREGRAPHICS_FW CoreGraphics)
  find_library(GLANCE_COREFOUNDATION_FW CoreFoundation)
  if(GLANCE_COREGRAPHICS_FW AND GLANCE_COREFOUNDATION_FW)
    set(HAS_MACOS ON)
    message(STATUS "glance: macOS control enabled (CoreGraphics + CGEvent)")
  else()
    message(STATUS "glance: CoreGraphics not found, control falls back to the null backend")
  endif()
endif()

# Web dashboard (glance/web/**): embedded into the binary as byte arrays by
# cmake/embed_web.cmake so glance-server serves it with no files on disk.
# Regenerated whenever a web file changes (CONFIGURE_DEPENDS picks up new ones).
# Version (SemVer). The release workflow overrides this from the git tag
# (-DGLANCE_VERSION=<tag>); the default is the in-development version between
# releases. Baked into every binary via the GLANCE_VERSION compile definition.
if(NOT DEFINED GLANCE_VERSION)
  set(GLANCE_VERSION "0.3.0")
endif()
file(GLOB_RECURSE GLANCE_WEB_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/*")
set(GLANCE_WEB_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/web_assets.cpp")
add_custom_command(
  OUTPUT "${GLANCE_WEB_CPP}"
  COMMAND ${CMAKE_COMMAND} -DWEB_DIR=${CMAKE_CURRENT_SOURCE_DIR}/web -DOUT=${GLANCE_WEB_CPP}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_web.cmake
  DEPENDS ${GLANCE_WEB_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_web.cmake
  COMMENT "glance: embedding the web dashboard"
  VERBATIM)

add_library(glance_core
  core/src/mapping.cpp
  core/src/image_io.cpp
  core/src/template_match.cpp
  core/src/match_own.cpp
  core/src/card_vision.cpp
  core/src/card_detector.cpp
  core/src/preprocessing.cpp
  core/src/reference_region.cpp
  core/src/ocr.cpp
  core/src/ocr_table_parser.cpp
  core/src/verify.cpp
  core/src/scraper.cpp
  core/src/server.cpp
  core/src/state_validation.cpp
  core/src/control.cpp
  core/src/control_service.cpp
  core/src/flow.cpp
  core/src/watch.cpp
  core/src/launch.cpp
  core/src/trace_logger.cpp
  core/src/slumbot_action.cpp
  core/src/hand_tracker.cpp
  core/src/hand_tracker_json.cpp
  core/src/act_steps.cpp
  core/src/kestrel_provision.cpp
  core/src/tournament_hud.cpp
  core/src/screen_x11.cpp
  core/src/screen_win.cpp
  core/src/screen_mac.cpp
  core/src/server_control.cpp
  core/src/server_dashboard.cpp
  core/src/server_slumbot.cpp
  core/src/packages.cpp
  core/src/app_server.cpp
  ${GLANCE_WEB_CPP})
target_include_directories(glance_core PUBLIC core/include)
target_compile_definitions(glance_core PUBLIC "GLANCE_VERSION=\"${GLANCE_VERSION}\"")
# find_package(OpenCV) exposes the per-module imported targets that carry the
# public header include paths. The namespaced aliases (OpenCV::core) only
# exist in OpenCV >= 4.9 configs, but the classic opencv_* names are what
# every 4.x install exports (Ubuntu 24.04 ships 4.6; newer distros both), so
# link those.
target_link_libraries(glance_core
  PUBLIC nlohmann_json::nlohmann_json ${GLANCE_OPENCV_LIBS} Threads::Threads)
target_include_directories(glance_core SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
# stb headers are PRIVATE (only image_io.cpp includes them) and SYSTEM so their
# -Wall/-Wextra noise is not counted against glance's zero-warning gate.
target_include_directories(glance_core SYSTEM PRIVATE ${stb_SOURCE_DIR})

# Wuffs PNG backend (prototype). The amalgamated .c is included by
# image_io_wuffs.cpp from the download dir (SYSTEM, so its own warnings do not
# count); GLANCE_WUFFS is PUBLIC so decode_image() and the bench both see it.
if(GLANCE_WUFFS)
  target_sources(glance_core PRIVATE core/src/image_io_wuffs.cpp)
  target_include_directories(glance_core SYSTEM PRIVATE ${wuffs_SOURCE_DIR})
  target_compile_definitions(glance_core PUBLIC GLANCE_WUFFS=1)
endif()
# #41: select glance's own TM_SQDIFF_NORMED (match_own.cpp) in template_match.cpp.
if(GLANCE_OWN_MATCH)
  target_compile_definitions(glance_core PRIVATE GLANCE_OWN_MATCH=1)
endif()
if(HAS_OCR)
  string(REPLACE "\"" "\\\"" TESSERACT_BIN_ESCAPED "${TESSERACT_BIN_PATH}")
  target_compile_definitions(glance_core PUBLIC "GLANCE_OCR=1" "GLANCE_TESSERACT_BIN=\"${TESSERACT_BIN_ESCAPED}\"")
endif()
if(HAS_X11)
  # X11::Xtst carries XTestFake*Event; Xkb keysym lookups are in libX11.
  target_link_libraries(glance_core PUBLIC X11::X11 X11::Xtst)
  target_compile_definitions(glance_core PUBLIC "GLANCE_X11=1")
endif()
if(HAS_WIN32)
  target_link_libraries(glance_core PUBLIC user32 gdi32 dwmapi)
  target_compile_definitions(glance_core PUBLIC "GLANCE_WIN32=1")
endif()
if(HAS_MACOS)
  target_link_libraries(glance_core PUBLIC ${GLANCE_COREGRAPHICS_FW} ${GLANCE_COREFOUNDATION_FW})
  target_compile_definitions(glance_core PUBLIC "GLANCE_MACOS=1")
endif()
if(WIN32)
  # Win32 hygiene for every TU (also what cpp-httplib expects): no min/max
  # macros, lean <windows.h> (no winsock.h vs winsock2.h clash), Windows 10
  # API level (cpp-httplib refuses older), no CRT "unsafe function" noise for
  # getenv/fopen.
  target_compile_definitions(glance_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00
                                                _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
  # /utf-8: sources are UTF-8 (comments with em dashes); /bigobj: httplib and
  # nlohmann TUs exceed the default section limit; /Zc:__cplusplus: report
  # the real standard version to headers that check it.
  target_compile_options(glance_core PUBLIC /utf-8 /bigobj /Zc:__cplusplus)
endif()

FetchContent_MakeAvailable(httplib)
target_link_libraries(glance_core PUBLIC httplib::httplib)
# POST /capture takes raw PNG/JPEG bytes. cpp-httplib reserves a tiny (8 KB
# by default) compile-time budget for bodies arriving labeled
# application/x-www-form-urlencoded, so a naive client (curl --data-binary
# sends exactly that content type) gets a silent 413 on a multi-MB
# screenshot. Every glance binary's only POST route takes raw image bytes,
# so the limit is lifted to match the 16 MB runtime payload cap set in
# server/main.cpp.
target_compile_definitions(glance_core PUBLIC CPPHTTPLIB_FORM_URL_ENCODED_PAYLOAD_MAX_LENGTH=16777216)

# Packages (core/include/packages.h): built-in packages ship in packages/ and
# are found in the source tree (build/dev use) or under the install prefix.
include(GNUInstallDirs)
target_compile_definitions(glance_core PRIVATE
  GLANCE_BUILTIN_PACKAGES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages"
  GLANCE_INSTALLED_PACKAGES_DIR="${CMAKE_INSTALL_FULL_DATADIR}/glance/packages")

# `glance` — the command-line front end (serve, pkg, client commands).
add_executable(glance tools/glance_cli.cpp)
target_link_libraries(glance PRIVATE glance_core)

# glance-server: compatibility entry point (same as `glance serve`).
add_executable(glance-server server/main.cpp)
target_link_libraries(glance-server PRIVATE glance_core)

install(TARGETS glance glance-server RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY packages/ DESTINATION ${CMAKE_INSTALL_DATADIR}/glance/packages)

add_executable(glance-selftest tools/selftest.cpp)
target_link_libraries(glance-selftest PRIVATE glance_core)
target_compile_definitions(glance-selftest PRIVATE GLANCE_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")

# Card vision CLI: read one card crop, evaluate a labelled dataset, harvest
# rank-glyph templates (see tools/cardvision.cpp).
# Dashboard routes test (GET /, /info, /frame.png, POST /recognize-card).
add_executable(glance-webtest tools/webtest.cpp)
target_link_libraries(glance-webtest PRIVATE glance_core)
# Committed test asset for the decode_image allocation-budget check (a tiny
# 16-bit RGBA PNG that would inflate to ~128 MB on decode).
target_compile_definitions(glance-webtest PRIVATE
  GLANCE_WEBTEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata/webtest")

# decodebench (prototype): stb-vs-Wuffs PNG decode correctness + timing. Only
# meaningful when both decoders are compiled in, so gate it on GLANCE_WUFFS.
# Needs core/src on its include path for the internal image_io_backend.h.
if(GLANCE_WUFFS)
  add_executable(glance-decodebench tools/decodebench.cpp)
  target_link_libraries(glance-decodebench PRIVATE glance_core)
  target_include_directories(glance-decodebench PRIVATE core/src)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(glance-decodebench PRIVATE -Wall -Wextra)
  endif()
endif()

# X11 control-backend integration test (#12): drives the real make_x11() backend
# against a live window (grab, locate_window, click, type). Needs an X server
# (Xvfb on headless hosts/CI); self-skips with exit 0 when no display opens.
# Built only where the X11 backend is (HAS_X11).
if(HAS_X11)
  add_executable(glance-x11-itest tools/x11_itest.cpp)
  target_link_libraries(glance-x11-itest PRIVATE glance_core)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(glance-x11-itest PRIVATE -Wall -Wextra)
  endif()
endif()

# Win32 control-backend integration test (#23): drives the real make_win32()
# backend against a live window (grab, locate_window, click, type). grab is
# strict; synthetic input is best-effort and self-skips without an interactive
# desktop, so it is a safe ctest. Built + registered only where the Win32
# backend is (HAS_WIN32) — CI's windows job and the dockur Windows VM run it.
if(HAS_WIN32)
  add_executable(glance-win32-itest tools/win32_itest.cpp)
  target_link_libraries(glance-win32-itest PRIVATE glance_core)
  add_test(NAME win32itest COMMAND glance-win32-itest)
endif()

add_executable(glance-cardvision tools/cardvision.cpp)
target_link_libraries(glance-cardvision PRIVATE glance_core)

# Real-table end-to-end test: run the shipped acr package mapping over a real
# ACR screenshot (research/test_images/ss.jpeg) and assert the board read. It
# skips itself when the research image tree is absent (tools/acrtest.cpp).
add_executable(glance-acrtest tools/acrtest.cpp)
target_link_libraries(glance-acrtest PRIVATE glance_core)
target_compile_definitions(glance-acrtest PRIVATE
  GLANCE_ACR_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages/acr"
  GLANCE_RESEARCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../research")

# End-to-end latency benchmark (#30): per-stage + total grab -> process -> API
# -> act, in milliseconds. Not a ctest (it prints measurements, not pass/fail);
# run it on the lab, under Xvfb to exercise grab/act.
add_executable(glance-bench tools/bench.cpp)
target_link_libraries(glance-bench PRIVATE glance_core)
target_compile_definitions(glance-bench PRIVATE
  GLANCE_ACR_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages/acr"
  GLANCE_RESEARCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../research")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-bench PRIVATE -Wall -Wextra)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance_core PRIVATE -Wall -Wextra)
  target_compile_options(glance PRIVATE -Wall -Wextra)
  target_compile_options(glance-cardvision PRIVATE -Wall -Wextra)
  target_compile_options(glance-acrtest PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_test(NAME selftest COMMAND glance-selftest)

# Package manager + CLI checks (tools/pkgtest.cpp).
add_executable(glance-pkgtest tools/pkgtest.cpp)
target_link_libraries(glance-pkgtest PRIVATE glance_core)
target_compile_definitions(glance-pkgtest PRIVATE
  GLANCE_SOURCE_PACKAGES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-pkgtest PRIVATE -Wall -Wextra)
endif()
add_test(NAME pkgtest COMMAND glance-pkgtest)
add_test(NAME webtest COMMAND glance-webtest)

# Real-table read: runs the acr package mapping over research/test_images/ss.jpeg.
# Registered unconditionally; glance-acrtest self-skips (exit 0) when the image
# is not present, so it is a no-op on checkouts without the research tree.
add_test(NAME acrtest COMMAND glance-acrtest)

# Slumbot action-string parser unit tests (tools/slumbottest.cpp): the ported
# ParseAction against the reference's example, all-in and error cases.
add_executable(glance-slumbottest tools/slumbottest.cpp)
target_link_libraries(glance-slumbottest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-slumbottest PRIVATE -Wall -Wextra)
endif()
add_test(NAME slumbottest COMMAND glance-slumbottest)

# HandTracker unit tests (tools/handtrackertest.cpp): synthetic TableState
# sequences -> inferred betting action log + pre-blind stacks (hand_tracker.h).
# Pure logic, so it needs no display and no tesseract and runs everywhere.
add_executable(glance-handtrackertest tools/handtrackertest.cpp)
target_link_libraries(glance-handtrackertest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-handtrackertest PRIVATE -Wall -Wextra)
endif()
add_test(NAME handtrackertest COMMAND glance-handtrackertest)

# Trace-logger unit tests (tools/tracetest.cpp): the JSONL trace logger
# (trace_logger.h) and its optional wiring into ControlService. Synthetic
# operate cycles (hand-built TableStates) + the null control backend, so it
# needs no display and no tesseract and runs on every platform.
add_executable(glance-tracetest tools/tracetest.cpp)
target_link_libraries(glance-tracetest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-tracetest PRIVATE -Wall -Wextra)
endif()
add_test(NAME tracetest COMMAND glance-tracetest)

# OCR table-parser unit tests (tools/ocrtableparsertest.cpp): the ported
# OCR-words -> table-state logic (amount/name normalization, geometric
# per-seat/field assignment, header blinds, edge cases) over synthetic
# OcrWord inputs. Pure logic — needs no tesseract, so it runs everywhere.
add_executable(glance-ocrtableparsertest tools/ocrtableparsertest.cpp)
target_link_libraries(glance-ocrtableparsertest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-ocrtableparsertest PRIVATE -Wall -Wextra)
endif()
add_test(NAME ocrtableparsertest COMMAND glance-ocrtableparsertest)

# Verify-after-act unit tests (tools/verifytest.cpp): the generic state diff and
# the act-expectation checks over synthetic TableStates. Pure logic — no display
# or tesseract — so it runs everywhere.
add_executable(glance-verifytest tools/verifytest.cpp)
target_link_libraries(glance-verifytest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-verifytest PRIVATE -Wall -Wextra)
endif()
add_test(NAME verifytest COMMAND glance-verifytest)

# matchtest (tools/matchtest.cpp): our own TM_SQDIFF_NORMED (#41) vs OpenCV's
# cv::matchTemplate — same scores within float precision + same best location.
# Always built; it is the proof our sqdiff_normed can replace cv::matchTemplate.
add_executable(glance-matchtest tools/matchtest.cpp)
target_link_libraries(glance-matchtest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-matchtest PRIVATE -Wall -Wextra)
endif()
add_test(NAME matchtest COMMAND glance-matchtest)

# Closed-loop test (tools/actverifytest.cpp): ControlService::act_and_verify
# over the null backend (degraded) and end to end over a fake screen replaying
# real ACR frames through the acr mapping. Self-skips without the research
# images, like acrtest.
add_executable(glance-actverifytest tools/actverifytest.cpp)
target_link_libraries(glance-actverifytest PRIVATE glance_core)
target_compile_definitions(glance-actverifytest PRIVATE
  GLANCE_ACR_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages/acr"
  GLANCE_RESEARCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../research")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-actverifytest PRIVATE -Wall -Wextra)
endif()
add_test(NAME actverifytest COMMAND glance-actverifytest)

# FlowRunner test (tools/flowtest.cpp): the popup-robust, template-anchored flow
# over a fake screen (synthetic frames) + a recording input. Pure logic — no
# display, no tesseract, no real sleeping — so it runs everywhere.
add_executable(glance-flowtest tools/flowtest.cpp)
target_link_libraries(glance-flowtest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-flowtest PRIVATE -Wall -Wextra)
endif()
add_test(NAME flowtest COMMAND glance-flowtest)

# watchtest (tools/watchtest.cpp): the auto-detect TableWatcher transition logic
# (glance watch) over a scripted grabber + injected sleeper — no live screen.
add_executable(glance-watchtest tools/watchtest.cpp)
target_link_libraries(glance-watchtest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-watchtest PRIVATE -Wall -Wextra)
endif()
add_test(NAME watchtest COMMAND glance-watchtest)

# acttest (tools/acttest.cpp): act_steps — translate a poker action (+ raise-to
# amount) into the /sequence steps glance runs. Pure logic; no display. Proves a
# sized raise sets the bet field, types the amount, then clicks (Kestrel play).
add_executable(glance-acttest tools/acttest.cpp)
target_link_libraries(glance-acttest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-acttest PRIVATE -Wall -Wextra)
endif()
add_test(NAME acttest COMMAND glance-acttest)

# provisiontest (tools/provisiontest.cpp): KestrelProvisioner — turn table
# open/close into Kestrel session start/stop over injected transport callables.
# Pure logic; no network.
add_executable(glance-provisiontest tools/provisiontest.cpp)
target_link_libraries(glance-provisiontest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-provisiontest PRIVATE -Wall -Wextra)
endif()
add_test(NAME provisiontest COMMAND glance-provisiontest)

# statetest (tools/statetest.cpp): TableState -> to_json, including the
# tournament / MTT fields the Kestrel structured connector reads. Pure
# serialization; no display.
add_executable(glance-statetest tools/statetest.cpp)
target_link_libraries(glance-statetest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-statetest PRIVATE -Wall -Wextra)
endif()
add_test(NAME statetest COMMAND glance-statetest)

# tournamenttest (tools/tournamenttest.cpp): parse_tournament_hud — turn an ACR
# tournament table's OCR'd HUD text (blinds, position, prize) into the MTT
# fields Kestrel reads. Pure logic; no OCR, no display.
add_executable(glance-tournamenttest tools/tournamenttest.cpp)
target_link_libraries(glance-tournamenttest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-tournamenttest PRIVATE -Wall -Wextra)
endif()
add_test(NAME tournamenttest COMMAND glance-tournamenttest)

# hudscrapetest (tools/hudscrapetest.cpp): end-to-end tournament field-state —
# scrape the real ACR frame img.jpeg through the acr mapping and check the HUD
# fields (blinds, place/players-left, prize ladder) Kestrel reads. OCR-gated and
# self-skipping like actverifytest.
add_executable(glance-hudscrapetest tools/hudscrapetest.cpp)
target_link_libraries(glance-hudscrapetest PRIVATE glance_core)
target_compile_definitions(glance-hudscrapetest PRIVATE
  GLANCE_ACR_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packages/acr"
  GLANCE_RESEARCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../research")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-hudscrapetest PRIVATE -Wall -Wextra)
endif()
add_test(NAME hudscrapetest COMMAND glance-hudscrapetest)

# Card-vision accuracy gates on the research prototype's labelled datasets
# (research/test_assets/validation, committed next to glance/). Templates live
# in testdata/card_vision. Skipped when the research tree is not present.
set(GLANCE_VALIDATION_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../research/test_assets/validation")
set(GLANCE_CV_DIR "${CMAKE_CURRENT_SOURCE_DIR}/testdata/card_vision")
if(EXISTS "${GLANCE_VALIDATION_DIR}/heldout_v1/expected.json")
  set(_sim --suits ${GLANCE_CV_DIR}/suits_simulator --ranks ${GLANCE_CV_DIR}/ranks_simulator --profile simulator)
  # Gates = what the port achieves today, with ZERO wrong cards accepted
  # everywhere. independent_v1 renders ranks in fonts no template comes from
  # (glyph templates are per-font; the Python reached 0.99 there with
  # PaddleOCR), so its recall gate is lower — wrong reads stay at 0.
  foreach(ds heldout_v1 datasets/preflop_sample_001 datasets/flop_sample_001
             datasets/turn_sample_001 datasets/river_sample_001)
    string(REPLACE "/" "_" _name "${ds}")
    add_test(NAME cardvision_${_name}
             COMMAND glance-cardvision eval ${GLANCE_VALIDATION_DIR}/${ds} ${_sim}
                     --min-card-accuracy 0.95 --min-suit-accuracy 0.99 --max-incorrect 0
                     --min-empty-rejection 1.0)
  endforeach()
  add_test(NAME cardvision_independent_v1
           COMMAND glance-cardvision eval ${GLANCE_VALIDATION_DIR}/independent_v1 ${_sim}
                   --min-card-accuracy 0.80 --min-suit-accuracy 0.99 --max-incorrect 0
                   --min-empty-rejection 1.0)
  # Calibration = a real-client crop set in a font we have no rank templates
  # for: suits must be perfect and nothing wrong may be accepted.
  add_test(NAME cardvision_calibration_sample_001
           COMMAND glance-cardvision eval ${GLANCE_VALIDATION_DIR}/datasets/calibration_sample_001
                   --suits ${GLANCE_CV_DIR}/suits_calibration --ranks ${GLANCE_CV_DIR}/ranks_simulator
                   --profile calibration --min-suit-accuracy 1.0 --max-incorrect 0)
endif()

# Qt6 desktop admin app (glance/app): a client of the HTTP API that links only
# QtWidgets + QtNetwork (no OpenCV, no glance_core). Same optional pattern as
# OCR/X11 above: built when Qt6 is found, skipped with a STATUS line otherwise.
# glance/app/CMakeLists.txt also builds standalone (cmake -S glance/app).
option(GLANCE_APP "build the Qt admin app (glance-admin, needs Qt6 Widgets + Network)" ON)
if(GLANCE_APP)
  find_package(Qt6 QUIET COMPONENTS Widgets Network)
  if(Qt6_FOUND AND Qt6Widgets_FOUND AND Qt6Network_FOUND)
    message(STATUS "glance: Qt ${Qt6_VERSION} found, building glance-admin")
    add_subdirectory(app)
  else()
    message(STATUS "glance: no Qt6 Widgets/Network, skipping glance-admin (install qt6-base-dev)")
  endif()
endif()



# Image preprocessing + reference-region card detector helpers (#9).
# preprocessing.cpp / reference_region.cpp / card_detector.cpp are compiled into
# glance_core (above); this is their unit test, registered in the default ctest
# so CI builds and runs it on every platform (the old GLANCE_OFFLINE_IMAGE_TESTS
# option kept it out of CI entirely).
add_executable(glance-image-helpers-selftest tools/image_helpers_selftest.cpp)
target_link_libraries(glance-image-helpers-selftest PRIVATE glance_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(glance-image-helpers-selftest PRIVATE -Wall -Wextra)
endif()
add_test(NAME image_helpers_selftest COMMAND glance-image-helpers-selftest)
