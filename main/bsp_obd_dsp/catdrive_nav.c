#include "catdrive_nav.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"

#include "bsp_obd_dsp/ble_hub.h"

#define TAG "catdrive_nav"

#define DEVICE_NAME   "SkyGaugeNav"
#define ADV_RETRY_US  1000000
#define WRITE_MAX     512

/* The app stops sending after a write to a missing characteristic, so the ones
 * that are not used here (settings and GPS speed) exist too. */
enum {
    IDX_SVC,
    IDX_SETTINGS_DECL, IDX_SETTINGS_VAL,
    IDX_NAV_DECL, IDX_NAV_VAL,
    IDX_ICON_DECL, IDX_ICON_VAL,
    IDX_SPEED_DECL, IDX_SPEED_VAL,
    IDX_NB
};

/* Little endian. */
#define SERVICE_UUID_BYTES 0x8a, 0x29, 0x51, 0x29, 0x4b, 0xcc, 0xfa, 0xad, \
                           0xd5, 0x48, 0x7c, 0xe8, 0xab, 0xd7, 0x91, 0xec
/* ec91d7ab-e87c-48d5-adfa-cc4b2951298a */
static const uint8_t k_service_uuid[16] = {SERVICE_UUID_BYTES};
/* 9d37a346-63d3-4df6-8eee-f0242949f59f */
static const uint8_t k_settings_uuid[16] = {0x9f, 0xf5, 0x49, 0x29, 0x24, 0xf0, 0xee, 0x8e,
                                            0xf6, 0x4d, 0xd3, 0x63, 0x46, 0xa3, 0x37, 0x9d};
/* 0b11deef-1563-447f-aece-d3dfeb1c1f20 */
static const uint8_t k_nav_uuid[16] = {0x20, 0x1f, 0x1c, 0xeb, 0xdf, 0xd3, 0xce, 0xae,
                                       0x7f, 0x44, 0x63, 0x15, 0xef, 0xde, 0x11, 0x0b};
/* d4d8fcca-16b2-4b8e-8ed5-90137c44a8ad */
static const uint8_t k_icon_uuid[16] = {0xad, 0xa8, 0x44, 0x7c, 0x13, 0x90, 0xd5, 0x8e,
                                        0x8e, 0x4b, 0xb2, 0x16, 0xca, 0xfc, 0xd8, 0xd4};
/* 98b6073a-5cf3-4e73-b6d3-f8e05fa018a9 */
static const uint8_t k_speed_uuid[16] = {0xa9, 0x18, 0xa0, 0x5f, 0xe0, 0xf8, 0xd3, 0xb6,
                                         0x73, 0x4e, 0xf3, 0x5c, 0x3a, 0x07, 0xb6, 0x98};

static const uint16_t k_uuid_service = ESP_GATT_UUID_PRI_SERVICE;
static const uint16_t k_uuid_char = ESP_GATT_UUID_CHAR_DECLARE;
static const uint8_t k_prop_write = ESP_GATT_CHAR_PROP_BIT_WRITE;
static const uint8_t k_zero[1];

#define CHAR_DECL {{ESP_GATT_AUTO_RSP}, \
    {ESP_UUID_LEN_16, (uint8_t *)&k_uuid_char, ESP_GATT_PERM_READ, 1, 1, (uint8_t *)&k_prop_write}}
#define CHAR_VAL(uuid) {{ESP_GATT_AUTO_RSP}, \
    {ESP_UUID_LEN_128, (uint8_t *)(uuid), ESP_GATT_PERM_WRITE, WRITE_MAX, 1, (uint8_t *)k_zero}}

static const esp_gatts_attr_db_t k_gatt_db[IDX_NB] = {
    [IDX_SVC] = {{ESP_GATT_AUTO_RSP},
        {ESP_UUID_LEN_16, (uint8_t *)&k_uuid_service, ESP_GATT_PERM_READ,
         sizeof(k_service_uuid), sizeof(k_service_uuid), (uint8_t *)k_service_uuid}},
    [IDX_SETTINGS_DECL] = CHAR_DECL, [IDX_SETTINGS_VAL] = CHAR_VAL(k_settings_uuid),
    [IDX_NAV_DECL] = CHAR_DECL,      [IDX_NAV_VAL] = CHAR_VAL(k_nav_uuid),
    [IDX_ICON_DECL] = CHAR_DECL,     [IDX_ICON_VAL] = CHAR_VAL(k_icon_uuid),
    [IDX_SPEED_DECL] = CHAR_DECL,    [IDX_SPEED_VAL] = CHAR_VAL(k_speed_uuid),
};

/* Flags + complete list of 128-bit service UUIDs; the name is in the scan response. */
static uint8_t s_adv_data[] = {0x02, 0x01, 0x06, 0x11, 0x07, SERVICE_UUID_BYTES};
static uint8_t s_scan_rsp[2 + sizeof(DEVICE_NAME) - 1] = {sizeof(DEVICE_NAME), 0x09};

static esp_ble_adv_params_t s_adv_params = {
    .adv_int_min = 0x40,
    .adv_int_max = 0x80,
    .adv_type = ADV_TYPE_IND,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
};

/* Only touched by the Bluetooth callbacks. */
static catdrive_proto_t *s_proto;
static uint16_t s_nav_handle, s_icon_handle, s_conn_id;
static esp_bd_addr_t s_peer;
static bool s_adv_done;

/* Shared with the UI task and the timer task. */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static catdrive_nav_view_t s_view;
static uint32_t s_revision = 1;
static bool s_adv_configured;

static esp_timer_handle_t s_adv_timer;
static bool s_running;

