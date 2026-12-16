/* Application on SoftDevice S132 7.2.0 (workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md).
   0x00000 MBR, 0x01000 SoftDevice, 0x26000 application, 0x77000 settings page
   (settings_store.c), 0x78000 bootloader, 0x7E000 MBR parameters, 0x7F000 bootloader settings.
   RAM: the SoftDevice takes what nrf_sdh_ble_enable() asks for below RAM ORIGIN. 0x20003000
   was too little on the device (2026-12-16: the radio never started); 0x4800 leaves the
   SoftDevice 18 KB, the application 46 KB (it needs 43 KB with stack and heap). */

SEARCH_DIR(.)
GROUP(-lgcc -lc -lnosys)

MEMORY
{
  FLASH (rx) : ORIGIN = 0x26000, LENGTH = 0x51000
  RAM (rwx) :  ORIGIN = 0x20004800, LENGTH = 0xB800
}

SECTIONS
{
  .sdh_soc_observers :
  {
    PROVIDE(__start_sdh_soc_observers = .);
    KEEP(*(SORT(.sdh_soc_observers*)))
    PROVIDE(__stop_sdh_soc_observers = .);
  } > FLASH
  .sdh_ble_observers :
  {
    PROVIDE(__start_sdh_ble_observers = .);
    KEEP(*(SORT(.sdh_ble_observers*)))
    PROVIDE(__stop_sdh_ble_observers = .);
  } > FLASH
  .sdh_req_observers :
  {
    PROVIDE(__start_sdh_req_observers = .);
    KEEP(*(SORT(.sdh_req_observers*)))
    PROVIDE(__stop_sdh_req_observers = .);
  } > FLASH
  .sdh_state_observers :
  {
    PROVIDE(__start_sdh_state_observers = .);
    KEEP(*(SORT(.sdh_state_observers*)))
    PROVIDE(__stop_sdh_state_observers = .);
  } > FLASH
  .sdh_stack_observers :
  {
    PROVIDE(__start_sdh_stack_observers = .);
    KEEP(*(SORT(.sdh_stack_observers*)))
    PROVIDE(__stop_sdh_stack_observers = .);
  } > FLASH
  .pwr_mgmt_data :
  {
    PROVIDE(__start_pwr_mgmt_data = .);
    KEEP(*(SORT(.pwr_mgmt_data*)))
    PROVIDE(__stop_pwr_mgmt_data = .);
  } > FLASH
} INSERT AFTER .text

INCLUDE "nrf_common.ld"
