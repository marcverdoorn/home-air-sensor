cmake_minimum_required(VERSION 3.16)

option(SENSOR_SELFTEST "Build the USB sensor self-test instead of the Zigbee firmware" OFF)
option(SHT45_ONLY "USB SHT45 heat test: SCD41 sleep, SGP40 heater off, Zigbee off" OFF)

if(SENSOR_SELFTEST AND SHT45_ONLY)
    message(FATAL_ERROR "SENSOR_SELFTEST and SHT45_ONLY cannot both be ON")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(home_air_sensor)
