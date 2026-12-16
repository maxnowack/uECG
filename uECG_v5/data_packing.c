#include "nrf.h"
#include "data_packing.h"
#include "board_config.h"
#include "ecg_processor.h"
#include "bmi160.h"
#include "ble_link.h"
#include "time_base.h"
#include "settings_store.h"
#include "ecg_stream.h"
#include "mcp3911.h"

uint8_t data_ecg_ch[96];

uint32_t ecg_pack_cnt = 0;
int imu_pack_div = 7;
int hrv_pack_div = 37;
int beats_pack_div = 13;

enum
{
	pack_ecg_short = 1,
	pack_imu_rr_short,
	pack_hrv_short,
	pack_ecg_imu,
	pack_ecg_rr,
	pack_ecg_hrv,
	// 20 bytes: type, format (1), beat id (16 bit, newest beat), then the
	// positions of the last BEAT_HIST_LEN beats, newest first, 32 bit each,
	// in ADC samples (976 Hz) on the BLE sample numbering (push_beat() in
	// ecg_processor.c); 0xFFFFFFFF = no beat yet. All big-endian. Sent every
	// beats_pack_div-th packet, so every beat arrives many times and a lost
	// packet loses nothing. Receivers that do not know type 7 ignore it.
	pack_beats_short = 7,
	// 20 bytes: the runtime settings (ds_fill_status() in device_settings.h),
	// zero-padded. Sent every 2 s and after each settings command, repeated
	// until the stack has notified it (settings_store.c).
	pack_settings = 8,
	// 20 bytes, diagnostics for finding where ECG packets are lost: type,
	// format (3), then the low 16 bits of these counters since start,
	// big-endian, in this order: notifications the phone acknowledged,
	// refused because the SoftDevice's queue was full, disconnects
	// (ble_link_stats_t in ble_link.h), ADC samples lost because no read
	// followed the data-ready pulse (mcp3911.c), stream packets taken for sending,
	// dropped from the full ring, packets the app asked for again, packets
	// sent again (ecg_stream.h), then the stream backlog (8 bit, capped at
	// 255) and the HCI reason of the last disconnect. Every 10th side packet
	// (2 s). Format 2 is the firmware on urf_lib (link-layer counters),
	// format 1 was only in test firmware of 2026-12-16. Receivers that do
	// not know type 10 ignore it.
	pack_link_stats = 10
};

static int fill_link_stats_buf(uint8_t *buf)
{
	const ble_link_stats_t *s = ble_link_stats();
	uint32_t v[8] = {s->completed, s->queue_full, s->disconnects, mcp3911_missed(), ecg_stream_taken(),
		ecg_stream_dropped(), ecg_stream_requests(), ecg_stream_resent()};
	int pp = 0;
	buf[pp++] = 3; // format
	for(int n = 0; n < 8; n++)
	{
		buf[pp++] = v[n]>>8;
		buf[pp++] = v[n];
	}
	int backlog = ecg_stream_backlog();
	buf[pp++] = backlog > 255 ? 255 : backlog;
	buf[pp++] = s->last_disconnect_reason;
	return pp; // 19
}

int fill_beats_buf(uint8_t *buf)
{
	int pp = 0;
	buf[pp++] = 1; // format
	buf[pp++] = ecg_params.beat_id>>8;
	buf[pp++] = ecg_params.beat_id;
	for(int n = 0; n < BEAT_HIST_LEN; n++)
	{
		uint32_t pos = ecg_params.beat_pos[n];
		buf[pp++] = pos>>24;
		buf[pp++] = pos>>16;
		buf[pp++] = pos>>8;
		buf[pp++] = pos;
	}
	return pp; // 19
}

