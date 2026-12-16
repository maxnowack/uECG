#include "ble_link.h"

#include <string.h>
#include "nrf_sdh.h"
#include "nrf_sdh_ble.h"
#include "nrf_sdh_soc.h"
#include "ble_gap.h"
#include "ble_gatts.h"
#include "ble_dfu.h"
#include "nrf_pwr_mgmt.h"
#include "nrf_power.h"
#include "nrf_bootloader_info.h"
#include "ecg_long.h"

#define LINK_CONN_CFG_TAG	1
#define ADV_INTERVAL_UNITS	160	//100 ms in 0.625 ms units
#define HVN_QUEUE_SIZE		8	//notifications the SoftDevice holds per link
#define SHORT_SIZE			20
#define SETTINGS_SIZE		20
#define HEART_RATE_SIZE		12	//flags, BPM, up to 5 RR intervals

static uint8_t adv_handle = BLE_GAP_ADV_SET_HANDLE_NOT_SET;
static uint8_t adv_data[BLE_GAP_ADV_SET_DATA_SIZE_MAX];
static uint16_t conn_handle = BLE_CONN_HANDLE_INVALID;

static ble_gatts_char_handles_t notify_handles[BLE_CH_COUNT];
static ble_gatts_char_handles_t settings_handles;
static ble_gatts_char_handles_t battery_handles;
static volatile uint8_t subscribed[BLE_CH_COUNT];

static uint8_t settings_rx[SETTINGS_SIZE];
static volatile int settings_rx_len;

static volatile uint16_t att_mtu = BLE_GATT_ATT_MTU_DEFAULT;
static volatile uint16_t max_tx_octets = 27;
static volatile uint16_t conn_interval_units;
static volatile int8_t rssi;
static ble_link_stats_t stats;
static volatile uint8_t entering_bootloader = 0; //no advertising after the app's disconnect

//128-bit UUIDs as written above, most significant byte first
static const char *uuid_service = "93375900-F229-8B49-B397-44B5899B8600";
static const char *uuid_short = "FC7A850D-C1A5-F61F-0DA7-9995621FBD00";
static const char *uuid_long = "FC7A850D-C1A5-F61F-0DA7-9995621FBD01";
static const char *uuid_settings = "4AC2927D-0469-BD24-286C-ECFBA5CA9000";

static int hex(char c)
{
	if(c >= '0' && c <= '9') return c - '0';
	if(c >= 'a' && c <= 'f') return c - 'a' + 10;
	return c - 'A' + 10;
}

//registers the UUID's base with the SoftDevice: bytes 12 and 13 of the
//little-endian form (the third and fourth hex pair as written) are the
//16-bit part, so each of the four UUIDs here has a base of its own
static uint32_t vendor_uuid(const char *text, ble_uuid_t *out)
{
	ble_uuid128_t base;
	int n = 15;
	for(const char *p = text; *p && n >= 0; p++)
	{
		if(*p == '-') continue;
		base.uuid128[n--] = (uint8_t)(hex(p[0]) << 4 | hex(p[1]));
		p++;
	}
	out->uuid = (uint16_t)(base.uuid128[12] | base.uuid128[13] << 8);
	return sd_ble_uuid_vs_add(&base, &out->type);
}

static uint32_t add_char(uint16_t service, const ble_uuid_t *uuid, int read, int write, int notify,
	uint16_t max_len, ble_gatts_char_handles_t *handles)
{
	ble_gatts_char_md_t md = {0};
	md.char_props.read = read;
	md.char_props.write = write;
	md.char_props.notify = notify;
	ble_gatts_attr_md_t cccd = {0};
	BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd.read_perm);
	BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd.write_perm);
	cccd.vloc = BLE_GATTS_VLOC_STACK;
	if(notify) md.p_cccd_md = &cccd;

	ble_gatts_attr_md_t attr_md = {0};
	if(read) BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.read_perm);
	else BLE_GAP_CONN_SEC_MODE_SET_NO_ACCESS(&attr_md.read_perm);
	if(write) BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.write_perm);
	else BLE_GAP_CONN_SEC_MODE_SET_NO_ACCESS(&attr_md.write_perm);
	attr_md.vloc = BLE_GATTS_VLOC_STACK;
	attr_md.vlen = 1;

	static uint8_t zero[ECG_LONG_SIZE];
	ble_gatts_attr_t attr = {0};
	attr.p_uuid = uuid;
	attr.p_attr_md = &attr_md;
	attr.init_len = 1;
	attr.max_len = max_len;
	attr.p_value = zero;
	return sd_ble_gatts_characteristic_add(service, &md, &attr, handles);
}

