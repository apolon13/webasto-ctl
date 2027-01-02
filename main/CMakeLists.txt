idf_component_register(SRCS "main.cpp" INCLUDE_DIRS "." REQUIRES app_update esp_app_format esp_pm mqtt esp_timer nvs_flash esp_netif esp_event driver mbedtls esp-tls esp_wifi esp_http_server)
target_add_binary_data(${COMPONENT_LIB} "console.html" TEXT)
