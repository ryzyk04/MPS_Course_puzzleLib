cmake_minimum_required(VERSION 3.16)

set(PUZZLEBUS_CORE_SOURCES
    src/core/Protocol.cpp
    src/core/Node.cpp
    src/core/Master.cpp
)

# В составе ESP-IDF выбирается только ядро и реализация ESP32.
if(COMMAND idf_component_register)
    idf_component_register(
        SRCS ${PUZZLEBUS_CORE_SOURCES} src/esp32/EspIdf.cpp
        INCLUDE_DIRS include
        REQUIRES esp_driver_i2c
    )
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_11)
    return()
endif()

project(PuzzleBus VERSION 0.3.0 LANGUAGES CXX)

set(PUZZLEBUS_PLATFORM "core" CACHE STRING "PuzzleBus target: core or avr")
set_property(CACHE PUZZLEBUS_PLATFORM PROPERTY STRINGS core avr)

set(PUZZLEBUS_SOURCES ${PUZZLEBUS_CORE_SOURCES})
if(PUZZLEBUS_PLATFORM STREQUAL "avr")
    list(APPEND PUZZLEBUS_SOURCES src/avr/AvrTwi.cpp src/avr/Runtime.cpp)
elseif(NOT PUZZLEBUS_PLATFORM STREQUAL "core")
    message(FATAL_ERROR "PUZZLEBUS_PLATFORM must be core or avr; use ESP-IDF for ESP32")
endif()

add_library(PuzzleBus STATIC ${PUZZLEBUS_SOURCES})
add_library(PuzzleBus::PuzzleBus ALIAS PuzzleBus)

target_include_directories(PuzzleBus PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_compile_features(PuzzleBus PUBLIC cxx_std_11)
