#include "device_settings.h"

#define DS_RECORD_MAGIC		0x53534455u //"UDSS"
#define DS_RECORD_FORMAT	1
#define DS_PACKET_TYPE		8 //pack_settings in data_packing.h

void ds_init(sDeviceSettings *s, uint16_t saved)
{
	s->saved = saved & DS_FEATURES_SUPPORTED;
	s->active = s->saved;
	s->last_seq = 0;
	s->last_cmd = 0;
	s->last_result = DS_OK;
}

static eDsAction ds_result(sDeviceSettings *s, uint8_t result, eDsAction action)
{
	s->last_result = result;
	return result == DS_OK ? action : DS_ACTION_NONE;
}

eDsAction ds_command(sDeviceSettings *s, const uint8_t *buf, int len, int unlocked)
{
	if(len < 3)
	{
		s->last_cmd = 0;
		return ds_result(s, DS_ERR_LENGTH, DS_ACTION_NONE);
	}
	s->last_seq = buf[2];
	s->last_cmd = buf[1];
	if(buf[0] != DS_PROTOCOL_VERSION) return ds_result(s, DS_ERR_VERSION, DS_ACTION_NONE);

	uint8_t cmd = buf[1];
	if(cmd == DS_CMD_GET) return ds_result(s, DS_OK, DS_ACTION_NONE);
	if(cmd != DS_CMD_SET && cmd != DS_CMD_SAVE && cmd != DS_CMD_RESET)
		return ds_result(s, DS_ERR_COMMAND, DS_ACTION_NONE);
	if(!unlocked) return ds_result(s, DS_ERR_LOCKED, DS_ACTION_NONE);

	if(cmd == DS_CMD_SAVE) return ds_result(s, DS_OK, DS_ACTION_SAVE);
	if(cmd == DS_CMD_RESET)
	{
		s->active = DS_FEATURES_DEFAULT;
		return ds_result(s, DS_OK, DS_ACTION_APPLY);
	}

	//DS_CMD_SET
	if(len < 6) return ds_result(s, DS_ERR_LENGTH, DS_ACTION_NONE);
	uint8_t param = buf[3];
	uint16_t value = (buf[4] << 8) | buf[5];
	if(param < 1 || param > 16 || !(DS_FEATURES_SUPPORTED & DS_FEATURE(param)))
		return ds_result(s, DS_ERR_PARAM, DS_ACTION_NONE);
	if(value > 1) return ds_result(s, DS_ERR_VALUE, DS_ACTION_NONE);
	if(value) s->active |= DS_FEATURE(param);
	else s->active &= ~DS_FEATURE(param);
	return ds_result(s, DS_OK, DS_ACTION_APPLY);
}

int ds_resend_ids(const uint8_t *buf, int len, uint16_t *ids)
{
	if(len < 5 || buf[0] != DS_PROTOCOL_VERSION || buf[1] != DS_CMD_RESEND) return 0;
	int n = (len - 3) / 2;
	if(n > DS_RESEND_MAX) n = DS_RESEND_MAX;
	for(int i = 0; i < n; i++)
		ids[i] = (uint16_t)(buf[3 + 2 * i] << 8 | buf[4 + 2 * i]);
	return n;
}

void ds_saved(sDeviceSettings *s, int ok)
{
	if(ok)
		s->saved = s->active;
	else
		s->last_result = DS_ERR_FLASH;
}

static uint32_t ds_crc32(const uint8_t *data, int len)
{
	uint32_t crc = 0xFFFFFFFFu;
	for(int i = 0; i < len; i++)
	{
		crc ^= data[i];
		for(int b = 0; b < 8; b++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void ds_encode_record(uint16_t features, uint8_t *out)
{
	put32(out, DS_RECORD_MAGIC);
	out[4] = DS_RECORD_FORMAT;
	out[5] = 0;
	out[6] = features;
	out[7] = features >> 8;
	put32(out + 8, ds_crc32(out, 8));
}

int ds_decode_record(const uint8_t *in, uint16_t *features)
{
	if(get32(in) != DS_RECORD_MAGIC) return 0;
	if(in[4] != DS_RECORD_FORMAT) return 0;
	if(get32(in + 8) != ds_crc32(in, 8)) return 0;
	*features = (in[6] | (in[7] << 8)) & DS_FEATURES_SUPPORTED;
	return 1;
}

void ds_fill_status(const sDeviceSettings *s, uint8_t *buf, uint8_t unlock_seconds, uint32_t build_id)
{
	buf[0] = DS_PACKET_TYPE;
	buf[1] = DS_PROTOCOL_VERSION;
	buf[2] = s->active >> 8;
	buf[3] = s->active;
	buf[4] = DS_FEATURES_SUPPORTED >> 8;
	buf[5] = DS_FEATURES_SUPPORTED & 0xFF;
	buf[6] = s->saved >> 8;
	buf[7] = s->saved;
	buf[8] = unlock_seconds;
	buf[9] = s->last_seq;
	buf[10] = s->last_cmd;
	buf[11] = s->last_result;
	buf[12] = build_id >> 24;
	buf[13] = build_id >> 16;
	buf[14] = build_id >> 8;
	buf[15] = build_id;
}
