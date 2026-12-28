if(SHT45_ONLY)
    set(APP_SRCS
        "sht45_only.c"
        "i2c_bus.c"
        "sht45.c"
        "sgp40.c"
        "scd41.c"
    )
    set(APP_REQUIRES nvs_flash esp_timer esp_driver_i2c)
elseif(SENSOR_SELFTEST)
    set(APP_SRCS
        "sensor_test.c"
        "i2c_bus.c"
        "sht45.c"
        "sgp40.c"
        "scd41.c"
        "third_party/sensirion_gas_index_algorithm.c"
    )
    set(APP_REQUIRES nvs_flash esp_timer esp_driver_i2c)
else()
    set(APP_SRCS
        "main.c"
        "i2c_bus.c"
        "sht45.c"
        "sgp40.c"
        "scd41.c"
        "zigbee_air.c"
        "climate_cal.c"
        "third_party/sensirion_gas_index_algorithm.c"
    )
    set(APP_REQUIRES nvs_flash esp_timer esp_driver_i2c esp_driver_usb_serial_jtag espressif__esp-zigbee-lib)
endif()

idf_component_register(
    SRCS ${APP_SRCS}
    INCLUDE_DIRS "." "third_party"
    PRIV_REQUIRES ${APP_REQUIRES}
)

target_link_libraries(${COMPONENT_LIB} PRIVATE m)
