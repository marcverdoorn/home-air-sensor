#include "zigbee_air.h"

#include "config.h"

#include <stdatomic.h>
#include <stdint.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "ezbee/zcl/zcl_reporting.h"
#include "ezbee/zcl/cluster/analog_input.h"
#include "ezbee/zcl/cluster/basic_desc.h"
#include "ezbee/zcl/cluster/carbon_dioxide_measurement_desc.h"
#include "ezbee/zcl/cluster/identify_desc.h"
#include "ezbee/zcl/cluster/rel_humidity_measurement_desc.h"
#include "ezbee/zcl/cluster/temperature_measurement_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "zigbee";

/* ZCL strings are a length byte followed by ASCII. Both names are 15 characters. */
static const char s_manufacturer_name[] = "\x0f" "Home Air Sensor";
static const char s_model_identifier[] = "\x0f" "HomeAirSensorV1";
static const char s_voc_description[] = "\x09" "VOC index";

static const float s_voc_min_present = 0.0f;
static const float s_voc_max_present = 500.0f;
static const uint8_t s_voc_reliability = EZB_ZCL_ANALOG_INPUT_RELIABILITY_NO_FAULT_DETECTED;
static const uint32_t s_voc_application_type = EZB_ZCL_AI_COUNT_UNITLESS_COUNT;

static atomic_bool s_stack_ready;
static bool s_factory_reset_at_start;
static esp_timer_handle_t s_retry_timer;
static ezb_bdb_comm_mode_mask_t s_retry_mode;

static void schedule_commissioning(ezb_bdb_comm_mode_mask_t mode, uint32_t delay_ms);

static void apply_tx_power(void)
{
    int8_t before = 127;
    int8_t after = 127;
    ezb_get_tx_power(&before);
    ezb_set_tx_power((int8_t)ZIGBEE_TX_POWER_DBM);
    ezb_get_tx_power(&after);
    ESP_LOGI(TAG, "TX power %d dBm -> requested %d dBm, now %d dBm", before, ZIGBEE_TX_POWER_DBM, after);
}

static int16_t temperature_to_zcl(float temperature_c)
{
    int32_t value = (int32_t)(temperature_c * 100.0f + (temperature_c >= 0.0f ? 0.5f : -0.5f));
    if (value < -4000) {
        value = -4000;
    }
    if (value > 12500) {
        value = 12500;
    }
    return (int16_t)value;
}

static uint16_t humidity_to_zcl(float humidity_rh)
{
    if (humidity_rh < 0.0f) {
        humidity_rh = 0.0f;
    }
    if (humidity_rh > 100.0f) {
        humidity_rh = 100.0f;
    }
    return (uint16_t)(humidity_rh * 100.0f + 0.5f);
}

static float co2_to_zcl(uint16_t co2_ppm)
{
    float fraction = (float)co2_ppm / 1000000.0f;
    if (fraction > 0.04f) {
        fraction = 0.04f;
    }
    return fraction;
}

/* Runs in the Zigbee task (posted through the task queue), so no lock is taken. */
static void commissioning_cb(void *ctx)
{
    (void)ctx;
    ezb_err_t err = ezb_bdb_start_top_level_commissioning(s_retry_mode);
    if (err != EZB_ERR_NONE) {
        ESP_LOGW(TAG, "commissioning retry failed: 0x%04x", err);
        schedule_commissioning(s_retry_mode, ZIGBEE_STEER_RETRY_S * 1000U);
    }
}

/* esp_timer task. Only hands the work to the Zigbee task, never blocks. */
static void commissioning_timer_cb(void *arg)
{
    (void)arg;
    if (esp_zigbee_task_queue_post(commissioning_cb, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "commissioning retry deferred, zigbee queue full");
        schedule_commissioning(s_retry_mode, ZIGBEE_STEER_RETRY_S * 1000U);
    }
}

static void schedule_commissioning(ezb_bdb_comm_mode_mask_t mode, uint32_t delay_ms)
{
    s_retry_mode = mode;
    esp_timer_stop(s_retry_timer);
    ESP_ERROR_CHECK(esp_timer_start_once(s_retry_timer, (uint64_t)delay_ms * 1000ULL));
}

