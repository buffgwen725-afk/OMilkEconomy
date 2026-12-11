# SPDX-License-Identifier: GPL-3.0-or-later
# OMilkEconomy - F9 guards / integrations / alerts / persistence / engine / tick / doses / OMania VM bridge.
# Single DLL for AE + VR (and SE, which shares the multi-target ABI) via
# CommonLibSSE-NG's dynamic runtime detection. No gameplay logic, no assets.
cmake_minimum_required(VERSION 3.21)

project(
  OMilkEconomy
  VERSION 0.0.1
  DESCRIPTION "OStim-only alternative to Milk Mod Economy (SKSE plugin skeleton)"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# CommonLibSSE-NG is pinned to the clean v17.0.0 tag so the signed prebuilt
# bundle can be fetched instead of compiling ~16 min of engine symbols.
set(BUILD_TESTS OFF CACHE BOOL "Disable CommonLibSSE tests" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "Skyrim SE runtime" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "Skyrim AE 1.6.x runtime" FORCE)
set(ENABLE_SKYRIM_VR ON CACHE BOOL "Skyrim VR runtime" FORCE)
set(COMMONLIB_ENABLE_IPO OFF CACHE BOOL "Avoid /GL in the F2 validation build" FORCE)
# The pinned prebuilt was built with MSVC 19.52; this machine has 19.51, so the
# resolver correctly rejects it. Build CommonLib from source instead.
set(COMMONLIB_PREBUILT OFF CACHE BOOL "Use the pinned prebuilt CommonLibSSE" FORCE)

add_subdirectory(
  "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG"
  "${CMAKE_CURRENT_BINARY_DIR}/CommonLibSSE"
  EXCLUDE_FROM_ALL
)

# In the prebuilt path CommonLibSSE's own CMakeLists includes this helper; in
# the source-build path it does not, so include it here for both cases.
include("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake")

find_package(nlohmann_json CONFIG REQUIRED)

set(OME_SOURCES
  src/main.cpp
  src/Config.cpp
  src/Locale.cpp
  src/Events.cpp
  src/Engine.cpp
  src/Driver.cpp
  src/Guards.cpp
  src/Integrations.cpp
  src/Lifecycle.cpp
  src/Notifications.cpp
  src/OMania.cpp
  src/OStim.cpp
  src/Papyrus.cpp
  src/Pregnancy.cpp
  src/State.cpp
  include/OME/Config.h
  include/OME/Locale.h
  include/OME/Events.h
  include/OME/Engine.h
  include/OME/Driver.h
  include/OME/Guards.h
  include/OME/Integrations.h
  include/OME/Notifications.h
  include/OME/OMania.h
  include/OME/OStim.h
  include/OME/Papyrus.h
  include/OME/Pregnancy.h
  include/OME/Fluid.h
  include/OME/State.h
  src/PCH.h
)

# add_commonlibsse_plugin generates SKSEPlugin_Version + SKSEPlugin_Query with
# Address Library version independence; our source adds SKSEPlugin_Load only.
add_commonlibsse_plugin(${PROJECT_NAME}
  NAME OMilkEconomy
  AUTHOR "OMilkEconomy contributors"
  EMAIL ""
  VERSION ${PROJECT_VERSION}
  MINIMUM_SKSE_VERSION 2.0.0
  USE_ADDRESS_LIBRARY
  SOURCES ${OME_SOURCES}
)

target_include_directories(${PROJECT_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  nlohmann_json::nlohmann_json
)

set_target_properties(${PROJECT_NAME} PROPERTIES
  OUTPUT_NAME "OMilkEconomy"
  PREFIX ""
  SUFFIX ".dll"
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