static uint32_t build_gatt(void)
{
	uint32_t err;
	uint16_t service;
	ble_uuid_t uuid;

	//Heart Rate
	BLE_UUID_BLE_ASSIGN(uuid, 0x180D);
	err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY, &uuid, &service);
	if(err) return err;
	BLE_UUID_BLE_ASSIGN(uuid, 0x2A37);
	err = add_char(service, &uuid, 0, 0, 1, HEART_RATE_SIZE, &notify_handles[BLE_CH_HEART_RATE]);
	if(err) return err;

	//Battery
	BLE_UUID_BLE_ASSIGN(uuid, 0x180F);
	err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY, &uuid, &service);
	if(err) return err;
	BLE_UUID_BLE_ASSIGN(uuid, 0x2A19);
	err = add_char(service, &uuid, 1, 0, 0, 1, &battery_handles);
	if(err) return err;

	//uECG, in the order the firmware on urf_lib had
	err = vendor_uuid(uuid_service, &uuid);
	if(err) return err;
	err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY, &uuid, &service);
	if(err) return err;
	err = vendor_uuid(uuid_short, &uuid);
	if(err) return err;
	err = add_char(service, &uuid, 1, 0, 1, SHORT_SIZE, &notify_handles[BLE_CH_SHORT]);
	if(err) return err;
	err = vendor_uuid(uuid_settings, &uuid);
	if(err) return err;
	err = add_char(service, &uuid, 1, 1, 0, SETTINGS_SIZE, &settings_handles);
	if(err) return err;
	err = vendor_uuid(uuid_long, &uuid);
	if(err) return err;
	return add_char(service, &uuid, 1, 0, 1, ECG_LONG_SIZE, &notify_handles[BLE_CH_LONG]);
}

static void on_write(const ble_gatts_evt_write_t *w)
{
	for(int ch = 0; ch < BLE_CH_COUNT; ch++)
		if(w->handle == notify_handles[ch].cccd_handle && w->len == 2)
			subscribed[ch] = w->data[0] & 1;
	if(w->handle == settings_handles.value_handle)
	{
		int len = w->len < SETTINGS_SIZE ? w->len : SETTINGS_SIZE;
		memcpy(settings_rx, w->data, len);
		settings_rx_len = len; //the main loop takes it (ble_link_take_settings_write)
	}
}

