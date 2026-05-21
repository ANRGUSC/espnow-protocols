/* print_mac — flash this to each board once, read serial, paste the MAC
 * into components/wisim/node_table.c. Prints every 2 seconds.
 *
 *   $ idf.py -p <PORT> flash monitor
 *   ...
 *   BOARD_MAC=84:f7:03:xx:xx:xx
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"

void app_main(void)
{
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_STA, mac));
    while (1) {
        printf("BOARD_MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
               mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
