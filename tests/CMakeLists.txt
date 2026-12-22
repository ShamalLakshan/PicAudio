find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick)

find_package(GTest QUIET)
if(GTest_FOUND)
    set(GTEST_LIBRARIES GTest::gtest GTest::gtest_main)
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GTEST QUIET gtest gtest_main)
    endif()
endif()

if(NOT GTEST_FOUND AND NOT GTest_FOUND)
    message(WARNING "GoogleTest not found; skipping unit tests.")
    return()
endif()

add_executable(picaudio_tests
    test_queue_service.cpp
    test_theme_loader.cpp
    test_settings.cpp
    test_metadata_art.cpp
    test_desktop_integration.cpp
    test_plugin_manager.cpp
    test_audio_pipeline.cpp
    test_qml_components.cpp
    test_phase4_library.cpp
    test_tab_service.cpp
    test_phase6_ui.cpp
    test_peq_autoeq.cpp
)

target_include_directories(picaudio_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${GTEST_INCLUDE_DIRS}
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/adapters
    ${CMAKE_SOURCE_DIR}/adapters/ui_qt
    ${CMAKE_SOURCE_DIR}/adapters/ui_qt/theming
)

target_compile_definitions(picaudio_tests PRIVATE
    PICAUDIO_BUILD_DIR="${CMAKE_BINARY_DIR}"
)

target_link_libraries(picaudio_tests PRIVATE
    player_core
    ui_adapter
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    ${GTEST_LIBRARIES}
)

add_library(test_headless_plugin SHARED
    plugins/test_headless_plugin.c
)
target_compile_definitions(test_headless_plugin PRIVATE PICAUDIO_PLUGIN_BUILD)
target_link_libraries(test_headless_plugin PRIVATE picaudio_sdk)
set_target_properties(test_headless_plugin PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_headless"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_headless"
)

add_library(test_ui_theme_plugin SHARED
    plugins/test_ui_theme_plugin.c
)
target_compile_definitions(test_ui_theme_plugin PRIVATE PICAUDIO_PLUGIN_BUILD)
target_link_libraries(test_ui_theme_plugin PRIVATE picaudio_sdk)
set_target_properties(test_ui_theme_plugin PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_ui_theme"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_ui_theme"
)

add_library(test_panel_plugin SHARED
    plugins/test_panel_plugin.c
)
target_compile_definitions(test_panel_plugin PRIVATE PICAUDIO_PLUGIN_BUILD)
target_link_libraries(test_panel_plugin PRIVATE picaudio_sdk)
set_target_properties(test_panel_plugin PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_panel"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_plugins/test_panel"
)

add_dependencies(picaudio_tests test_headless_plugin test_ui_theme_plugin test_panel_plugin)

include(CTest)
add_test(NAME PicAudioUnitTests COMMAND picaudio_tests)
add_test(NAME PicAudioBinaryQmlValidation COMMAND PicAudio --check-qml)
set_tests_properties(PicAudioBinaryQmlValidation PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
