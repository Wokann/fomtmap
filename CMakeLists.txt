cmake_minimum_required(VERSION 3.21)
project(fomtmap VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()
option(FOMTMAP_QT5 "Build with Qt 5.15 for Windows 7" OFF)
if(FOMTMAP_QT5)
    find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets)
    set(qt Qt5)
    add_compile_definitions(QT_DISABLE_DEPRECATED_BEFORE=0x050F00)
    if(WIN32)
        add_compile_definitions(WINVER=0x0601 _WIN32_WINNT=0x0601)
    endif()
else()
    find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)
    set(qt Qt6)
endif()
add_library(editor STATIC
    src/gamenames.cpp src/gamenames.h
    src/fieldtable.cpp src/fieldtable.h src/preferences.h
    src/project.cpp src/project.h src/scriptformat.h src/mapsources.cpp src/mapsources.h
    src/scenes.cpp src/scenes.h src/doors.cpp
    src/sourceedit.cpp src/sourceedit.h
    src/canvas.cpp src/canvas.h
    src/editor.cpp src/editor.h src/menus.cpp
    src/fielditems.cpp src/workflows.cpp src/registration.cpp src/manage.cpp
    src/actors.cpp src/actors.h
    src/mapextras.cpp src/mapextras.h src/mapdialogs.cpp
    src/scheduleroute.cpp src/scheduleroute.h src/npcschedule.cpp src/timeline.cpp src/routeeditor.cpp src/routeplayer.cpp src/routeplayer.h
    src/language.cpp src/language.h
)
target_include_directories(editor PUBLIC src)
target_link_libraries(editor PUBLIC ${qt}::Widgets)
add_executable(fomtmap WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(fomtmap PRIVATE editor)
file(GLOB catalogs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/language/*.*.json")
function(copy_catalogs target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/language"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${catalogs} "$<TARGET_FILE_DIR:${target}>/language"
        VERBATIM)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${catalogs}")
endfunction()
copy_catalogs(fomtmap)
install(FILES ${catalogs} DESTINATION bin/language)
get_target_property(coreType ${qt}::Core TYPE)
if(MINGW AND FOMTMAP_QT5 AND coreType STREQUAL "SHARED_LIBRARY" AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(tools/win7/package.cmake)
endif()
if(WIN32 AND NOT FOMTMAP_QT5 AND coreType STREQUAL "STATIC_LIBRARY")
    qt_import_plugins(fomtmap NO_DEFAULT INCLUDE Qt6::QWindowsIntegrationPlugin Qt6::QModernWindowsStylePlugin)
    set(qm "${Qt6_DIR}/../../../share/qt6/translations" CACHE PATH "Qt translations")
    qt_add_resources(fomtmap qtbase_i18n PREFIX "/qtbase" BASE "${qm}" FILES
        "${qm}/qtbase_de.qm" "${qm}/qtbase_ja.qm" "${qm}/qtbase_zh_CN.qm")
endif()
install(TARGETS fomtmap BUNDLE DESTINATION . RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    find_package(${qt} REQUIRED COMPONENTS Test)
    add_executable(project_test tests/project_test.cpp)
    target_include_directories(project_test PRIVATE src)
    target_link_libraries(project_test PRIVATE editor)
    add_executable(editor_test tests/editor_test.cpp)
    # Both executables share one runtime directory. Only one target stages translations.
    add_dependencies(editor_test fomtmap)
    target_link_libraries(editor_test PRIVATE editor ${qt}::Test)
    set(FOMT_SOURCE "$ENV{FOMT_SOURCE}" CACHE PATH "Read-only FoMT game source for integration tests")
    add_executable(resources_test tests/resources_test.cpp)
    target_link_libraries(resources_test PRIVATE editor)
    if(FOMT_SOURCE AND IS_DIRECTORY "${FOMT_SOURCE}/src")
        add_test(NAME resources COMMAND resources_test "${FOMT_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
        add_test(NAME project COMMAND project_test "${FOMT_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
        add_test(NAME editor COMMAND editor_test)
        set_tests_properties(editor project PROPERTIES TIMEOUT 180)
        set(platform offscreen)
        if(WIN32 AND FOMTMAP_QT5)
            # Qt 5.15's offscreen plugin crashes when showing confirmation dialogs.
            set(platform windows)
        endif()
        set_tests_properties(editor PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=${platform};FOMT_SOURCE=${FOMT_SOURCE}")
    else()
        add_test(NAME catalogs COMMAND editor_test utf8Settings externalLanguages customLanguageMenu mapScopes)
        set_tests_properties(catalogs PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    endif()
endif()
