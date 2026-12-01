# Clients of system services, one library per directory, linking only
# the toolkit's base library. They form the DotClients package; a
# consumer asks for them by directory name:
#   find_package(DotClients REQUIRED COMPONENTS appearance)
#   target_link_libraries(app PRIVATE Dot::AppearanceClient)

find_package(DotToolkit REQUIRED)

set(DOT_FRAMEWORK_CLIENTS "all" CACHE STRING
    "The clients/ directories to build: all, or a list of their names")

# dot_add_client(<name> TARGET <Target> SOURCES ... HEADERS ... [LIBRARIES ...])
# builds libdot-<name>-client as Dot::<Target>, its headers included
# as <dot/<name>/...>.
function(dot_add_client name)
    cmake_parse_arguments(arg "" "TARGET" "SOURCES;HEADERS;LIBRARIES" ${ARGN})
    dot_framework_add_library(dot-${name}-client
        TARGET ${arg_TARGET}
        MODULE ${name}
        EXPORT DotClient${name}Targets
        SOURCES ${arg_SOURCES}
        HEADERS ${arg_HEADERS}
        PUBLIC_LIBRARIES Dot::ToolkitBase ${arg_LIBRARIES}
    )
    dot_framework_export(DotClients DotClient${name}Targets)
endfunction()

file(GLOB client_directories LIST_DIRECTORIES true ${CMAKE_CURRENT_SOURCE_DIR}/*)
foreach(directory ${client_directories})
    get_filename_component(name ${directory} NAME)
    if(NOT EXISTS ${directory}/CMakeLists.txt)
        continue()
    endif()
    if(DOT_FRAMEWORK_CLIENTS STREQUAL "all" OR name IN_LIST DOT_FRAMEWORK_CLIENTS)
        add_subdirectory(${name})
    endif()
endforeach()

dot_framework_add_package(DotClients)
