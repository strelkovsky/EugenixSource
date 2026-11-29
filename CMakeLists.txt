cmake_minimum_required(VERSION 3.25)
project(Eugenix VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EUGENIX_BUILD_APP "Build the SDL application" ON)
include(CTest)

add_library(EugenixCore STATIC
    Engine/Core/Application.cpp
    Engine/Core/Log.cpp
    Engine/Core/SceneSimulation.cpp
    Engine/Debug/DebugConsole.cpp)
target_include_directories(EugenixCore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
target_compile_features(EugenixCore PUBLIC cxx_std_23)
add_library(EugenixRHI INTERFACE)
target_include_directories(EugenixRHI INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
target_compile_features(EugenixRHI INTERFACE cxx_std_23)

add_library(EugenixFileIO STATIC Engine/FileSystem/FileIO.cpp)
target_include_directories(EugenixFileIO PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
set_target_properties(EugenixFileIO PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
add_library(EugenixFileSystem SHARED Engine/FileSystem/FileSystem.cpp)
target_include_directories(EugenixFileSystem PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
target_compile_definitions(EugenixFileSystem PRIVATE EUGENIX_FILESYSTEM_BUILD)
target_link_libraries(EugenixFileSystem PRIVATE EugenixFileIO)
set_target_properties(EugenixFileSystem PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
add_library(EugenixAudioMixer STATIC Engine/Audio/SpatialMixer.cpp)
target_include_directories(EugenixAudioMixer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)

if(EUGENIX_BUILD_APP OR BUILD_TESTING)
    include(FetchContent)
    FetchContent_Declare(stb
        URL https://codeload.github.com/nothings/stb/tar.gz/6b5799bae8a1fe3792691ef4b72ae26434c3e799
        URL_HASH SHA256=87e9ecd2d2e0cb8fa35bf5a93ea6ca3999595ea4f0a4738ed1aac0a34cbd4da9
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(stb)
    FetchContent_Declare(cgltf
        URL https://codeload.github.com/jkuhlmann/cgltf/tar.gz/refs/tags/v1.15
        URL_HASH SHA256=84e352092e5cd6aab7f66de62ddb66beb5e6f18d412ca9d12950d7a55bfef25a
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(cgltf)
    add_library(EugenixResources STATIC
        Engine/Resources/GltfLoader.cpp
        Engine/Resources/ImageLoader.cpp
        Engine/Resources/ResourceCache.cpp
        Engine/Resources/SkeletalAnimation.cpp)
    target_include_directories(EugenixResources SYSTEM PRIVATE "${stb_SOURCE_DIR}" "${cgltf_SOURCE_DIR}")
    target_link_libraries(EugenixResources PUBLIC EugenixRHI PRIVATE EugenixFileIO)

    FetchContent_Declare(nlohmann_json
        URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
        URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
    add_library(EugenixPhysics STATIC
        Engine/Physics/CollisionWorld.cpp
        Engine/Physics/CharacterMovement.cpp)
    target_include_directories(EugenixPhysics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
    add_library(EugenixScene STATIC
        Engine/Scene/LevelLoader.cpp
        Engine/Scene/LevelTransform.cpp
        Engine/Scene/LevelScene.cpp
        Engine/Scene/LevelAudio.cpp
        Engine/Scene/LevelAnimation.cpp
        Engine/Scene/LevelSession.cpp
        Engine/Scene/LevelViewport.cpp
        Engine/Scene/SceneCameraController.cpp
        Engine/Scene/SceneLighting.cpp)
    target_link_libraries(EugenixScene PUBLIC EugenixRHI EugenixPhysics PRIVATE EugenixResources EugenixFileIO nlohmann_json::nlohmann_json)
endif()

if(EUGENIX_BUILD_APP)
    find_package(SDL3 3.2 CONFIG QUIET)
    if(NOT SDL3_FOUND)
        set(SDL_SHARED OFF CACHE BOOL "Build SDL shared library" FORCE)
        set(SDL_STATIC ON CACHE BOOL "Build SDL static library" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build SDL test library" FORCE)
        FetchContent_Declare(SDL3
            URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.10/SDL3-3.2.10.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(SDL3)
    endif()
    add_library(EugenixPlatform STATIC Engine/Platform/SDLPlatform.cpp)
    target_link_libraries(EugenixPlatform PUBLIC EugenixCore SDL3::SDL3)
    add_library(EugenixAudio STATIC Engine/Audio/SDLAudioSystem.cpp)
    target_link_libraries(EugenixAudio PUBLIC EugenixAudioMixer EugenixPlatform PRIVATE EugenixFileIO)
    FetchContent_Declare(imgui
        URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b
        URL_HASH SHA256=8e1bbc76c71d74fef2fb85db7e7ca8eba13d6a86623c54992b60162db554ffdb
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(imgui)
    add_library(EugenixImGui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp")
    target_include_directories(EugenixImGui SYSTEM PUBLIC "${imgui_SOURCE_DIR}")
    target_link_libraries(EugenixImGui PRIVATE SDL3::SDL3)
    add_library(EugenixTools STATIC Engine/Debug/ImGuiTools.cpp)
    target_link_libraries(EugenixTools PUBLIC EugenixPlatform EugenixImGui)
    add_library(EugenixInput STATIC Engine/Input/SDLInputSystem.cpp)
    target_link_libraries(EugenixInput PUBLIC EugenixPlatform EugenixTools)
    find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)
    foreach(SHADER IN ITEMS triangle.vert triangle.frag mesh.vert mesh.frag shadow.vert
                            point_shadow.vert light_marker.vert light_marker.frag fullscreen.vert
                            bloom_extract.frag bloom_blur.frag bloom_composite.frag exposure_meter.frag
                            ibl_prefilter.frag skybox.vert skybox.frag scene_depth.vert
                            ssao.vert ssao.frag ssao_filter.frag ssr.vert ssr.frag
                            debug_overlay.vert debug_overlay.frag imgui.vert imgui.frag)
        string(REPLACE "." "_" SHADER_NAME "${SHADER}")
        set(SPIRV_FILE "${CMAKE_CURRENT_BINARY_DIR}/generated/${SHADER}.spv")
        set(HEADER_FILE "${CMAKE_CURRENT_BINARY_DIR}/generated/${SHADER_NAME}.hpp")
        set(SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${SHADER}")
        if(SHADER STREQUAL "mesh.frag" OR SHADER STREQUAL "point_shadow.vert")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/point_shadow.glsl")
        endif()
        if(SHADER STREQUAL "mesh.frag" OR SHADER STREQUAL "ibl_prefilter.frag" OR
           SHADER STREQUAL "ssr.frag")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/ibl_atlas.glsl")
        endif()
        if(SHADER STREQUAL "mesh.frag" OR SHADER STREQUAL "ibl_prefilter.frag" OR
           SHADER STREQUAL "skybox.frag" OR SHADER STREQUAL "ssr.frag")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/environment.glsl")
        endif()
        if(SHADER STREQUAL "mesh.vert" OR SHADER STREQUAL "scene_depth.vert")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/scene_position.glsl")
        endif()
        if(SHADER STREQUAL "ssao.frag" OR SHADER STREQUAL "ssao_filter.frag")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/ssao_depth.glsl")
        endif()
        if(SHADER STREQUAL "mesh.frag" OR SHADER STREQUAL "ssr.frag")
            list(APPEND SHADER_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/reflection_surface.glsl")
        endif()
        add_custom_command(OUTPUT "${HEADER_FILE}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
            COMMAND Vulkan::glslc --target-env=vulkan1.3 "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${SHADER}" -o "${SPIRV_FILE}"
            COMMAND ${CMAKE_COMMAND} "-DINPUT=${SPIRV_FILE}" "-DOUTPUT=${HEADER_FILE}" "-DNAME=${SHADER_NAME}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
            DEPENDS ${SHADER_DEPENDS} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake" Vulkan::glslc
            BYPRODUCTS "${SPIRV_FILE}" VERBATIM)
        list(APPEND EUGENIX_SHADER_HEADERS "${HEADER_FILE}")
    endforeach()
    add_library(EugenixVulkan STATIC
        Engine/Graphics/DebugOverlay.cpp
        Engine/Graphics/ImGuiRenderer.cpp
        Engine/Graphics/Vulkan/VulkanBackend.cpp
        Engine/Graphics/Vulkan/VulkanRenderer.cpp
        ${EUGENIX_SHADER_HEADERS})
    target_include_directories(EugenixVulkan PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(EugenixVulkan PUBLIC EugenixPlatform EugenixRHI Vulkan::Vulkan
        PRIVATE EugenixTools)
    set_target_properties(EugenixResources EugenixPhysics EugenixScene PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    add_subdirectory(Game)
endif()

if(BUILD_TESTING)
    add_executable(EugenixCoreTests Tests/CoreTests.cpp)
    target_link_libraries(EugenixCoreTests PRIVATE EugenixCore EugenixRHI EugenixAudioMixer)
    add_test(NAME EugenixCoreTests COMMAND EugenixCoreTests)
    add_executable(EugenixFileSystemTests Tests/FileSystemTests.cpp)
    target_link_libraries(EugenixFileSystemTests PRIVATE EugenixFileSystem EugenixFileIO)
    add_test(NAME EugenixFileSystemTests COMMAND EugenixFileSystemTests
        "${CMAKE_CURRENT_BINARY_DIR}/Testing/filesystem")
    add_executable(EugenixGltfTests Tests/GltfTests.cpp)
    target_link_libraries(EugenixGltfTests PRIVATE EugenixResources)
    add_test(NAME EugenixGltfTests COMMAND EugenixGltfTests "${CMAKE_CURRENT_SOURCE_DIR}/Assets/demo_beacon.glb")
    add_executable(EugenixLevelEntityTests Tests/LevelEntityTests.cpp Game/EntityClasses.cpp)
    target_include_directories(EugenixLevelEntityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Game")
    target_link_libraries(EugenixLevelEntityTests PRIVATE
        EugenixScene EugenixCore EugenixFileIO EugenixAudioMixer nlohmann_json::nlohmann_json)
    add_test(NAME EugenixLevelEntityTests COMMAND EugenixLevelEntityTests
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Levels/door_demo.json"
        "${CMAKE_CURRENT_BINARY_DIR}/Testing/entities")
    add_test(NAME EugenixMovementDemoTests COMMAND EugenixLevelEntityTests --movement
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Levels/movement_demo.json")
    add_test(NAME EugenixAnimationDemoTests COMMAND EugenixLevelEntityTests --animation
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Levels/animation_demo.json"
        "${CMAKE_CURRENT_BINARY_DIR}/Testing/animation-session.json")
endif()

option(EUGENIX_VULKAN_SMOKE_TEST "Enable Vulkan integration test (requires a display and Vulkan 1.3 GPU)" OFF)
if(BUILD_TESTING AND EUGENIX_BUILD_APP AND EUGENIX_VULKAN_SMOKE_TEST)
    add_executable(EugenixVulkanSmoke Tests/VulkanSmoke.cpp)
    target_link_libraries(EugenixVulkanSmoke PRIVATE
        EugenixVulkan EugenixGameLoader EugenixFileSystem EugenixInput EugenixResources EugenixAudio)
    add_dependencies(EugenixVulkanSmoke EugenixAssets)
    target_include_directories(EugenixVulkanSmoke PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    add_test(NAME EugenixVulkanSmoke COMMAND EugenixVulkanSmoke)
    add_test(NAME EugenixVulkanCubeSmoke COMMAND EugenixVulkanSmoke --cube)
    add_test(NAME EugenixVulkanLevelSmoke COMMAND EugenixVulkanSmoke --level assets:/Levels/showcase.json)
    add_test(NAME EugenixVulkanDoorDemoSmoke COMMAND EugenixVulkanSmoke --level assets:/Levels/door_demo.json)
    add_test(NAME EugenixVulkanMovementDemoSmoke COMMAND EugenixVulkanSmoke --level assets:/Levels/movement_demo.json)
    add_test(NAME EugenixVulkanAnimationDemoSmoke COMMAND EugenixVulkanSmoke --level assets:/Levels/animation_demo.json)
    add_test(NAME EugenixVulkanLevelTransitionSmoke COMMAND EugenixVulkanSmoke --level assets:/Levels/transition_start.json)
    set_tests_properties(EugenixVulkanLevelSmoke EugenixVulkanDoorDemoSmoke EugenixVulkanMovementDemoSmoke EugenixVulkanAnimationDemoSmoke EugenixVulkanLevelTransitionSmoke PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles")
    set_tests_properties(EugenixVulkanDoorDemoSmoke EugenixVulkanAnimationDemoSmoke EugenixVulkanLevelTransitionSmoke PROPERTIES
        ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
    set_tests_properties(EugenixVulkanSmoke EugenixVulkanCubeSmoke EugenixVulkanLevelSmoke EugenixVulkanDoorDemoSmoke EugenixVulkanMovementDemoSmoke EugenixVulkanAnimationDemoSmoke EugenixVulkanLevelTransitionSmoke PROPERTIES
        FAIL_REGULAR_EXPRESSION "Validation Error|SYNC-HAZARD")
endif()