static void factory_reset_cb(void *ctx)
{
    (void)ctx;
    ESP_LOGW(TAG, "Factory reset: clearing the Zigbee network and restarting");
    esp_zigbee_factory_reset();
}

void zigbee_air_request_factory_reset(void)
{
    if (esp_zigbee_task_queue_post(factory_reset_cb, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "factory reset request failed, zigbee task not running");
    }
}

static unsigned s_scan_count;

static void scan_result_cb(ezb_nwk_active_scan_result_t *result, void *user_ctx)
{
    (void)user_ctx;
    if (!result) {
        ESP_LOGI(TAG, "SCAN   done, %u beacon(s) heard", s_scan_count);
        return;
    }
    s_scan_count++;
    ESP_LOGI(TAG, "SCAN   channel %2u  PAN 0x%04hx  extended 0x%016llx  from 0x%04hx  permit-join %s  router slots %s",
             result->channel_number, result->panid, (unsigned long long)result->extpanid.u64, result->shortaddr,
             result->permit_join ? "OPEN" : "closed", result->router_capacity ? "yes" : "no");
}

static void scan_cb(void *ctx)
{
    (void)ctx;
    s_scan_count = 0;
    const ezb_nwk_scan_req_t req = {
        .scan_type = EZB_NWK_SCAN_TYPE_ACTIVE,
        .scan_duration = 5,
        .scan_channels = ZIGBEE_PRIMARY_CHANNEL_MASK,
        .active_scan_cb = scan_result_cb,
        .user_ctx = NULL,
    };
    ESP_LOGI(TAG, "SCAN   start, channels 11-26 (about 9 s)");
    ezb_err_t err = ezb_nwk_scan(&req);
    if (err != EZB_ERR_NONE) {
        ESP_LOGW(TAG, "SCAN   refused: 0x%04x (stack busy steering, try again in a few seconds)", err);
    }
}

void zigbee_air_request_scan(void)
{
    if (esp_zigbee_task_queue_post(scan_cb, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "scan request failed, zigbee task not running");
    }
}

static void log_network(const char *what)
{
    ezb_extpanid_t extended_pan_id;
    ezb_nwk_get_extended_panid(&extended_pan_id);
    ESP_LOGI(TAG, "%s: PAN 0x%04hx, extended 0x%llx, channel %d, short 0x%04hx", what, ezb_nwk_get_panid(),
             (unsigned long long)extended_pan_id.u64, ezb_nwk_get_current_channel(), ezb_nwk_get_short_address());
}

static void configure_report(uint16_t cluster_id, uint16_t attr_id, ezb_zcl_attr_variable_t delta)
{
    ezb_zcl_reporting_info_t info = ezb_zcl_reporting_info_find(ZIGBEE_ENDPOINT, cluster_id, EZB_ZCL_CLUSTER_SERVER,
                                                               attr_id, EZB_ZCL_STD_MANUF_CODE);
    if (info == EZB_ZCL_INVALID_REPORTING_INFO) {
        ESP_LOGW(TAG, "no reporting entry for cluster 0x%04x attr 0x%04x", cluster_id, attr_id);
        return;
    }

    ezb_err_t err = ezb_zcl_reporting_info_update(info, ZIGBEE_REPORT_MIN_S, ZIGBEE_REPORT_MAX_S, &delta);
    if (err != EZB_ERR_NONE) {
        ESP_LOGW(TAG, "reporting update cluster 0x%04x attr 0x%04x: 0x%04x", cluster_id, attr_id, err);
        return;
    }
    err = ezb_zcl_reporting_info_update_default_interval(info, ZIGBEE_REPORT_MIN_S, ZIGBEE_REPORT_MAX_S);
    if (err != EZB_ERR_NONE) {
        ESP_LOGW(TAG, "reporting default cluster 0x%04x attr 0x%04x: 0x%04x", cluster_id, attr_id, err);
    }
    err = ezb_zcl_reporting_start_attr_report(info);
    if (err != EZB_ERR_NONE) {
        ESP_LOGW(TAG, "reporting start cluster 0x%04x attr 0x%04x: 0x%04x", cluster_id, attr_id, err);
    }
}

