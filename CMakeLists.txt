cmake_minimum_required(VERSION 3.16)

# Build only what the firmware uses, not every ESP-IDF component.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(trmnl-term)
