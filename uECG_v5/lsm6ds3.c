//ST LSM6DS3TR-C driver (IMU of PCB v4.52), SPI 4-wire, shares the bus with the MCP3911.
//It fills the same sBMI160 struct as the BMI160 driver, so the rest of the firmware is
//unchanged: bmi160.c detects the chip at init and forwards its public calls here.
//Output layout matches the BMI160: gyro X/Y/Z then accel X/Y/Z, 16-bit little endian.

#include "lsm6ds3.h"
#include "bmi160.h"
#include "time_base.h"
#include "spim_functions.h"

#define LSM_WHO_AM_I		0x0F
#define LSM_CTRL1_XL		0x10
#define LSM_CTRL2_G			0x11
#define LSM_CTRL3_C			0x12
#define LSM_CTRL4_C			0x13
#define LSM_STATUS_REG		0x1E
#define LSM_OUT_TEMP_L		0x20
#define LSM_OUTX_L_G		0x22 //gyro X/Y/Z, then accel X/Y/Z at 0x28

#define LSM_READ			0x80

//CTRL3_C: BDU (no mixed old/new bytes in one read), IF_INC (auto-increment for burst reads)
#define LSM_CTRL3_VALUE		0x44
//CTRL4_C: I2C_disable. Without it the chip also listens for I2C on SCL/SDA, so MCP3911
//traffic on the shared SCLK/COPI lines can look like an I2C start + address and the LSM
//may pull COPI low, corrupting ADC transfers.
#define LSM_CTRL4_VALUE		0x04
//CTRL1_XL: ODR 52 Hz (0011), +-4 g (10)
#define LSM_CTRL1_VALUE		0x38
//CTRL2_G: ODR 52 Hz (0011), 500 dps (01)
#define LSM_CTRL2_VALUE		0x34

static void lsm_write_reg8(uint8_t reg, uint8_t value)
{
	spi_write_reg8(reg, value, bmi.CS);
}

static uint8_t lsm_read_reg8(uint8_t reg)
{
	return spi_read_reg8(reg | LSM_READ, bmi.CS);
}

int lsm6ds3_detect()
{
	return lsm_read_reg8(LSM_WHO_AM_I) == LSM6DS3_WHO_AM_I_VALUE;
}

//runtime setting (settings_store.c); a re-init keeps it
static int gyro_on = 1;

static void lsm_configure()
{
	lsm_write_reg8(LSM_CTRL4_C, LSM_CTRL4_VALUE); //first: get the I2C interface off the bus
	lsm_write_reg8(LSM_CTRL3_C, LSM_CTRL3_VALUE);
	lsm_write_reg8(LSM_CTRL1_XL, LSM_CTRL1_VALUE);
	lsm_write_reg8(LSM_CTRL2_G, gyro_on ? LSM_CTRL2_VALUE : 0); //0: gyroscope powered down
}

void lsm6ds3_set_gyro(int on)
{
	gyro_on = on;
	lsm_write_reg8(LSM_CTRL2_G, gyro_on ? LSM_CTRL2_VALUE : 0);
}

int lsm6ds3_gyro_is_on()
{
	return gyro_on;
}

void lsm6ds3_init()
{
	bmi.rawA2SI = 9.8f * 0.000122f; //0.122 mg/LSB at +-4 g
	bmi.rawG2SI = 0.0175f * 3.1415926f / 180.0f; //17.5 mdps/LSB at 500 dps, in rad/s
	lsm_write_reg8(LSM_CTRL4_C, LSM_CTRL4_VALUE);
	lsm_write_reg8(LSM_CTRL3_C, 0x01); //SW_RESET
	delay_ms(10);
	lsm_configure();
	delay_ms(100); //gyro turn-on time
}

int lsm6ds3_is_ok()
{
	//also checks that the configuration survived (e.g. after a brown-out)
	return lsm6ds3_detect() && lsm_read_reg8(LSM_CTRL1_XL) == LSM_CTRL1_VALUE;
}

void bmi160_read_cplt();
extern uint8_t bmi_spi_buf[32];

uint8_t lsm6ds3_read()
{
	uint8_t status = lsm_read_reg8(LSM_STATUS_REG);
	uint8_t needed = gyro_on ? 0b011 : 0b001; //gyro (GDA) if it runs, and accel (XLDA)
	if((status & needed) != needed) return 0;
	spi_read_buf(LSM_OUTX_L_G | LSM_READ, 12, bmi160_read_cplt, bmi_spi_buf, bmi.CS);
	return 1;
}

float lsm6ds3_read_temp()
{
	uint16_t be = spi_read_reg16(LSM_OUT_TEMP_L | LSM_READ, bmi.CS); //first byte (L) in the high half
	int16_t t = (int16_t)(((be & 0xFF) << 8) | (be >> 8));
	bmi.T = 25.0f + (float)t / 256.0f;
	return bmi.T;
}

void lsm6ds3_stop()
{
	lsm_write_reg8(LSM_CTRL1_XL, 0); //power-down
	lsm_write_reg8(LSM_CTRL2_G, 0);
}

void lsm6ds3_resume()
{
	lsm_configure();
}

static int reinit_stage = 0;
static uint32_t reinit_time = 0;

void lsm6ds3_reinit_start()
{
	reinit_stage = 1;
	reinit_time = millis();
}

//non-blocking re-initialization, called from the main loop until it returns 1
int lsm6ds3_reinit_done()
{
	uint32_t ms = millis();
	if(reinit_stage == 1)
	{
		lsm_write_reg8(LSM_CTRL4_C, LSM_CTRL4_VALUE);
		lsm_write_reg8(LSM_CTRL3_C, 0x01); //SW_RESET
		reinit_time = ms;
		reinit_stage = 2;
	}
	if(reinit_stage == 2 && ms - reinit_time > 10)
	{
		lsm_configure();
		reinit_time = ms;
		reinit_stage = 3;
	}
	if(reinit_stage == 3 && ms - reinit_time > 100)
		reinit_stage = 0;
	return reinit_stage == 0;
}
