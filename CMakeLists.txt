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
    src/fieldtable.cpp src/fieldtable.h
    src/actors.cpp src/actors.h src/scheduledate.h src/scheduleroute.cpp src/scheduleroute.h src/routeplayer.cpp src/routeplayer.h
    src/registration.cpp src/preferences.h
    src/scriptformat.h
    src/project.cpp src/project.h
    src/scenes.cpp src/scenes.h
    src/sourceedit.cpp src/sourceedit.h
    src/canvas.cpp src/canvas.h
    src/editor.cpp src/editor.h
    src/language.cpp src/language.h
)
target_include_directories(editor PUBLIC src)
target_link_libraries(editor PUBLIC Qt6::Widgets)
qt_add_resources(editor translations PREFIX "/" FILES i18n/messages.tsv)
add_executable(fomtmap WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(fomtmap PRIVATE editor)
install(TARGETS fomtmap BUNDLE DESTINATION . RUNTIME DESTINATION bin)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(project_test tests/project_test.cpp src/project.cpp src/scenes.cpp)
    target_include_directories(project_test PRIVATE src)
    target_link_libraries(project_test PRIVATE Qt6::Core Qt6::Gui)
    add_executable(editor_test tests/editor_test.cpp)
    target_link_libraries(editor_test PRIVATE editor Qt6::Test)
    set(FOMT_SOURCE "$ENV{FOMT_SOURCE}" CACHE PATH "Read-only FoMT game source for integration tests")
    if(FOMT_SOURCE AND EXISTS "${FOMT_SOURCE}/src/map_data.cc")
        add_test(NAME project COMMAND project_test "${FOMT_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
        add_test(NAME editor COMMAND editor_test)
        set_tests_properties(editor project PROPERTIES TIMEOUT 180)
        set_tests_properties(editor PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;FOMT_SOURCE=${FOMT_SOURCE}")
    endif()
endif()
