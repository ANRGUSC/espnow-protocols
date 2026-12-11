file(GLOB protocol_sources RELATIVE "${CMAKE_CURRENT_LIST_DIR}" "protocols/*.c")
idf_component_register(
  SRCS "firmware.c" "values.c" "vendor/cjson/cJSON.c" ${protocol_sources}
  INCLUDE_DIRS "include" "vendor/cjson"
  PRIV_REQUIRES wisim esp_timer esp_hw_support
)
