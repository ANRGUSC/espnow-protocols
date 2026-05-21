idf_component_register(
    SRCS "wisim.c" "node_table.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_event nvs_flash esp_timer
)
