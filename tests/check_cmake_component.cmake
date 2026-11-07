cmake_minimum_required(VERSION 3.16)

get_filename_component(PUZZLEBUS_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(COMPONENT_LIB PuzzleBusComponentProbe)

# В script mode проверяем фактическую ветвь компонента без SDK и компиляции.
function(idf_component_register)
    cmake_parse_arguments(COMPONENT "" "" "SRCS;INCLUDE_DIRS;REQUIRES" ${ARGN})
    set(expected
        src/core/Protocol.cpp src/core/Node.cpp src/core/Master.cpp
        src/esp32/EspIdf.cpp
    )
    if(NOT "${COMPONENT_SRCS}" STREQUAL "${expected}")
        message(FATAL_ERROR "Unexpected ESP-IDF source set: ${COMPONENT_SRCS}")
    endif()
    foreach(source IN LISTS COMPONENT_SRCS)
        if(NOT EXISTS "${PUZZLEBUS_ROOT}/${source}")
            message(FATAL_ERROR "Missing component source: ${source}")
        endif()
    endforeach()
    if(NOT "${COMPONENT_INCLUDE_DIRS}" STREQUAL "include")
        message(FATAL_ERROR "Incorrect public include directory")
    endif()
    if(NOT "${COMPONENT_REQUIRES}" STREQUAL "esp_driver_i2c")
        message(FATAL_ERROR "Incorrect ESP-IDF dependency")
    endif()
endfunction()

function(target_compile_features target visibility feature)
    if(NOT target STREQUAL "PuzzleBusComponentProbe" OR
       NOT visibility STREQUAL "PUBLIC" OR NOT feature STREQUAL "cxx_std_11")
        message(FATAL_ERROR "Incorrect component language requirements")
    endif()
endfunction()

include("${PUZZLEBUS_ROOT}/CMakeLists.txt")
