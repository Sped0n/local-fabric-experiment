if(CONFIG_FABRIC_AUTOMATION)
    set(automation_dir manager/automation)
endif()

idf_component_register(
    SRC_DIRS core manager manager/activity ${automation_dir} manager/data_model
             manager/data_model/clusters/boolean_state
             manager/data_model/clusters/color_control
             manager/data_model/clusters/fan_control
             manager/data_model/clusters/illuminance_measurement
             manager/data_model/clusters/level_control
             manager/data_model/clusters/occupancy_sensing
             manager/data_model/clusters/on_off
             manager/data_model/clusters/power_source
             manager/data_model/clusters/relative_humidity_measurement
             manager/data_model/clusters/rvc_mode
             manager/data_model/clusters/rvc_operational_state
             manager/data_model/clusters/temperature_measurement
             manager/data_model/clusters/thermostat
             manager/data_model/clusters/pressure_measurement
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES esp_event esp_netif esp_http_client mbedtls nvs_flash esp_timer
)
