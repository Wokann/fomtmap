cmake_minimum_required(VERSION 3.21)
project(fomtmap VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)
add_library(editor STATIC
    src/gamenames.cpp src/gamenames.h
    src/fieldtable.cpp src/fieldtable.h src/preferences.h
    src/project.cpp src/project.h src/scriptformat.h
    src/scenes.cpp src/scenes.h
    src/sourceedit.cpp src/sourceedit.h
    src/canvas.cpp src/canvas.h
    src/editor.cpp src/editor.h src/menus.cpp
    src/fielditems.cpp src/workflows.cpp src/registration.cpp src/manage.cpp
    src/actors.cpp src/actors.h
    src/scheduleroute.cpp src/scheduleroute.h src/routeeditor.cpp src/routeplayer.cpp src/routeplayer.h
    src/language.cpp src/language.h
)
target_include_directories(editor PUBLIC src)
target_link_libraries(editor PUBLIC Qt6::Widgets)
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
get_target_property(coreType Qt6::Core TYPE)
if(WIN32 AND coreType STREQUAL "STATIC_LIBRARY")
    qt_import_plugins(fomtmap NO_DEFAULT INCLUDE Qt6::QWindowsIntegrationPlugin Qt6::QModernWindowsStylePlugin)
    set(qm "${Qt6_DIR}/../../../share/qt6/translations" CACHE PATH "Qt translations")
    qt_add_resources(fomtmap qtbase_i18n PREFIX "/qtbase" BASE "${qm}" FILES
        "${qm}/qtbase_de.qm" "${qm}/qtbase_ja.qm" "${qm}/qtbase_zh_CN.qm")
endif()
install(TARGETS fomtmap BUNDLE DESTINATION . RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(project_test tests/project_test.cpp src/project.cpp src/scenes.cpp)
    target_include_directories(project_test PRIVATE src)
    target_link_libraries(project_test PRIVATE Qt6::Core Qt6::Gui)
    add_executable(editor_test tests/editor_test.cpp)
    copy_catalogs(editor_test)
    target_link_libraries(editor_test PRIVATE editor Qt6::Test)
    set(FOMT_SOURCE "$ENV{FOMT_SOURCE}" CACHE PATH "Read-only FoMT game source for integration tests")
    if(FOMT_SOURCE AND EXISTS "${FOMT_SOURCE}/src/map_data.cc")
        add_test(NAME project COMMAND project_test "${FOMT_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
        add_test(NAME editor COMMAND editor_test)
        set_tests_properties(editor project PROPERTIES TIMEOUT 180)
        set_tests_properties(editor PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;FOMT_SOURCE=${FOMT_SOURCE}")
    else()
        add_test(NAME catalogs COMMAND editor_test externalLanguages customLanguageMenu mapScopes)
        set_tests_properties(catalogs PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
    endif()
endif()
