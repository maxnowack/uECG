//nRF5 SDK configuration for the uECG application on SoftDevice S132
//(workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md). Only the
//modules the firmware builds in are configured; everything else stays off.
#ifndef SDK_CONFIG_H
#define SDK_CONFIG_H

//SoftDevice handler, events dispatched from the SoftDevice interrupt
#define NRF_SDH_ENABLED 1
#define NRF_SDH_DISPATCH_MODEL 0
#define NRF_SDH_REQ_OBSERVER_PRIO_LEVELS 2
#define NRF_SDH_STATE_OBSERVER_PRIO_LEVELS 2
#define NRF_SDH_STACK_OBSERVER_PRIO_LEVELS 2
#define CLOCK_CONFIG_STATE_OBSERVER_PRIO 0
#define POWER_CONFIG_STATE_OBSERVER_PRIO 0
#define RNG_CONFIG_STATE_OBSERVER_PRIO 0

//the board has no 32 kHz crystal (LFCLKSRC = 0 before): RC oscillator,
//calibrated every 4 s, and every 8th time even without a temperature change
#define NRF_SDH_CLOCK_LF_SRC 0
#define NRF_SDH_CLOCK_LF_RC_CTIV 16
#define NRF_SDH_CLOCK_LF_RC_TEMP_CTIV 2
#define NRF_SDH_CLOCK_LF_ACCURACY 1 //500 ppm, required for the RC oscillator

//BLE: one link as peripheral, long packets (ADR 0007, 0008)
#define NRF_SDH_BLE_ENABLED 1
#define NRF_SDH_BLE_PERIPHERAL_LINK_COUNT 1
#define NRF_SDH_BLE_CENTRAL_LINK_COUNT 0
#define NRF_SDH_BLE_TOTAL_LINK_COUNT 1
#define NRF_SDH_BLE_GAP_DATA_LENGTH 251
#define NRF_SDH_BLE_GAP_EVENT_LENGTH 6 //7.5 ms of each connection event for this link
#define NRF_SDH_BLE_GATT_MAX_MTU_SIZE 247
#define NRF_SDH_BLE_GATTS_ATTR_TAB_SIZE 1408
#define NRF_SDH_BLE_VS_UUID_COUNT 5 //the four uECG UUIDs and the DFU service's
#define NRF_SDH_BLE_SERVICE_CHANGED 1 //the table changes with an update: tells a phone that cached it
#define NRF_SDH_BLE_OBSERVER_PRIO_LEVELS 4
#define NRF_SDH_BLE_STACK_OBSERVER_PRIO 0

#define NRF_SDH_SOC_ENABLED 1
#define NRF_SDH_SOC_OBSERVER_PRIO_LEVELS 2
#define NRF_SDH_SOC_STACK_OBSERVER_PRIO 0

//Buttonless DFU without bonds: the app writes "enter bootloader", the
//sensor answers and restarts into the Secure DFU bootloader (ADR 0011)
#define BLE_DFU_ENABLED 1
#define NRF_DFU_BLE_BUTTONLESS_SUPPORTS_BONDS 0
#define NRF_DFU_TRANSPORT_BLE 1
#define BLE_DFU_BLE_OBSERVER_PRIO 2
#define BLE_DFU_SOC_OBSERVER_PRIO 1
#define NRF_PWR_MGMT_ENABLED 1
#define NRF_PWR_MGMT_CONFIG_DEBUG_PIN_ENABLED 0
#define NRF_PWR_MGMT_CONFIG_CPU_USAGE_MONITOR_ENABLED 0
#define NRF_PWR_MGMT_CONFIG_STANDBY_TIMEOUT_ENABLED 0
#define NRF_PWR_MGMT_CONFIG_FPU_SUPPORT_ENABLED 1
#define NRF_PWR_MGMT_CONFIG_AUTO_SHUTDOWN_RETRY 0 //needs app_timer; no handler here refuses the shutdown
#define NRF_PWR_MGMT_CONFIG_USE_SCHEDULER 0
#define NRF_PWR_MGMT_CONFIG_HANDLER_PRIORITY_COUNT 3

#define NRF_SECTION_ITER_ENABLED 1
#define NRF_LOG_ENABLED 0

#endif
