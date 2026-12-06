/*
 * Starts the Bluetooth hardware and sets how phones see and pair with us
 * (name "BMW-OrangeBus", PIN 1234 for old phones, no confirmation needed on
 * new ones). The music, call and debug connections are started by their
 * own files afterwards.
 */

#include "bt_manager.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include <inttypes.h>

#define TAG "BT_MGR"

/* Called by Bluetooth for pairing events: pairing finished, a phone asks
 * for the PIN, a phone asks to confirm a code, or the link changed its
 * power-saving mode. */
static void gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Auth success: %s", param->auth_cmpl.device_name);
        } else {
            ESP_LOGE(TAG, "Auth failed, status: %d", param->auth_cmpl.stat);
        }
        break;
    case ESP_BT_GAP_PIN_REQ_EVT:
        ESP_LOGI(TAG, "PIN req, min_16_digit: %d", param->pin_req.min_16_digit);
        /* Old-style pairing with a PIN. Normally we answer 1234; if the
         * phone insists on a 16-digit PIN we answer all zeros. */
        if (param->pin_req.min_16_digit) {
            esp_bt_pin_code_t pin_code = {0};
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 16, pin_code);
        } else {
            esp_bt_pin_code_t pin_code;
            pin_code[0] = '1'; pin_code[1] = '2'; pin_code[2] = '3'; pin_code[3] = '4';
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin_code);
        }
        break;
    case ESP_BT_GAP_CFM_REQ_EVT:
        /* Modern pairing: the phone shows a 6-digit code. We have no screen
         * to compare it on, so we simply accept. */
        ESP_LOGI(TAG, "SSP confirm: %06" PRIu32, param->cfm_req.num_val);
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        break;
    case ESP_BT_GAP_MODE_CHG_EVT:
        /* Logged only at debug level - see the note in bt_manager_init about
         * the endless logging loop. */
        ESP_LOGD(TAG, "Mode change: %d", param->mode_chg.mode);
        break;
    default:
        break;
    }
}

/* Starts Bluetooth: the radio hardware, the Bluetooth software (Bluedroid),
 * our name and the pairing rules. The flash storage must already be ready
 * (app_run prepares it first), because the list of paired phones is kept
 * there. */
esp_err_t bt_manager_init(void)
{
    esp_err_t ret;

    /* We only use classic Bluetooth, so give the memory reserved for
     * Bluetooth Low Energy back. */
    ESP_LOGI(TAG, "[1/5] Release BLE memory...");
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));

    ESP_LOGI(TAG, "[2/5] BT controller init...");
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ret = esp_bt_controller_init(&bt_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Controller init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Keep the Bluetooth radio fully awake for steady audio. */
    esp_bt_sleep_disable();
    ret = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Controller enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "[3/5] Bluedroid init...");
    esp_bluedroid_config_t bluedroid_cfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    ret = esp_bluedroid_init_with_cfg(&bluedroid_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_bluedroid_enable();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid enable failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Each time the phone link enters or leaves its power-saving mode, a few
     * warnings are logged. With LOG:ON, log lines are sent to the phone over
     * that same link - which wakes the link up, which logs again, and so on.
     * In the car this caused about 50 mode changes per second while the
     * phone was idle. So these messages are hidden by default
     * (LOG:LEVEL:BT_HCI:W shows them again). */
    esp_log_level_set("BT_HCI", ESP_LOG_ERROR);

    ESP_LOGI(TAG, "[4/5] Set device name + security...");
    esp_bt_gap_set_device_name("BMW-OrangeBus");
    esp_bt_gap_register_callback(gap_cb);

    /* We have no screen or keyboard, so pairing needs no input from us. */
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(uint8_t));

    /* Fixed PIN 1234 for phones that use old-style pairing. */
    esp_bt_pin_type_t pin_type = ESP_BT_PIN_TYPE_FIXED;
    esp_bt_pin_code_t pin_code;
    pin_code[0] = '1'; pin_code[1] = '2'; pin_code[2] = '3'; pin_code[3] = '4';
    esp_bt_gap_set_pin(pin_type, 4, pin_code);

    ESP_LOGI(TAG, "[5/5] Profile init deferred to modules...");
    return ESP_OK;
}