static void configure_reporting(void)
{
    ezb_zcl_attr_variable_t delta = {0};

    delta.s16 = (int16_t)(ZIGBEE_REPORT_DELTA_TEMP_C * 100.0f);
    configure_report(EZB_ZCL_CLUSTER_ID_TEMPERATURE_MEASUREMENT,
                     EZB_ZCL_ATTR_TEMPERATURE_MEASUREMENT_MEASURED_VALUE_ID, delta);

    delta.u16 = (uint16_t)(ZIGBEE_REPORT_DELTA_RH * 100.0f);
    configure_report(EZB_ZCL_CLUSTER_ID_REL_HUMIDITY_MEASUREMENT,
                     EZB_ZCL_ATTR_REL_HUMIDITY_MEASUREMENT_MEASURED_VALUE_ID, delta);

    delta.f32 = ZIGBEE_REPORT_DELTA_CO2_PPM / 1000000.0f;
    configure_report(EZB_ZCL_CLUSTER_ID_CARBON_DIOXIDE_MEASUREMENT,
                     EZB_ZCL_ATTR_CARBON_DIOXIDE_MEASUREMENT_MEASURED_VALUE_ID, delta);

    delta.f32 = ZIGBEE_REPORT_DELTA_VOC;
    configure_report(EZB_ZCL_CLUSTER_ID_ANALOG_INPUT, EZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID, delta);
}

static bool esp_zigbee_app_signal_handler(const ezb_app_signal_t *app_signal)
{
    ezb_app_signal_type_t signal_type = ezb_app_signal_get_type(app_signal);

    switch (signal_type) {
    case EZB_ZDO_SIGNAL_SKIP_STARTUP:
        if (s_factory_reset_at_start) {
            /* Requested by the power-cycle sequence. Clears NVS datasets and restarts. */
            factory_reset_cb(NULL);
        }
        ESP_LOGI(TAG, "Initialize Zigbee stack");
        ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_INITIALIZATION);
        break;
    case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
    case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
        ezb_bdb_comm_status_t status = *((ezb_bdb_comm_status_t *)ezb_app_signal_get_params(app_signal));
        if (status == EZB_BDB_STATUS_SUCCESS) {
            atomic_store(&s_stack_ready, true);
            apply_tx_power();
            configure_reporting();
            if (ezb_bdb_is_factory_new()) {
                ESP_LOGI(TAG, "Device started factory-new. Searching for a network on channels 11-26");
                ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_NETWORK_STEERING);
            } else {
                /* With router rejoin required, success here means the rejoin was answered over the air. */
                log_network("Rejoined the saved network");
            }
        } else {
            /*
             * A non-factory-new router whose rejoin failed keeps its network and
             * retries. The coordinator may just be down. To move the board to
             * another network, use the power-cycle factory reset.
             */
            ESP_LOGW(TAG, "%s failed (0x%02x), %s, retrying in %d s", ezb_app_signal_to_string(signal_type), status,
                     ezb_bdb_is_factory_new() ? "initialization" : "rejoin of saved network", ZIGBEE_STEER_RETRY_S);
            schedule_commissioning(EZB_BDB_MODE_INITIALIZATION, ZIGBEE_STEER_RETRY_S * 1000U);
        }
        break;
    }
    case EZB_BDB_SIGNAL_STEERING: {
        ezb_bdb_comm_status_t status = *((ezb_bdb_comm_status_t *)ezb_app_signal_get_params(app_signal));
        if (status == EZB_BDB_STATUS_SUCCESS) {
            configure_reporting();
            log_network("Joined network");
        } else {
            ESP_LOGW(TAG, "Network steering failed (0x%02x), retrying in %d s", status, ZIGBEE_STEER_RETRY_S);
            schedule_commissioning(EZB_BDB_MODE_NETWORK_STEERING, ZIGBEE_STEER_RETRY_S * 1000U);
        }
        break;
    }
    case EZB_ZDO_SIGNAL_DEVICE_ANNCE: {
        const ezb_zdo_signal_device_annce_params_t *params = ezb_app_signal_get_params(app_signal);
        ESP_LOGI(TAG, "Device announced, short 0x%04hx", params->short_addr);
        break;
    }
    case EZB_ZDO_SIGNAL_LEAVE: {
        const ezb_zdo_signal_leave_params_t *params = ezb_app_signal_get_params(app_signal);
        if (params->leave_type == EZB_ZDO_LEAVE_TYPE_RESET) {
            /*
             * Removed from the network (ZHA/Z2M "remove"). Start clean: clear
             * every dataset, bindings included, and restart. The board comes back
             * factory-new and searches for a network to join.
             */
            ESP_LOGW(TAG, "Left network (removed), resetting to factory-new");
            atomic_store(&s_stack_ready, false);
            factory_reset_cb(NULL);
        }
        ESP_LOGI(TAG, "Left network with rejoin, type 0x%02x", params->leave_type);
        break;
    }
    default:
        ESP_LOGI(TAG, "Zigbee signal %s (0x%02x)", ezb_app_signal_to_string(signal_type), signal_type);
        break;
    }
    return true;
}

