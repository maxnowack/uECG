#include "ble_link.h"

#include <string.h>
#include "nrf_sdh.h"
#include "nrf_sdh_ble.h"
#include "ble_gap.h"

#define LINK_CONN_CFG_TAG 1
#define ADV_INTERVAL_UNITS 160 //100 ms in 0.625 ms units

static uint8_t adv_handle = BLE_GAP_ADV_SET_HANDLE_NOT_SET;
static uint8_t adv_data[BLE_GAP_ADV_SET_DATA_SIZE_MAX];

//restarts advertising when the phone drops the link
static void on_ble_evt(ble_evt_t const *evt, void *context)
{
	(void)context;
	if(evt->header.evt_id == BLE_GAP_EVT_DISCONNECTED)
		sd_ble_gap_adv_start(adv_handle, LINK_CONN_CFG_TAG);
}
NRF_SDH_BLE_OBSERVER(ble_link_observer, 1, on_ble_evt, NULL);

//flags, the Heart Rate service and the complete name in one AD structure set
static uint16_t build_adv_data(const char *name)
{
	uint16_t len = 0;
	adv_data[len++] = 2;
	adv_data[len++] = BLE_GAP_AD_TYPE_FLAGS;
	adv_data[len++] = BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE;
	adv_data[len++] = 3;
	adv_data[len++] = BLE_GAP_AD_TYPE_16BIT_SERVICE_UUID_COMPLETE;
	adv_data[len++] = 0x0D;
	adv_data[len++] = 0x18;
	uint16_t name_len = (uint16_t)strlen(name);
	if(name_len > sizeof(adv_data) - len - 2) name_len = (uint16_t)(sizeof(adv_data) - len - 2);
	adv_data[len++] = (uint8_t)(name_len + 1);
	adv_data[len++] = BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME;
	memcpy(adv_data + len, name, name_len);
	return (uint16_t)(len + name_len);
}

uint32_t ble_link_init(const char *name)
{
	uint32_t err = nrf_sdh_enable_request();
	if(err) return err;
	uint32_t ram_start = 0;
	err = nrf_sdh_ble_default_cfg_set(LINK_CONN_CFG_TAG, &ram_start);
	if(err) return err;
	err = nrf_sdh_ble_enable(&ram_start); //NRF_ERROR_NO_MEM: RAM ORIGIN in uECG_sd.ld too low
	if(err) return err;

	ble_gap_conn_sec_mode_t open;
	BLE_GAP_CONN_SEC_MODE_SET_OPEN(&open);
	err = sd_ble_gap_device_name_set(&open, (uint8_t const *)name, (uint16_t)strlen(name));
	if(err) return err;

	ble_gap_adv_data_t data = {
		.adv_data = { .p_data = adv_data, .len = build_adv_data(name) },
		.scan_rsp_data = { .p_data = NULL, .len = 0 },
	};
	ble_gap_adv_params_t params = {
		.properties = { .type = BLE_GAP_ADV_TYPE_CONNECTABLE_SCANNABLE_UNDIRECTED },
		.interval = ADV_INTERVAL_UNITS,
		.duration = BLE_GAP_ADV_TIMEOUT_GENERAL_UNLIMITED,
		.filter_policy = BLE_GAP_ADV_FP_ANY,
		.primary_phy = BLE_GAP_PHY_1MBPS,
	};
	err = sd_ble_gap_adv_set_configure(&adv_handle, &data, &params);
	if(err) return err;
	return sd_ble_gap_adv_start(adv_handle, LINK_CONN_CFG_TAG);
}
