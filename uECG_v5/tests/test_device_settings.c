//Host tests for device_settings.c: run `make test` in uECG_v5/.
#include <stdio.h>
#include <string.h>
#include "../device_settings.h"

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while(0)

static sDeviceSettings fresh(void)
{
	sDeviceSettings s;
	ds_init(&s, DS_FEATURES_DEFAULT);
	return s;
}

static void test_set_changes_active_only(void)
{
	sDeviceSettings s = fresh();
	uint8_t cmd[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 7, DS_PARAM_GYRO, 0, 1};
	CHECK(ds_command(&s, cmd, sizeof(cmd), 1) == DS_ACTION_APPLY);
	CHECK(s.active & DS_FEATURE(DS_PARAM_GYRO));
	CHECK(s.saved == DS_FEATURES_DEFAULT);
	CHECK(s.last_seq == 7 && s.last_cmd == DS_CMD_SET && s.last_result == DS_OK);

	uint8_t off[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 8, DS_PARAM_ALIVE_LED, 0, 0};
	CHECK(ds_command(&s, off, sizeof(off), 1) == DS_ACTION_APPLY);
	CHECK(!(s.active & DS_FEATURE(DS_PARAM_ALIVE_LED)));
	CHECK(!(DS_FEATURES_DEFAULT & DS_FEATURE(DS_PARAM_CPU_SLEEP))); //sleep only once switched on
}

static void test_save_and_reset(void)
{
	sDeviceSettings s = fresh();
	uint8_t set[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 1, DS_PARAM_SKIN, 0, 1};
	ds_command(&s, set, sizeof(set), 1);
	uint8_t save[] = {DS_PROTOCOL_VERSION, DS_CMD_SAVE, 2};
	CHECK(ds_command(&s, save, sizeof(save), 1) == DS_ACTION_SAVE);
	ds_saved(&s, 1);
	CHECK(s.saved == s.active);

	uint8_t reset[] = {DS_PROTOCOL_VERSION, DS_CMD_RESET, 3};
	CHECK(ds_command(&s, reset, sizeof(reset), 1) == DS_ACTION_APPLY);
	CHECK(s.active == DS_FEATURES_DEFAULT);
	CHECK(s.saved != s.active); //reset is not saved until DS_CMD_SAVE

	ds_command(&s, save, sizeof(save), 1);
	ds_saved(&s, 0);
	CHECK(s.last_result == DS_ERR_FLASH);
}

static void test_refusals(void)
{
	sDeviceSettings s = fresh();
	uint16_t before = s.active;

	uint8_t locked[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 1, DS_PARAM_GYRO, 0, 1};
	CHECK(ds_command(&s, locked, sizeof(locked), 0) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_LOCKED);

	uint8_t save_locked[] = {DS_PROTOCOL_VERSION, DS_CMD_SAVE, 1};
	CHECK(ds_command(&s, save_locked, sizeof(save_locked), 0) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_LOCKED);

	uint8_t reset_locked[] = {DS_PROTOCOL_VERSION, DS_CMD_RESET, 1};
	s.active = 0;
	CHECK(ds_command(&s, reset_locked, sizeof(reset_locked), 0) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_LOCKED && s.active == 0);
	s.active = before;

	uint8_t version[] = {2, DS_CMD_SET, 1, DS_PARAM_GYRO, 0, 1};
	CHECK(ds_command(&s, version, sizeof(version), 1) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_VERSION);

	uint8_t command[] = {DS_PROTOCOL_VERSION, 99, 1};
	CHECK(ds_command(&s, command, sizeof(command), 1) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_COMMAND);

	uint8_t params[] = {0, 5, 16, 17, 200, 255};
	for(unsigned i = 0; i < sizeof(params); i++)
	{
		uint8_t p[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 1, params[i], 0, 1};
		CHECK(ds_command(&s, p, sizeof(p), 1) == DS_ACTION_NONE);
		CHECK(s.last_result == DS_ERR_PARAM);
	}

	uint8_t values[][2] = {{0, 2}, {1, 0}, {255, 255}};
	for(unsigned i = 0; i < 3; i++)
	{
		uint8_t v[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 1, DS_PARAM_GYRO, values[i][0], values[i][1]};
		CHECK(ds_command(&s, v, sizeof(v), 1) == DS_ACTION_NONE);
		CHECK(s.last_result == DS_ERR_VALUE);
	}

	uint8_t short_set[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 1, DS_PARAM_GYRO, 1};
	CHECK(ds_command(&s, short_set, sizeof(short_set), 1) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_LENGTH);
	uint8_t tiny[] = {DS_PROTOCOL_VERSION, DS_CMD_GET};
	CHECK(ds_command(&s, tiny, sizeof(tiny), 1) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_ERR_LENGTH);
	CHECK(ds_command(&s, tiny, 0, 1) == DS_ACTION_NONE);

	CHECK(s.active == before);
}