static esp_err_t add_cluster(ezb_af_ep_desc_t endpoint, ezb_zcl_cluster_desc_t cluster, const char *name)
{
    ESP_RETURN_ON_FALSE(cluster, ESP_FAIL, TAG, "%s cluster", name);
    return ezb_af_endpoint_add_cluster_desc(endpoint, cluster);
}

static esp_err_t create_endpoint(void)
{
    ezb_af_device_desc_t device = ezb_af_create_device_desc();
    ESP_RETURN_ON_FALSE(device, ESP_FAIL, TAG, "device descriptor");

    const ezb_af_ep_config_t ep_config = {
        .ep_id = ZIGBEE_ENDPOINT,
        .app_profile_id = EZB_AF_HA_PROFILE_ID,
        .app_device_id = EZB_ZHA_TEMPERATURE_SENSOR_DEVICE_ID,
        .app_device_version = 0,
    };
    ezb_af_ep_desc_t endpoint = ezb_af_create_endpoint_desc(&ep_config);
    ESP_RETURN_ON_FALSE(endpoint, ESP_FAIL, TAG, "endpoint");

    const ezb_zcl_basic_cluster_server_config_t basic_cfg = {
        .zcl_version = EZB_ZCL_BASIC_ZCL_VERSION_DEFAULT_VALUE,
        .power_source = EZB_ZCL_BASIC_POWER_SOURCE_SINGLE_PHASE_MAINS,
    };
    ezb_zcl_cluster_desc_t basic = ezb_zcl_basic_create_cluster_desc(&basic_cfg, EZB_ZCL_CLUSTER_SERVER);
    ESP_RETURN_ON_ERROR(add_cluster(endpoint, basic, "basic"), TAG, "add basic");
    ESP_RETURN_ON_ERROR(ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID,
                                                            s_manufacturer_name),
                        TAG, "manufacturer");
    ESP_RETURN_ON_ERROR(ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID,
                                                            s_model_identifier),
                        TAG, "model");

    const ezb_zcl_identify_cluster_server_config_t identify_cfg = {
        .identify_time = EZB_ZCL_IDENTIFY_IDENTIFY_TIME_DEFAULT_VALUE,
    };
    ESP_RETURN_ON_ERROR(
        add_cluster(endpoint, ezb_zcl_identify_create_cluster_desc(&identify_cfg, EZB_ZCL_CLUSTER_SERVER), "identify"),
        TAG, "add identify");

    const ezb_zcl_temperature_measurement_cluster_server_config_t temperature_cfg = {
        .measured_value = EZB_ZCL_TEMPERATURE_MEASUREMENT_MEASURED_VALUE_DEFAULT_VALUE,
        .min_measured_value = -4000,
        .max_measured_value = 12500,
    };
    ESP_RETURN_ON_ERROR(add_cluster(endpoint,
                                    ezb_zcl_temperature_measurement_create_cluster_desc(&temperature_cfg,
                                                                                       EZB_ZCL_CLUSTER_SERVER),
                                    "temperature"),
                        TAG, "add temperature");

    const ezb_zcl_rel_humidity_measurement_cluster_server_config_t humidity_cfg = {
        .measured_value = EZB_ZCL_REL_HUMIDITY_MEASUREMENT_MEASURED_VALUE_DEFAULT_VALUE,
        .min_measured_value = 0,
        .max_measured_value = 10000,
    };
    ESP_RETURN_ON_ERROR(add_cluster(endpoint,
                                    ezb_zcl_rel_humidity_measurement_create_cluster_desc(&humidity_cfg,
                                                                                        EZB_ZCL_CLUSTER_SERVER),
                                    "humidity"),
                        TAG, "add humidity");

    const ezb_zcl_carbon_dioxide_measurement_cluster_server_config_t co2_cfg = {
        .measured_value = 0.0f / 0.0f,
        .min_measured_value = 0.0f,
        .max_measured_value = 0.04f,
    };
    ESP_RETURN_ON_ERROR(
        add_cluster(endpoint, ezb_zcl_carbon_dioxide_measurement_create_cluster_desc(&co2_cfg, EZB_ZCL_CLUSTER_SERVER),
                    "co2"),
        TAG, "add co2");

    const ezb_zcl_analog_input_cluster_server_config_t voc_cfg = {
        .out_of_service = false,
        .present_value = 0.0f,
        .status_flags = EZB_ZCL_ANALOG_INPUT_STATUS_FLAGS_DEFAULT_VALUE,
    };
    ezb_zcl_cluster_desc_t voc = ezb_zcl_analog_input_create_cluster_desc(&voc_cfg, EZB_ZCL_CLUSTER_SERVER);
    ESP_RETURN_ON_ERROR(add_cluster(endpoint, voc, "voc"), TAG, "add voc");
    ESP_RETURN_ON_ERROR(
        ezb_zcl_analog_input_cluster_desc_add_attr(voc, EZB_ZCL_ATTR_ANALOG_INPUT_DESCRIPTION_ID, s_voc_description),
        TAG, "voc description");
    ESP_RETURN_ON_ERROR(ezb_zcl_analog_input_cluster_desc_add_attr(voc, EZB_ZCL_ATTR_ANALOG_INPUT_MIN_PRESENT_VALUE_ID,
                                                                   &s_voc_min_present),
                        TAG, "voc min");
    ESP_RETURN_ON_ERROR(ezb_zcl_analog_input_cluster_desc_add_attr(voc, EZB_ZCL_ATTR_ANALOG_INPUT_MAX_PRESENT_VALUE_ID,
                                                                   &s_voc_max_present),
                        TAG, "voc max");
    ESP_RETURN_ON_ERROR(
        ezb_zcl_analog_input_cluster_desc_add_attr(voc, EZB_ZCL_ATTR_ANALOG_INPUT_RELIABILITY_ID, &s_voc_reliability),
        TAG, "voc reliability");
    ESP_RETURN_ON_ERROR(ezb_zcl_analog_input_cluster_desc_add_attr(voc, EZB_ZCL_ATTR_ANALOG_INPUT_APPLICATION_TYPE_ID,
                                                                   &s_voc_application_type),
                        TAG, "voc application type");

    ESP_RETURN_ON_ERROR(ezb_af_device_add_endpoint_desc(device, endpoint), TAG, "add endpoint");
    ESP_RETURN_ON_ERROR(ezb_af_device_desc_register(device), TAG, "register device");
    return ESP_OK;
}

