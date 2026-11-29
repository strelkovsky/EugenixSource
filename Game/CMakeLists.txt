add_library(EugenixGame MODULE GameModule.cpp DemoScene.cpp EntityClasses.cpp)
target_link_libraries(EugenixGame PRIVATE EugenixScene EugenixResources)
set_target_properties(EugenixGame PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

add_library(EugenixGameLoader STATIC GameModuleLoader.cpp)
target_include_directories(EugenixGameLoader PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(EugenixGameLoader PUBLIC EugenixPlatform)
target_compile_definitions(EugenixGameLoader PRIVATE
    EUGENIX_GAME_MODULE_NAME="$<TARGET_FILE_NAME:EugenixGame>")
add_dependencies(EugenixGameLoader EugenixGame)

add_executable(Eugenix main.cpp)
set_target_properties(Eugenix PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
target_link_libraries(Eugenix PRIVATE EugenixVulkan EugenixGameLoader EugenixFileSystem EugenixInput EugenixAudio)

add_custom_target(EugenixAssets
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Eugenix>/Assets/Levels"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Eugenix>/Assets/Sounds"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/Assets/checker.png"
        "${PROJECT_SOURCE_DIR}/Assets/checker_normal.png"
        "${PROJECT_SOURCE_DIR}/Assets/checker_specular.png"
        "${PROJECT_SOURCE_DIR}/Assets/checker_roughness.png"
        "${PROJECT_SOURCE_DIR}/Assets/checker_metallic.png"
        "${PROJECT_SOURCE_DIR}/Assets/checker_ao.png"
        "${PROJECT_SOURCE_DIR}/Assets/demo_beacon.glb"
        "${PROJECT_SOURCE_DIR}/Assets/studio.hdr"
        "$<TARGET_FILE_DIR:Eugenix>/Assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/Assets/Levels/showcase.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/showcase_floor.gltf"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/door_demo.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/movement_demo.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/animation_demo.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/latch_mechanism.gltf"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/movement_course.gltf"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/transition_start.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/transition_exit.json"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/door_button.gltf"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/door_panel.gltf"
        "${PROJECT_SOURCE_DIR}/Assets/Levels/pressure_plate.gltf"
        "$<TARGET_FILE_DIR:Eugenix>/Assets/Levels"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_SOURCE_DIR}/Assets/Sounds/button_click.wav"
        "${PROJECT_SOURCE_DIR}/Assets/Sounds/door_motor.wav"
        "${PROJECT_SOURCE_DIR}/Assets/Sounds/room_hum.wav"
        "$<TARGET_FILE_DIR:Eugenix>/Assets/Sounds"
    VERBATIM)
add_dependencies(Eugenix EugenixAssets)
