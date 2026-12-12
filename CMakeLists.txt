# SPDX-License-Identifier: GPL-3.0-or-later
# OMilkEconomy - F9 guards / integrations / alerts / persistence / engine / tick / doses.
# Single DLL for AE + VR (and SE, which shares the multi-target ABI) via
# CommonLibSSE-NG's dynamic runtime detection. No gameplay logic, no assets.
cmake_minimum_required(VERSION 3.21)

project(
  OMilkEconomy
  VERSION 1.0.0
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

# nifly reads FaceGen NIFs so the portrait worker can apply the game skeleton
# transforms before handing the mesh to Mesh Rendering Framework. Same static
# library and GPL-3.0 license as the MRF build.
set(BUILD_TESTING OFF CACHE BOOL "Disable nifly tests" FORCE)
add_subdirectory(extern/nifly EXCLUDE_FROM_ALL)

set(OME_SOURCES
  src/main.cpp
  src/Config.cpp
  src/Controller.cpp
  src/Locale.cpp
  src/Features.cpp
  src/Events.cpp
  src/Engine.cpp
  src/Extraction.cpp
  src/FluidForActor.cpp
  src/Info.cpp
  src/Quality.cpp
  src/Economy.cpp
  src/Market.cpp
  src/SunHelm.cpp
  src/Descriptions.cpp
  src/Arousal.cpp
  src/Animation.cpp
  src/AnimationBus.cpp
  src/AnimationPlayback.cpp
  src/Factions.cpp
  src/Fhu.cpp
  src/MilkVfx.cpp
  src/Morphs.cpp
  src/Conversion.cpp
  src/NpcSales.cpp
  src/Driver.cpp
  src/Dialogue.cpp
  src/Management.cpp
  src/Traits.cpp
  src/Bloodline.cpp
  src/NpcTree.cpp
  src/Portraits.cpp
  src/PortraitRender.cpp
  src/PortraitSettings.cpp
  src/LiveOutfit.cpp
  src/VanillaSkills.cpp
  src/MagelightUI.cpp
  src/Discomfort.cpp
  src/Withdrawal.cpp
  src/Consent.cpp
  src/DebugReport.cpp
  src/MilkSelf.cpp
    src/Guards.cpp
  src/Integrations.cpp
  src/Mcm.cpp
  src/HoldMenu.cpp
  src/Lifecycle.cpp
  src/Notifications.cpp
    src/OStim.cpp
  src/Papyrus.cpp
    src/Pregnancy.cpp
  src/State.cpp
  src/SettingsMenu.cpp
  src/Api.cpp
  src/Widgets.cpp
  src/Items.cpp
  include/OME/Config.h
  include/OME/Mcm.h
  include/OME/HoldMenu.h
  include/OME/AnimationBus.h
  include/OME/Locale.h
  include/OME/Events.h
  include/OME/Engine.h
  include/OME/FluidForActor.h
  include/OME/Info.h
  include/OME/Quality.h
  include/OME/Economy.h
  include/OME/SunHelm.h
  include/OME/Descriptions.h
  include/OME/Arousal.h
  include/OME/Animation.h
  include/OME/AnimationPlayback.h
  include/OME/Factions.h
  include/OME/MilkVfx.h
  include/OME/Conversion.h
  include/OME/NpcSales.h
  include/OME/Driver.h
  include/OME/Management.h
  include/OME/Traits.h
  include/OME/Bloodline.h
  include/OME/BloodlineNodes.h
  include/OME/NpcTree.h
  include/OME/Portraits.h
  include/OME/PortraitRender.h
  include/OME/PortraitSettings.h
  include/OME/LiveOutfit.h
  include/OME/VanillaSkills.h
  include/OME/Magelight.h
  include/OME/MagelightUI.h
  include/OME/Guards.h
  include/OME/Integrations.h
  include/OME/Notifications.h
    include/OME/OStim.h
  include/OME/Papyrus.h
  include/OME/Pregnancy.h
  include/OME/SettingsMenu.h
  include/OME/Widgets.h
  include/OME/Items.h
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

# nifly uses std::min/std::max; keep the Windows min/max macros out of the
# translation units that include both nifly and the SKSE/RE headers.
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX)

target_include_directories(${PROJECT_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  # SKSE Menu Framework stable API header (LGPL-2.1, header-only, resolved
  # dynamically at runtime; no link dependency).
  "${CMAKE_CURRENT_SOURCE_DIR}/extern/SKSEMenuFramework-API"
  # Magelight UI C++ API (optional at runtime; header-only).
  "${CMAKE_CURRENT_SOURCE_DIR}/extern/MagelightUI-API"
  # Prisma UI modder API (optional at runtime; header-only).
  "${CMAKE_CURRENT_SOURCE_DIR}/extern/PrismaUI-API"
  # Mesh Rendering Framework public API header (GPL-3.0, header-only). The
  # DLL is an optional runtime dependency resolved with GetModuleHandle.
  "${CMAKE_CURRENT_SOURCE_DIR}/extern/MeshRenderingFramework-API"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  nlohmann_json::nlohmann_json
  nifly
)

set_target_properties(${PROJECT_NAME} PROPERTIES
  OUTPUT_NAME "OMilkEconomy"
  PREFIX ""
  SUFFIX ".dll"
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)