static void test_get_works_locked(void)
{
	sDeviceSettings s = fresh();
	uint8_t get[] = {DS_PROTOCOL_VERSION, DS_CMD_GET, 42};
	CHECK(ds_command(&s, get, sizeof(get), 0) == DS_ACTION_NONE);
	CHECK(s.last_result == DS_OK && s.last_seq == 42);
}

static void test_record_round_trip_and_corruption(void)
{
	uint8_t rec[DS_RECORD_SIZE];
	uint16_t f = 0;
	ds_encode_record(DS_FEATURE(DS_PARAM_SKIN), rec);
	CHECK(ds_decode_record(rec, &f) && f == DS_FEATURE(DS_PARAM_SKIN));

	uint8_t erased[DS_RECORD_SIZE];
	memset(erased, 0xFF, sizeof(erased));
	CHECK(!ds_decode_record(erased, &f));

	for(int i = 0; i < DS_RECORD_SIZE; i++)
	{
		uint8_t bad[DS_RECORD_SIZE];
		memcpy(bad, rec, sizeof(bad));
		bad[i] ^= 0x01;
		CHECK(!ds_decode_record(bad, &f));
	}

	//bits a newer firmware saved are dropped, not applied
	ds_encode_record(0xFFFF, rec);
	CHECK(ds_decode_record(rec, &f) && f == DS_FEATURES_SUPPORTED);
}

static void test_status_packet(void)
{
	sDeviceSettings s = fresh();
	uint8_t set[] = {DS_PROTOCOL_VERSION, DS_CMD_SET, 9, DS_PARAM_GYRO, 0, 1};
	ds_command(&s, set, sizeof(set), 1);
	uint8_t buf[DS_STATUS_SIZE];
	ds_fill_status(&s, buf, 77, 0x1a2b3c4du);
	CHECK(buf[0] == 8 && buf[1] == DS_PROTOCOL_VERSION);
	CHECK(((buf[2] << 8) | buf[3]) == s.active);
	CHECK(((buf[4] << 8) | buf[5]) == DS_FEATURES_SUPPORTED);
	CHECK(((buf[6] << 8) | buf[7]) == s.saved);
	CHECK(buf[8] == 77 && buf[9] == 9 && buf[10] == DS_CMD_SET && buf[11] == DS_OK);
	CHECK(buf[12] == 0x1a && buf[13] == 0x2b && buf[14] == 0x3c && buf[15] == 0x4d);
}

int main(void)
{
	test_set_changes_active_only();
	test_save_and_reset();
	test_refusals();
	test_get_works_locked();
	test_record_round_trip_and_corruption();
	test_status_packet();
	//resend: up to DS_RESEND_MAX ids from byte 3, any other command gives 0
	{
		uint16_t ids[DS_RESEND_MAX];
		uint8_t one[] = {DS_PROTOCOL_VERSION, DS_CMD_RESEND, 0, 0x12, 0x34};
		CHECK(ds_resend_ids(one, sizeof(one), ids) == 1 && ids[0] == 0x1234);
		uint8_t many[3 + 2 * 10] = {DS_PROTOCOL_VERSION, DS_CMD_RESEND, 0};
		for(int i = 0; i < 10; i++) many[4 + 2 * i] = (uint8_t)i;
		CHECK(ds_resend_ids(many, sizeof(many), ids) == DS_RESEND_MAX && ids[7] == 7);
		uint8_t odd[] = {DS_PROTOCOL_VERSION, DS_CMD_RESEND, 0, 0x00, 0x01, 0x02};
		CHECK(ds_resend_ids(odd, sizeof(odd), ids) == 1);
		uint8_t empty[] = {DS_PROTOCOL_VERSION, DS_CMD_RESEND, 0, 0x01};
		CHECK(ds_resend_ids(empty, sizeof(empty), ids) == 0);
		uint8_t version[] = {DS_PROTOCOL_VERSION + 1, DS_CMD_RESEND, 0, 0x12, 0x34};
		CHECK(ds_resend_ids(version, sizeof(version), ids) == 0);
		uint8_t get[] = {DS_PROTOCOL_VERSION, DS_CMD_GET, 0, 0x12, 0x34};
		CHECK(ds_resend_ids(get, sizeof(get), ids) == 0);
	}

	if(failures) { printf("%d check(s) failed\n", failures); return 1; }
	printf("device_settings: all checks passed\n");
	return 0;
}
