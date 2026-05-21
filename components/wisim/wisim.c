/* wisim.c — ESP-NOW implementation of the wisim minimal wireless API.
 *
 * Threading: ESP-NOW recv and esp_timer callbacks fire in restricted
 * contexts. We funnel both into a single FreeRTOS queue drained by a
 * dispatcher task, so user callbacks can freely call wisim_send/schedule
 * without deadlocking the WiFi stack.
 */
#include "wisim.h"
#include "node_table.h"

#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_now.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"

#define TAG "wisim"

static const uint8_t BCAST_MAC[6] = {0xff,0xff,0xff,0xff,0xff,0xff};

static char            s_self_nid = WISIM_NO_NID;
static int8_t          s_rssi_thresh = 0;
static wisim_recv_cb_t s_user_recv = NULL;
static QueueHandle_t   s_q = NULL;

/* ---- event types funneled through the dispatcher queue ------------ */
typedef enum { EV_RECV, EV_TIMER } ev_kind_t;

typedef struct {
    ev_kind_t kind;
    union {
        struct {
            char     sender;
            uint8_t  len;
            uint8_t  data[WISIM_MAX_PAYLOAD];
        } recv;
        struct {
            wisim_timer_cb_t cb;
            void *arg;
        } timer;
    };
} ev_t;

/* ---- NID <-> MAC helpers ----------------------------------------- */
static char mac_to_nid(const uint8_t *mac)
{
    for (size_t i = 0; i < WISIM_PEERS_COUNT; ++i) {
        if (memcmp(mac, WISIM_PEERS[i].mac, 6) == 0) return WISIM_PEERS[i].nid;
    }
    return WISIM_NO_NID;
}

static const uint8_t *nid_to_mac(char nid)
{
    for (size_t i = 0; i < WISIM_PEERS_COUNT; ++i) {
        if (WISIM_PEERS[i].nid == nid) return WISIM_PEERS[i].mac;
    }
    return NULL;
}

/* ---- ESP-NOW recv callback --------------------------------------- */
static void on_espnow_recv(const esp_now_recv_info_t *info,
                           const uint8_t *data, int len)
{
    if (len <= 0 || len > WISIM_MAX_PAYLOAD) return;
    if (s_rssi_thresh != 0 && info->rx_ctrl &&
        info->rx_ctrl->rssi < s_rssi_thresh) {
        return;  /* simulated out-of-range */
    }
    ev_t ev = { .kind = EV_RECV };
    ev.recv.sender = mac_to_nid(info->src_addr);
    ev.recv.len    = (uint8_t)len;
    memcpy(ev.recv.data, data, len);
    xQueueSend(s_q, &ev, 0);
}

/* ---- esp_timer one-shot trampoline ------------------------------- */
typedef struct { wisim_timer_cb_t cb; void *arg; esp_timer_handle_t h; } timer_ctx_t;

static void on_timer_fire(void *p)
{
    timer_ctx_t *ctx = (timer_ctx_t *)p;
    ev_t ev = { .kind = EV_TIMER };
    ev.timer.cb  = ctx->cb;
    ev.timer.arg = ctx->arg;
    xQueueSend(s_q, &ev, 0);
    esp_timer_delete(ctx->h);
    free(ctx);
}

/* ---- dispatcher task --------------------------------------------- */
static void dispatcher_task(void *arg)
{
    ev_t ev;
    while (xQueueReceive(s_q, &ev, portMAX_DELAY)) {
        if (ev.kind == EV_RECV) {
            if (s_user_recv) s_user_recv(ev.recv.sender, ev.recv.data, ev.recv.len);
        } else if (ev.kind == EV_TIMER) {
            if (ev.timer.cb) ev.timer.cb(ev.timer.arg);
        }
    }
}

/* ---- public API -------------------------------------------------- */
char wisim_self(void) { return s_self_nid; }