int fill_imu_buf(uint8_t *buf)
{
	int pp = 0;
	buf[pp++] = bmi.raX>>8;
	buf[pp++] = bmi.raX;
	buf[pp++] = bmi.raY>>8;
	buf[pp++] = bmi.raY;
	buf[pp++] = bmi.raZ>>8;
	buf[pp++] = bmi.raZ;
	buf[pp++] = bmi.rwX>>8;
	buf[pp++] = bmi.rwX;
	buf[pp++] = bmi.rwY>>8;
	buf[pp++] = bmi.rwY;
	buf[pp++] = bmi.rwZ>>8;
	buf[pp++] = bmi.rwZ;
	int temp = bmi.T * 10;
	buf[pp++] = temp>>8;
	buf[pp++] = temp;
	int steps = bmi.step_cnt;
	buf[pp++] = steps>>8;
	buf[pp++] = steps;
	return pp;
}
int fill_rr_buf(uint8_t *buf)
{
	int pp = 0;
	buf[pp++] = ecg_params.rr_id;
	uint16_t rr1 = get_RR(1);
	uint16_t rr2 = get_RR(2);
	buf[pp++] = rr1>>8;
	buf[pp++] = rr1;
	buf[pp++] = rr2>>8;
	buf[pp++] = rr2;
	buf[pp++] = ecg_params.BPM_normal;
	buf[pp++] = ecg_params.BPM_momentary;
	buf[pp++] = ecg_params.skin_parameter>>8;
	buf[pp++] = ecg_params.skin_parameter;
	int sdrr = hrv_params.sdrr;
	int rmssd = hrv_params.rmssd;
	buf[pp++] = sdrr>>8;
	buf[pp++] = sdrr;
	buf[pp++] = rmssd>>8;
	buf[pp++] = rmssd;
	buf[pp++] = r_detector.R_time>>8;
	buf[pp++] = r_detector.R_time;
	buf[pp++] = (dev_state.battery_mv - 2000)/10;
	return pp;
}
int fill_imu_rr_buf(uint8_t *buf)
{
	int pp = 0;
	uint16_t aX = (bmi.raX+32768)>>4;
	uint16_t aY = (bmi.raY+32768)>>4;
	uint16_t aZ = (bmi.raZ+32768)>>4;
	uint16_t wX = (bmi.rwX+32768)>>4;
	uint16_t wY = (bmi.rwY+32768)>>4;
	uint16_t wZ = (bmi.rwZ+32768)>>4;
	buf[pp++] = aX>>4;//8 higher bits
	buf[pp++] = (aX<<4) | (aY>>8); //4+4 bits
	buf[pp++] = aY; //8 lower bits
	buf[pp++] = aZ>>4;
	buf[pp++] = (aZ<<4) | (wX>>8);
	buf[pp++] = wX;
	buf[pp++] = wY>>4;
	buf[pp++] = (wY<<4) | (wZ>>8);
	buf[pp++] = wZ;
	//9 bytes used	
	int temp = bmi.T * 10 - 200; //we are interested in body temperature, so +20...+45 C is enough
	if(temp < 0) temp = 0;
	if(temp > 255) temp = 255;
	buf[pp++] = temp;
	int steps = bmi.step_cnt;
	buf[pp++] = steps>>8;
	buf[pp++] = steps;
	//12 bytes used	
	buf[pp++] = ecg_params.rr_id;
	uint16_t rr1 = get_RR(1);
	uint16_t rr2 = get_RR(2);
	if(rr1 > 0xFFF) rr1 = 0xFFF;
	if(rr2 > 0xFFF) rr2 = 0xFFF;
	buf[pp++] = rr1>>4;
	buf[pp++] = (rr1<<4) | (rr2>>8);
	buf[pp++] = rr2;
	//16 bytes used
	buf[pp++] = ecg_params.BPM_normal;
	buf[pp++] = ecg_params.skin_parameter>>8;
	buf[pp++] = ecg_params.skin_parameter;
	//19 bytes used	
	return pp;
}
int fill_hrv_buf(uint8_t *buf)
{
	int pp = 0;
	for(int n = 0; n < 15; n++)
		buf[pp++] = hrv_params.pNN_norm[n];
	//15 bytes used
	int sdrr = hrv_params.sdrr;
	int rmssd = hrv_params.rmssd;
	if(sdrr > 0xFFF) sdrr = 0xFFF; //both should be <4095 for correct signal
	if(rmssd > 0xFFF) rmssd = 0xFFF;
	buf[pp++] = sdrr>>4;
	buf[pp++] = (sdrr<<4) | (rmssd>>8);
	buf[pp++] = rmssd;
	//18 bytes used
//	int rdet = r_detector.R_time;
//	if(rdet > 255) rdet = 255;
//	buf[pp++] = rdet; //no room for detector info ((
	buf[pp++] = (dev_state.battery_mv - 2000)/10;
	return pp;
}