static void on_ble_evt(ble_evt_t const *evt, void *context)
{
	(void)context;
	switch(evt->header.evt_id)
	{
	case BLE_GAP_EVT_CONNECTED:
		conn_handle = evt->evt.gap_evt.conn_handle;
		conn_interval_units = evt->evt.gap_evt.params.connected.conn_params.max_conn_interval;
		sd_ble_gap_rssi_start(conn_handle, 2, 3);
		break;
	case BLE_GAP_EVT_DISCONNECTED:
		conn_handle = BLE_CONN_HANDLE_INVALID;
		for(int ch = 0; ch < BLE_CH_COUNT; ch++) subscribed[ch] = 0;
		att_mtu = BLE_GATT_ATT_MTU_DEFAULT;
		max_tx_octets = 27;
		rssi = 0;
		stats.disconnects++;
		stats.last_disconnect_reason = evt->evt.gap_evt.params.disconnected.reason;
		if(!entering_bootloader) sd_ble_gap_adv_start(adv_handle, LINK_CONN_CFG_TAG);
		break;
	case BLE_GAP_EVT_CONN_PARAM_UPDATE:
		conn_interval_units = evt->evt.gap_evt.params.conn_param_update.conn_params.max_conn_interval;
		break;
	case BLE_GAP_EVT_PHY_UPDATE_REQUEST:
	{
		ble_gap_phys_t phys = { .tx_phys = BLE_GAP_PHY_AUTO, .rx_phys = BLE_GAP_PHY_AUTO };
		sd_ble_gap_phy_update(evt->evt.gap_evt.conn_handle, &phys);
		break;
	}
	case BLE_GAP_EVT_DATA_LENGTH_UPDATE_REQUEST:
		sd_ble_gap_data_length_update(evt->evt.gap_evt.conn_handle, NULL, NULL);
		break;
	case BLE_GAP_EVT_DATA_LENGTH_UPDATE:
		max_tx_octets = evt->evt.gap_evt.params.data_length_update.effective_params.max_tx_octets;
		break;
	case BLE_GAP_EVT_RSSI_CHANGED:
		rssi = evt->evt.gap_evt.params.rssi_changed.rssi;
		break;
	case BLE_GAP_EVT_SEC_PARAMS_REQUEST:
		//no pairing: settings are guarded by the button window (ADR 0004)
		sd_ble_gap_sec_params_reply(evt->evt.gap_evt.conn_handle, BLE_GAP_SEC_STATUS_PAIRING_NOT_SUPP, NULL, NULL);
		break;
	case BLE_GATTS_EVT_SYS_ATTR_MISSING:
		sd_ble_gatts_sys_attr_set(evt->evt.gatts_evt.conn_handle, NULL, 0, 0);
		break;
	case BLE_GATTS_EVT_EXCHANGE_MTU_REQUEST:
	{
		uint16_t want = evt->evt.gatts_evt.params.exchange_mtu_request.client_rx_mtu;
		uint16_t mtu = want < NRF_SDH_BLE_GATT_MAX_MTU_SIZE ? want : NRF_SDH_BLE_GATT_MAX_MTU_SIZE;
		if(mtu < BLE_GATT_ATT_MTU_DEFAULT) mtu = BLE_GATT_ATT_MTU_DEFAULT;
		sd_ble_gatts_exchange_mtu_reply(evt->evt.gatts_evt.conn_handle, NRF_SDH_BLE_GATT_MAX_MTU_SIZE);
		att_mtu = mtu;
		break;
	}
	case BLE_GATTS_EVT_WRITE:
		on_write(&evt->evt.gatts_evt.params.write);
		break;
	case BLE_GATTS_EVT_HVN_TX_COMPLETE:
		stats.completed += evt->evt.gatts_evt.params.hvn_tx_complete.count;
		break;
	case BLE_GATTC_EVT_TIMEOUT:
	case BLE_GATTS_EVT_TIMEOUT:
		sd_ble_gap_disconnect(conn_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
		break;
	default:
		break;
	}
}
NRF_SDH_BLE_OBSERVER(ble_link_observer, 1, on_ble_evt, NULL);

static void on_soc_evt(uint32_t evt, void *context)
{
	(void)context;
	if(evt == NRF_EVT_FLASH_OPERATION_SUCCESS) settings_store_flash_done(1);
	if(evt == NRF_EVT_FLASH_OPERATION_ERROR) settings_store_flash_done(0);
}
NRF_SDH_SOC_OBSERVER(ble_link_soc_observer, 1, on_soc_evt, NULL);

//Buttonless DFU (Nordic's service 0xFE59): the app asks the sensor to
//restart into the Secure DFU bootloader, which then takes the update.
static void on_dfu_evt(ble_dfu_buttonless_evt_type_t event)
{
	if(event == BLE_DFU_EVT_BOOTLOADER_ENTER_PREPARE)
	{
		entering_bootloader = 1;
		if(conn_handle != BLE_CONN_HANDLE_INVALID)
			sd_ble_gap_disconnect(conn_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
	}
	if(event == BLE_DFU_EVT_BOOTLOADER_ENTER_FAILED) entering_bootloader = 0;
}

//the power management restarts into the bootloader once the SoftDevice is
//off; the bootloader then skips the CRC of the application it just ran
static void on_sdh_state(nrf_sdh_state_evt_t state, void *context)
{
	(void)context;
	if(state == NRF_SDH_EVT_STATE_DISABLED)
	{
		nrf_power_gpregret2_set(BOOTLOADER_DFU_SKIP_CRC);
		nrf_pwr_mgmt_shutdown(NRF_PWR_MGMT_SHUTDOWN_GOTO_SYSOFF);
	}
}
NRF_SDH_STATE_OBSERVER(ble_link_state_observer, 0) =
{
	.handler = on_sdh_state,
};

//flags, the Heart Rate service and the complete name, as before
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
	uint32_t err = nrf_pwr_mgmt_init();
	if(err) return err;
	err = ble_dfu_buttonless_async_svci_init(); //before the SoftDevice: it talks to the bootloader
	if(err) return err;
	err = nrf_sdh_enable_request();
	if(err) return err;
	uint32_t ram_start = 0;
	err = nrf_sdh_ble_default_cfg_set(LINK_CONN_CFG_TAG, &ram_start);
	if(err) return err;
	ble_cfg_t cfg = {0};
	cfg.conn_cfg.conn_cfg_tag = LINK_CONN_CFG_TAG;
	cfg.conn_cfg.params.gatts_conn_cfg.hvn_tx_queue_size = HVN_QUEUE_SIZE;
	err = sd_ble_cfg_set(BLE_CONN_CFG_GATTS, &cfg, ram_start);
	if(err) return err;
	err = nrf_sdh_ble_enable(&ram_start); //NRF_ERROR_NO_MEM: RAM ORIGIN in uECG_sd.ld too low
	if(err) return err;

	ble_gap_conn_sec_mode_t open;
	BLE_GAP_CONN_SEC_MODE_SET_OPEN(&open);
	err = sd_ble_gap_device_name_set(&open, (uint8_t const *)name, (uint16_t)strlen(name));
	if(err) return err;
	err = sd_ble_gap_appearance_set(BLE_APPEARANCE_GENERIC_HEART_RATE_SENSOR);
	if(err) return err;
	err = build_gatt();
	if(err) return err;
	ble_dfu_buttonless_init_t dfu = { .evt_handler = on_dfu_evt };
	err = ble_dfu_buttonless_init(&dfu);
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

int ble_link_connected(void)
{
	return conn_handle != BLE_CONN_HANDLE_INVALID;
}

int ble_link_subscribed(eBleNotifyCh ch)
{
	return ble_link_connected() && subscribed[ch];
}

int ble_link_notify(eBleNotifyCh ch, const uint8_t *data, uint16_t len)
{
	if(!ble_link_subscribed(ch)) return 0;
	ble_gatts_hvx_params_t hvx = {0};
	hvx.handle = notify_handles[ch].value_handle;
	hvx.type = BLE_GATT_HVX_NOTIFICATION;
	hvx.p_len = &len;
	hvx.p_data = data;
	uint32_t err = sd_ble_gatts_hvx(conn_handle, &hvx);
	if(err == NRF_SUCCESS) { stats.queued++; return 1; }
	if(err == NRF_ERROR_RESOURCES) stats.queue_full++;
	return 0;
}

static void set_value(uint16_t handle, const uint8_t *data, uint16_t len)
{
	ble_gatts_value_t v = { .len = len, .offset = 0, .p_value = (uint8_t *)data };
	sd_ble_gatts_value_set(BLE_CONN_HANDLE_INVALID, handle, &v);
}

void ble_link_set_value(eBleNotifyCh ch, const uint8_t *data, uint16_t len)
{
	set_value(notify_handles[ch].value_handle, data, len);
}

void ble_link_set_settings_status(const uint8_t *data, uint16_t len)
{
	set_value(settings_handles.value_handle, data, len);
}

void ble_link_set_battery(uint8_t percent)
{
	set_value(battery_handles.value_handle, &percent, 1);
}

int ble_link_take_settings_write(uint8_t *buf, int max)
{
	int len = settings_rx_len;
	if(len <= 0) return 0;
	if(len > max) len = max;
	memcpy(buf, settings_rx, len);
	settings_rx_len = 0;
	return len;
}

int ble_link_mtu(void) { return att_mtu; }
int ble_link_max_tx_octets(void) { return max_tx_octets; }
int ble_link_conn_interval_units(void) { return conn_interval_units; }
int ble_link_rssi(void) { return rssi; }
const ble_link_stats_t *ble_link_stats(void) { return &stats; }