static bool publish_attr(uint16_t cluster_id, uint16_t attr_id, void *value)
{
    if (!atomic_load(&s_stack_ready)) {
        return false;
    }
    if (!esp_zigbee_lock_acquire(pdMS_TO_TICKS(200))) {
        ESP_LOGW(TAG, "skip attribute update, zigbee task busy");
        return false;
    }
    ezb_zcl_status_t status = ezb_zcl_set_attr_value(ZIGBEE_ENDPOINT, cluster_id, EZB_ZCL_CLUSTER_SERVER, attr_id,
                                                     EZB_ZCL_STD_MANUF_CODE, value, false);
    esp_zigbee_lock_release();
    if (status != EZB_ZCL_STATUS_SUCCESS) {
        ESP_LOGW(TAG, "set attribute cluster 0x%04x attr 0x%04x status 0x%02x", cluster_id, attr_id, status);
        return false;
    }
    return true;
}

void zigbee_air_publish(bool temperature_valid, float temperature_c, bool humidity_valid, float humidity_rh,
                        bool co2_valid, uint16_t co2_ppm, bool voc_valid, int32_t voc_index)
{
    if (temperature_valid) {
        int16_t value = temperature_to_zcl(temperature_c);
        publish_attr(EZB_ZCL_CLUSTER_ID_TEMPERATURE_MEASUREMENT,
                     EZB_ZCL_ATTR_TEMPERATURE_MEASUREMENT_MEASURED_VALUE_ID, &value);
    }
    if (humidity_valid) {
        uint16_t value = humidity_to_zcl(humidity_rh);
        publish_attr(EZB_ZCL_CLUSTER_ID_REL_HUMIDITY_MEASUREMENT,
                     EZB_ZCL_ATTR_REL_HUMIDITY_MEASUREMENT_MEASURED_VALUE_ID, &value);
    }
    if (co2_valid) {
        float value = co2_to_zcl(co2_ppm);
        publish_attr(EZB_ZCL_CLUSTER_ID_CARBON_DIOXIDE_MEASUREMENT,
                     EZB_ZCL_ATTR_CARBON_DIOXIDE_MEASUREMENT_MEASURED_VALUE_ID, &value);
    }
    if (voc_valid && voc_index >= 1 && voc_index <= 500) {
        float value = (float)voc_index;
        publish_attr(EZB_ZCL_CLUSTER_ID_ANALOG_INPUT, EZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID, &value);
    }
}

