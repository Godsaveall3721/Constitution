cmake_minimum_required(VERSION 3.18)
project(Constitution VERSION 3.5 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(constitution_rules src/rules.cpp src/campaign.cpp)
target_include_directories(constitution_rules PUBLIC src)
find_package(EXPAT REQUIRED)
add_library(constitution_map_geometry src/map_geometry.cpp src/map_svg.c src/map_atlas.cpp)
target_include_directories(constitution_map_geometry PUBLIC src)
target_link_libraries(constitution_map_geometry PRIVATE EXPAT::EXPAT)
if(UNIX)
    target_link_libraries(constitution_map_geometry PRIVATE m)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(constitution_rules_test tests/rules_test.cpp)
    target_link_libraries(constitution_rules_test PRIVATE constitution_rules)
    add_test(NAME constitution_rules COMMAND constitution_rules_test)
    add_executable(constitution_campaign_test tests/campaign_test.cpp)
    target_link_libraries(constitution_campaign_test PRIVATE constitution_rules)
    add_test(NAME constitution_campaign COMMAND constitution_campaign_test)
    add_executable(constitution_map_geometry_test tests/map_geometry_test.cpp)
    target_link_libraries(constitution_map_geometry_test PRIVATE constitution_map_geometry)
    add_test(NAME constitution_map_geometry COMMAND constitution_map_geometry_test)
endif()

option(CONSTITUTION_BUILD_GUI "Build the Qt Widgets application" ON)
if(CONSTITUTION_BUILD_GUI)
    find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
    set(CMAKE_AUTORCC ON)

    set(federal_data "data/federal_union")
    set(republic_data "${federal_data}/member_states/the_republic")
    file(GLOB_RECURSE district_tables CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${federal_data}/administrative_districts/*.csv"
        "${republic_data}/administrative_districts/*.csv"
        "${republic_data}/electoral_districts/nation/region/*/Canton_Constituencies.csv"
    )
    file(GLOB_RECURSE reference_tables CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${federal_data}/reference_districts.csv" "${federal_data}/profile.csv")
    file(GLOB_RECURSE symbol_assets CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "assets/*.png")
    list(APPEND district_tables README.md "${federal_data}/nation.csv" "${republic_data}/nation.csv"
        data/procedures.json
        data/world_administrative_reference.svg
        "${federal_data}/reference_points.csv" "${federal_data}/population.csv"
        "${federal_data}/legislature_seats.csv" "assets/heraldry-guidelines.md")
    list(APPEND district_tables ${reference_tables} ${symbol_assets})
    set(resources "<RCC><qresource prefix=\"/constitution\">\n")
    foreach(path IN LISTS district_tables)
        string(APPEND resources "  <file alias=\"${path}\">${CMAKE_CURRENT_SOURCE_DIR}/${path}</file>\n")
    endforeach()
    string(APPEND resources "</qresource></RCC>\n")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/constitution_data.qrc" CONTENT "${resources}" @ONLY)

    add_executable(Constitution src/main.cpp src/desk.cpp src/campaign_view.cpp src/campaign_clock.cpp src/symbols.cpp src/district_map.cpp src/map_globe.cpp src/map_tiles.cpp src/cloth_flag.cpp src/form_input.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/constitution_data.qrc")
    target_link_libraries(Constitution PRIVATE Qt${QT_VERSION_MAJOR}::Widgets constitution_rules constitution_map_geometry)
    if(QT_VERSION_MAJOR EQUAL 6)
        find_package(Qt6 QUIET COMPONENTS OpenGLWidgets)
        if(TARGET Qt6::OpenGLWidgets)
            target_link_libraries(Constitution PRIVATE Qt6::OpenGLWidgets)
        endif()
    endif()
    if(TARGET Qt6::OpenGLWidgets OR QT_VERSION_MAJOR EQUAL 5)
        target_sources(Constitution PRIVATE src/map_globe_gl.cpp)
        target_compile_definitions(Constitution PRIVATE CONSTITUTION_GLOBE_OPENGL)
    endif()
    if(BUILD_TESTING)
        add_test(NAME constitution_gui_smoke COMMAND Constitution --self-test -platform offscreen)
    endif()
endif()
