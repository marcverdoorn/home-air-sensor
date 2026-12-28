idf_component_register(
    SRCS
        "main.c"
        "i2c_bus.c"
        "sht45.c"
        "sgp40.c"
        "scd41.c"
        "zigbee_air.c"
        "third_party/sensirion_gas_index_algorithm.c"
    INCLUDE_DIRS "." "third_party"
    PRIV_REQUIRES nvs_flash esp_timer esp_driver_i2c espressif__esp-zigbee-lib
)

target_link_libraries(${COMPONENT_LIB} PRIVATE m)