static void zigbee_task(void *arg)
{
    (void)arg;

    const esp_timer_create_args_t timer_args = {
        .callback = commissioning_timer_cb,
        .name = "zb_retry",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_retry_timer));

    const esp_zigbee_config_t config = {
        .device_config =
            {
                .device_type = EZB_NWK_DEVICE_TYPE_ROUTER,
                .install_code_policy = false,
                .zczr_config = {.max_children = ZIGBEE_MAX_CHILDREN},
            },
        .platform_config =
            {
                .storage_partition_name = "nvs",
                .radio_config = {.radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE},
            },
    };

    ESP_ERROR_CHECK(esp_zigbee_init(&config));
    apply_tx_power();
    ezb_aps_secur_enable_distributed_security(false);
    /* Primary mask is channels 11–26. A secondary mask of 0 is rejected, so leave it unset. */
    ESP_ERROR_CHECK(ezb_bdb_set_primary_channel_set(ZIGBEE_PRIMARY_CHANNEL_MASK));
    /*
     * On a reboot with a saved network, rejoin over the air instead of assuming
     * the network is still there. Without this, a router whose network is gone
     * (or whose earlier join never finished) sits silently on the old PAN.
     */
    ezb_bdb_set_router_rejoin_required(true);
    ESP_ERROR_CHECK(ezb_app_signal_add_handler(esp_zigbee_app_signal_handler));
    ESP_ERROR_CHECK(create_endpoint());
    ESP_ERROR_CHECK(esp_zigbee_start(false));

    esp_zigbee_launch_mainloop();
    esp_zigbee_deinit();
    vTaskDelete(NULL);
}

void zigbee_air_start(bool factory_reset)
{
    s_factory_reset_at_start = factory_reset;
    if (xTaskCreate(zigbee_task, "zigbee", 10240, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start the zigbee task");
    }
}