int wisim_broadcast(const uint8_t *data, size_t len)
{
    if (len > WISIM_MAX_PAYLOAD) return -1;
    return esp_now_send(BCAST_MAC, data, len) == ESP_OK ? 0 : -1;
}

int wisim_unicast(char dest_nid, const uint8_t *data, size_t len)
{
    if (len > WISIM_MAX_PAYLOAD) return -1;
    const uint8_t *mac = nid_to_mac(dest_nid);
    if (!mac) return -1;
    return esp_now_send(mac, data, len) == ESP_OK ? 0 : -1;
}

int wisim_schedule(uint32_t delay_ms, wisim_timer_cb_t cb, void *arg)
{
    timer_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return -1;
    ctx->cb = cb; ctx->arg = arg;
    const esp_timer_create_args_t args = {
        .callback = on_timer_fire,
        .arg = ctx,
        .name = "wisim_sched",
    };
    if (esp_timer_create(&args, &ctx->h) != ESP_OK) { free(ctx); return -1; }
    if (esp_timer_start_once(ctx->h, (uint64_t)delay_ms * 1000) != ESP_OK) {
        esp_timer_delete(ctx->h); free(ctx); return -1;
    }
    return 0;
}

void wisim_log(const char *fmt, ...)
{
    double t = esp_timer_get_time() / 1.0e6;
    printf("[t=%7.3fs] [%c] ", t, s_self_nid ? s_self_nid : '?');
    va_list ap; va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* ---- bring-up ---------------------------------------------------- */
static void wifi_init(uint8_t channel)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));
}

static void identify_self(void)
{
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_STA, mac));
    s_self_nid = mac_to_nid(mac);
    if (s_self_nid == WISIM_NO_NID) {
        ESP_LOGE(TAG,
            "this board's MAC %02x:%02x:%02x:%02x:%02x:%02x is NOT in node_table.c. "
            "Edit components/wisim/node_table.c and rebuild.",
            mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
        s_self_nid = '?';
    } else {
        ESP_LOGI(TAG, "this board is NID '%c' (MAC %02x:%02x:%02x:%02x:%02x:%02x)",
                 s_self_nid, mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    }
}

static void add_all_peers(uint8_t channel)
{
    esp_now_peer_info_t p = {0};
    p.channel = channel;
    p.ifidx   = WIFI_IF_STA;
    p.encrypt = false;

    /* broadcast peer */
    memcpy(p.peer_addr, BCAST_MAC, 6);
    esp_now_add_peer(&p);

    /* unicast peers (skip self and zero-MAC placeholders) */
    static const uint8_t zero[6] = {0};
    for (size_t i = 0; i < WISIM_PEERS_COUNT; ++i) {
        const wisim_peer_t *e = &WISIM_PEERS[i];
        if (e->nid == s_self_nid) continue;
        if (memcmp(e->mac, zero, 6) == 0) continue;
        memcpy(p.peer_addr, e->mac, 6);
        esp_err_t r = esp_now_add_peer(&p);
        if (r != ESP_OK && r != ESP_ERR_ESPNOW_EXIST) {
            ESP_LOGW(TAG, "add_peer '%c' failed: %s", e->nid, esp_err_to_name(r));
        }
    }
}

int wisim_begin(const wisim_config_t *cfg)
{
    /* NVS is required by WiFi for calibration data. */
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    uint8_t channel = (cfg && cfg->channel) ? cfg->channel : 1;
    s_rssi_thresh   = cfg ? cfg->rssi_threshold : 0;
    s_user_recv     = cfg ? cfg->on_recv : NULL;

    wifi_init(channel);
    identify_self();

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(on_espnow_recv));
    add_all_peers(channel);

    s_q = xQueueCreate(16, sizeof(ev_t));
    if (!s_q) return -1;
    xTaskCreate(dispatcher_task, "wisim_disp", 4096, NULL, 5, NULL);
    return 0;
}