static void publish(void)
{
    const uint8_t *icon = catdrive_proto_current_icon(s_proto);
    portENTER_CRITICAL(&s_mux);
    s_view.nav = s_proto->nav;
    s_view.icon_valid = icon != NULL;
    if (icon) memcpy(s_view.icon, icon, sizeof(s_view.icon));
    s_revision++;
    portEXIT_CRITICAL(&s_mux);
}

static void set_connected(bool connected)
{
    portENTER_CRITICAL(&s_mux);
    s_view.connected = connected;
    portEXIT_CRITICAL(&s_mux);
    catdrive_proto_disconnect(s_proto);
    publish();
}

/* ble_hub reports a scan stop to the scan owner only, so a refused request is
 * retried on a timer. */
static void advertise(void *arg)
{
    (void)arg;
    if (!ble_hub_is_ready()) return;
    portENTER_CRITICAL(&s_mux);
    bool connected = s_view.connected, configured = s_adv_configured;
    portEXIT_CRITICAL(&s_mux);
    if (connected) return;
    esp_err_t err;
    if (configured) {
        err = esp_ble_gap_start_advertising(&s_adv_params);
    } else {
        err = esp_ble_gap_config_adv_data_raw(s_adv_data, sizeof(s_adv_data));
        if (err == ESP_OK) err = esp_ble_gap_config_scan_rsp_data_raw(s_scan_rsp, sizeof(s_scan_rsp));
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "advertising deferred: %s", esp_err_to_name(err));
        esp_timer_start_once(s_adv_timer, ADV_RETRY_US);
    }
}

static void gatts_cb(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param)
{
    switch (event) {
    case ESP_GATTS_REG_EVT:
        if (param->reg.status != ESP_GATT_OK) break;   /* logged by ble_hub */
        esp_ble_gap_set_device_name(DEVICE_NAME);
        esp_ble_gatts_create_attr_tab(k_gatt_db, gatts_if, IDX_NB, 0);
        break;

    case ESP_GATTS_CREAT_ATTR_TAB_EVT: {
        if (param->add_attr_tab.status != ESP_GATT_OK || param->add_attr_tab.num_handle != IDX_NB) {
            ESP_LOGE(TAG, "create attr table failed, status=%d", param->add_attr_tab.status);
            break;
        }
        const uint16_t *h = param->add_attr_tab.handles;
        s_nav_handle = h[IDX_NAV_VAL];
        s_icon_handle = h[IDX_ICON_VAL];
        esp_ble_gatts_start_service(h[IDX_SVC]);
        advertise(NULL);
        break;
    }

    case ESP_GATTS_CONNECT_EVT:
        /* Bluedroid also reports the links this device opens (ELM327): only a peer
         * that connected to us is the phone. */
        if (param->connect.link_role != 1) break;
        memcpy(s_peer, param->connect.remote_bda, sizeof(s_peer));
        s_conn_id = param->connect.conn_id;
        set_connected(true);
        ESP_LOGI(TAG, "phone connected");
        break;

    case ESP_GATTS_DISCONNECT_EVT:
        if (!s_view.connected || param->disconnect.conn_id != s_conn_id ||
            memcmp(param->disconnect.remote_bda, s_peer, sizeof(s_peer)) != 0) break;
        set_connected(false);
        ESP_LOGI(TAG, "phone disconnected");
        advertise(NULL);
        break;

    case ESP_GATTS_WRITE_EVT: {
        /* The app negotiates an MTU that fits its longest message: no prepared writes. */
        if (!s_view.connected || param->write.conn_id != s_conn_id || param->write.is_prep) break;
        bool changed = false;
        if (param->write.handle == s_nav_handle)
            changed = catdrive_proto_nav(s_proto, param->write.value, param->write.len);
        else if (param->write.handle == s_icon_handle)
            changed = catdrive_proto_icon(s_proto, param->write.value, param->write.len);
        if (changed) publish();
        break;
    }

    default:
        break;
    }
}

static void gap_cb(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:
        s_adv_done = param->adv_data_raw_cmpl.status == ESP_BT_STATUS_SUCCESS;
        break;
    case ESP_GAP_BLE_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT: {
        /* Submitted after the advertising data, so it completes last. */
        bool configured = s_adv_done && param->scan_rsp_data_raw_cmpl.status == ESP_BT_STATUS_SUCCESS;
        portENTER_CRITICAL(&s_mux);
        s_adv_configured = configured;
        portEXIT_CRITICAL(&s_mux);
        if (configured) advertise(NULL);
        else esp_timer_start_once(s_adv_timer, ADV_RETRY_US);
        break;
    }
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
        if (param->adv_start_cmpl.status != ESP_BT_STATUS_SUCCESS)
            esp_timer_start_once(s_adv_timer, ADV_RETRY_US);
        break;
    default:
        break;
    }
}

void catdrive_nav_start(void)
{
    memcpy(&s_scan_rsp[2], DEVICE_NAME, sizeof(DEVICE_NAME) - 1);

    const esp_timer_create_args_t adv_args = {.callback = advertise, .name = "catdrive_adv"};
    s_proto = heap_caps_calloc(1, sizeof(*s_proto), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    esp_err_t err = s_proto ? esp_timer_create(&adv_args, &s_adv_timer) : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        const ble_hub_client_t client = {.gap_cb = gap_cb, .gatts_cb = gatts_cb};
        err = ble_hub_register(BLE_HUB_APP_CATDRIVE, &client);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(err));
        return;
    }
    s_running = true;
}

bool catdrive_nav_is_running(void)
{
    return s_running;
}

bool catdrive_nav_read(catdrive_nav_view_t *out, uint32_t *revision)
{
    portENTER_CRITICAL(&s_mux);
    bool changed = *revision != s_revision;
    if (changed) {
        *out = s_view;
        *revision = s_revision;
    }
    portEXIT_CRITICAL(&s_mux);
    return changed;
}
