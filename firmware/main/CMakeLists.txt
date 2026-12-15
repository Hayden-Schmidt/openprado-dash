idf_component_register(
    SRCS "main.cpp" "display_driver.c" "touch_driver.c" "settings_store.cpp"
         "ble_central.c" "ble_sim.c" "obd_task.c" "pipeline.c"
         "obd/elm327.c" "obd/pid_table.c" "obd/transport_fake.c"
    INCLUDE_DIRS "." "obd"
    REQUIRES bt gui esp_lcd esp_driver_spi esp_driver_gpio esp_driver_i2c esp_driver_ledc
             esp_lcd_gc9a01 nvs_flash esp_timer
)