int data_prepare_ble_conn()
{
	int our_mtu = ble_link_mtu();
//	if(our_mtu < 40)
	if(1) //for now, use only short MTUs even if device supports more
	{
		ecg_pack_cnt++;
		data_ecg_ch[0] = pack_ecg_short;
		if(settings_store_status_pending())
		{
			for(int x = 0; x < 20; x++) data_ecg_ch[x] = 0;
			settings_store_fill_status(data_ecg_ch);
		}
		else if(ecg_pack_cnt%imu_pack_div == 0)
		{
			data_ecg_ch[0] = pack_imu_rr_short;
			fill_imu_rr_buf(data_ecg_ch+1);
		}
		else if(ecg_pack_cnt%hrv_pack_div == 0)
		{
			data_ecg_ch[0] = pack_hrv_short;
			fill_hrv_buf(data_ecg_ch+1);
		}
		else if(ecg_pack_cnt%beats_pack_div == 0)
		{
			data_ecg_ch[0] = pack_beats_short;
			fill_beats_buf(data_ecg_ch+1);
		}
		else
		{
			int ecg_points = 13;//20 - 1 type - 2 data id - 2 first point - 1 bpm - 1 scale = 13 data points

			int pos = ecg_params.ble_buf_pos - ecg_points - 1;
			if(pos < 0) pos += ecg_params.ble_buf_len;
			data_ecg_ch[0] = pack_ecg_short;
			int pp = 1;
			data_ecg_ch[pp++] = ecg_params.ble_data_id>>8;
			data_ecg_ch[pp++] = ecg_params.ble_data_id;
			int v_start = ecg_params.data_buffer_ble[pos];

			int cur_scale = 1;
			int max_dv = 0;
			int min_dv = 0;
			int prev_v = v_start;
			pos = ecg_params.ble_buf_pos - ecg_points;
			if(pos < 0) pos += ecg_params.ble_buf_len;
			int start_pos = pos;
			for(int n = 0; n < ecg_points; n++)
			{
				int v = ecg_params.data_buffer_ble[pos];
				int dv = v - prev_v;
				prev_v = v;
				if(dv > max_dv) max_dv = dv;
				if(dv < min_dv) min_dv = dv;
				if(++pos >= ecg_params.ble_buf_len) pos = 0;
			}
			int sp = 1 + (max_dv / 127);
			int sn = 1 - (min_dv / 127);
			if(sp > sn) cur_scale = sp;
			else cur_scale = sn;
			int scale_code = cur_scale;
			if(scale_code > 100) scale_code = 100 + (scale_code-100) / 4;
			data_ecg_ch[pp++] = scale_code;

			data_ecg_ch[pp++] = v_start>>8;
			data_ecg_ch[pp++] = v_start;

			prev_v = v_start;
			pos = start_pos;
			for(int n = 0; n < ecg_points; n++)
			{
				int v = ecg_params.data_buffer_ble[pos];
				int dv = v - prev_v;
				prev_v = v;
				data_ecg_ch[pp++] = 128 + (dv / cur_scale);
				if(++pos >= ecg_params.ble_buf_len) pos = 0;
			}
			data_ecg_ch[pp++] = ecg_params.BPM_momentary;
		}
		return 20;
	}
	else
	{
		int header_sz = 2;
		int add_sz = 16;
		int ecg_sz = our_mtu - add_sz - header_sz;
		int pack_type = pack_ecg_imu;
		ecg_pack_cnt++;
		if(ecg_pack_cnt%7 == 0) pack_type = pack_ecg_rr;
		if(ecg_pack_cnt%19 == 0) pack_type = pack_ecg_hrv;
		data_ecg_ch[0] = pack_type;
		data_ecg_ch[1] = ecg_sz;
		int pp = 2;
		int ecg_points = (ecg_sz-2)/2;
		int pos = ecg_params.ble_buf_pos - ecg_points - 1;
		if(pos < 0) pos += ecg_params.ble_buf_len;
		data_ecg_ch[pp++] = ecg_params.ble_data_id>>8;
		data_ecg_ch[pp++] = ecg_params.ble_data_id;
		for(int n = 0; n < ecg_points; n++)
		{
			data_ecg_ch[pp++] = ecg_params.data_buffer_ble[pos]>>8;
			data_ecg_ch[pp++] = ecg_params.data_buffer_ble[pos];
			if(++pos >= ecg_params.ble_buf_len) pos = 0;
		}
		if(pack_type == pack_ecg_imu)
			pp += fill_imu_buf(data_ecg_ch+pp);
		if(pack_type == pack_ecg_rr)
			pp += fill_rr_buf(data_ecg_ch+pp);
		if(pack_type == pack_ecg_hrv)
		{
			data_ecg_ch[pp++] = hrv_params.pNN_bins;
			for(int n = 0; n < hrv_params.pNN_bins; n++)
				data_ecg_ch[pp++] = hrv_params.pNN_norm[n];
		}
		return pp;
	}
}

uint8_t *data_get_ble_ecg_ch()
{
	return data_ecg_ch;
}

//The packets beside the ECG while the ECG goes as the 488 Hz stream
//(ecg_stream.h): settings when pending, else IMU, beats, IMU, beats, HRV.
//The caller paces them (radio_functions.c), so they take few connection
//events from the stream.
int side_pack_cnt = 0;
void data_prepare_ble_side()
{
	for(int x = 0; x < 20; x++) data_ecg_ch[x] = 0;
	if(settings_store_status_pending())
	{
		settings_store_fill_status(data_ecg_ch);
		return;
	}
	side_pack_cnt++;
	if(side_pack_cnt % 10 == 4) //a beats slot: they repeat the last beats anyway
	{
		data_ecg_ch[0] = pack_link_stats;
		fill_link_stats_buf(data_ecg_ch+1);
	}
	else if(side_pack_cnt % 5 == 0)
	{
		data_ecg_ch[0] = pack_hrv_short;
		fill_hrv_buf(data_ecg_ch+1);
	}
	else if(side_pack_cnt % 2)
	{
		data_ecg_ch[0] = pack_imu_rr_short;
		fill_imu_rr_buf(data_ecg_ch+1);
	}
	else
	{
		data_ecg_ch[0] = pack_beats_short;
		fill_beats_buf(data_ecg_ch+1);
	}
}



