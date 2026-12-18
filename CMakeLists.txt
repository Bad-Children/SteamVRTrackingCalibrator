cmake_minimum_required(VERSION 3.24)

project(SteamVRTrackingCalibrator VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# Directory layout
#   src/config       JSON profile, persistence, tunable gain input settings
#   src/logic        pure pose math + runtime filtering
#   src/ui           SteamVR Dashboard overlay (Dear ImGui + D3D11)
#   src/drivers      active PICO -> SteamVR middleware driver
#   src/experimental rejected/optional OpenVR proxy & OpenXR layer assets
#   tests            unit / ABI / manual diagnostic tools
#   tools            asset generators (icons)
#   docs             categorized project documentation
#   scripts          runner / driver management / packaging helpers
#   config/defaults  pristine editable configuration templates
#   resources        vendored SDKs, third-party code, brand assets
#   state            backups and verification evidence (not required to run)
#   build/native     generated CMake/MSVC files (disposable)
#   build/Release    clean runnable output + runtime data
# ---------------------------------------------------------------------------
set(SVT_RESOURCES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources" CACHE PATH
    "Vendored SDKs, third-party libraries and brand assets")
set(SVT_RELEASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/Release" CACHE PATH
    "Clean runnable output directory (build/Release)")
set(SVT_DATA_DIR "${SVT_RELEASE_DIR}/data" CACHE PATH
    "Writable runtime profiles, logs and gain_input.json")
option(SVT_BUILD_PICO_PROXY_DRIVER "Build the PICO -> SteamVR middleware driver" ON)

# Keep import libraries, .exp and other compiler intermediates out of Release.
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

function(svt_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /EHsc)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Logic: pure C++ pose math and runtime filtering, independent of UI/platform.
add_library(svt_logic STATIC src/logic/src/pose_transform.cpp)
target_include_directories(svt_logic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/logic/include")
target_compile_features(svt_logic PUBLIC cxx_std_20)
svt_warnings(svt_logic)

# ---------------------------------------------------------------------------
# Config: profile schema/JSON/atomic store and editable UI input settings.
add_library(svt_config STATIC
    src/config/src/profile.cpp
    src/config/src/profile_store.cpp
    src/config/src/gain_input_config.cpp
)
target_include_directories(svt_config PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/config/include")
target_include_directories(svt_config PRIVATE "${SVT_RESOURCES_DIR}/third_party/nlohmann-json-3.12.0")
target_link_libraries(svt_config PUBLIC svt_logic)
target_compile_definitions(svt_config PRIVATE
    "SVT_DEFAULT_CONFIG_PATH=\"${SVT_DATA_DIR}/active_profile.json\""
)
svt_warnings(svt_config)

# RuntimeFilter is a header-only logic layer between config and runtime modules.
add_library(svt_runtime INTERFACE)
target_include_directories(svt_runtime INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/logic/include")
target_link_libraries(svt_runtime INTERFACE svt_config svt_logic)

# ---------------------------------------------------------------------------
# Active driver: PICO Connect -> untouched original DLL -> our pose filter -> SteamVR.
if(WIN32)
    set(SVT_PICO_ORIGINAL_DLL "D:/Program Files/PICO Connect/openvr_driver/bin/win64/driver_pico.dll"
        CACHE FILEPATH "Original, unmodified PICO OpenVR driver DLL loaded as backend")
    set(SVT_PICO_PROXY_DIR "${SVT_RELEASE_DIR}/pico_proxy_driver")
    add_library(svt_pico_proxy_driver SHARED
        src/drivers/pico_proxy/pico_proxy_driver.cpp
        src/drivers/pico_proxy/pico_proxy_driver.def
    )
    set_target_properties(svt_pico_proxy_driver PROPERTIES
        OUTPUT_NAME "driver_pico"
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${SVT_PICO_PROXY_DIR}/bin/win64"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${SVT_PICO_PROXY_DIR}/bin/win64"
    )
    target_include_directories(svt_pico_proxy_driver PRIVATE "${SVT_RESOURCES_DIR}/sdk/openvr/headers")
    target_compile_definitions(svt_pico_proxy_driver PRIVATE
        "SVT_PICO_DEFAULT_ORIGINAL_DLL=\"${SVT_PICO_ORIGINAL_DLL}\""
    )
    target_link_libraries(svt_pico_proxy_driver PRIVATE svt_runtime)
    svt_warnings(svt_pico_proxy_driver)
    add_custom_command(TARGET svt_pico_proxy_driver POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SVT_PICO_PROXY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/src/drivers/pico_proxy/driver.vrdrivermanifest"
            "${SVT_PICO_PROXY_DIR}/driver.vrdrivermanifest"
        COMMENT "Preparing project-local PICO proxy driver directory"
    )
endif()

# ---------------------------------------------------------------------------
# UI: SteamVR Dashboard overlay. Branding is embedded through app.rc.
if(WIN32)
    set(IMGUI_DIR "${SVT_RESOURCES_DIR}/third_party/imgui")
    set(OPENVR_DIR "${SVT_RESOURCES_DIR}/sdk/openvr")
    add_executable(svt_overlay
        src/ui/overlay/main.cpp
        src/ui/overlay/app.rc
        "${IMGUI_DIR}/imgui.cpp"
        "${IMGUI_DIR}/imgui_draw.cpp"
        "${IMGUI_DIR}/imgui_tables.cpp"
        "${IMGUI_DIR}/imgui_widgets.cpp"
        "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
    )
    target_include_directories(svt_overlay PRIVATE
        "${IMGUI_DIR}"
        "${IMGUI_DIR}/backends"
        "${OPENVR_DIR}/headers"
    )
    target_compile_definitions(svt_overlay PRIVATE UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(svt_overlay PRIVATE /utf-8 /W3 /permissive-)
    endif()
    target_link_libraries(svt_overlay PRIVATE
        svt_config
        "${OPENVR_DIR}/lib/win64/openvr_api.lib"
        d3d11 dxgi
    )
    set_target_properties(svt_overlay PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${SVT_RELEASE_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${SVT_RELEASE_DIR}"
    )
    add_custom_command(TARGET svt_overlay POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENVR_DIR}/bin/win64/openvr_api.dll"
            "${SVT_RELEASE_DIR}/openvr_api.dll"
        COMMENT "Copying genuine OpenVR client DLL beside overlay"
    )

    # The compiled build\Release directory is a complete runnable package:
    # canonical installer/start/uninstall scripts and the runtime README live
    # in src/packaging and are staged here after every build. `release/` in the
    # repository is the committed copy of this exact layout.
    add_custom_target(svt_stage_runtime ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SVT_RELEASE_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/README.txt"
            "${SVT_RELEASE_DIR}/README.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/install.cmd"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/install.ps1"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/register.ps1"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/start.cmd"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/start.ps1"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/uninstall.cmd"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/packaging/uninstall.ps1"
            "${SVT_RELEASE_DIR}/"
        DEPENDS svt_overlay svt_pico_proxy_driver
        COMMENT "Staging runtime installer scripts and README into build/Release"
        VERBATIM
    )
endif()
