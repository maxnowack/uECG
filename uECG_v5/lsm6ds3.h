#ifndef LSM6DS3_H
#define LSM6DS3_H

#include <stdint.h>

#define LSM6DS3_WHO_AM_I_VALUE 0x6A //LSM6DS3TR-C (also LSM6DSL)

int lsm6ds3_detect();
void lsm6ds3_init();
int lsm6ds3_is_ok();
uint8_t lsm6ds3_read();
float lsm6ds3_read_temp();
void lsm6ds3_stop();
void lsm6ds3_resume();
void lsm6ds3_reinit_start();
int lsm6ds3_reinit_done();
void lsm6ds3_set_gyro(int on);
int lsm6ds3_gyro_is_on();

#endif
