#include "ecg_long.h"

static int scale_of_code(int code)
{
	return code <= 100 ? code : 100 + (code - 100) * 4;
}

int ecg_long_encode(const int *samples, uint8_t format, uint16_t data_id, uint8_t bpm, uint8_t *out)
{
	int n = ECG_LONG_SAMPLES;
	int max_dv = 0;
	for(int i = 1; i < n; i++)
	{
		int dv = samples[i] - samples[i-1];
		if(dv < 0) dv = -dv;
		if(dv > max_dv) max_dv = dv;
	}
	//smallest scale whose step range holds the largest delta (one step spare
	//for the reconstruction error), rounded up to one the code can express
	int scale = 1 + (max_dv + 1) / 127;
	int code = scale <= 100 ? scale : 100 + (scale - 100 + 3) / 4;
	if(code > 255) code = 255;
	scale = scale_of_code(code);

	int first = samples[0];
	if(first > 32767) first = 32767;
	if(first < -32768) first = -32768;

	int p = 0;
	out[p++] = ECG_LONG_TYPE;
	out[p++] = format;
	out[p++] = data_id >> 8;
	out[p++] = data_id;
	out[p++] = code;
	out[p++] = (uint16_t)first >> 8;
	out[p++] = (uint16_t)first;
	out[p++] = n;
	int rec = first;
	for(int i = 1; i < n; i++)
	{
		int diff = samples[i] - rec;
		//round to the nearest step
		int q = diff >= 0 ? (diff + scale / 2) / scale : -((-diff + scale / 2) / scale);
		if(q > 127) q = 127;
		if(q < -128) q = -128;
		rec += q * scale;
		out[p++] = 128 + q;
	}
	out[p++] = bpm;
	return p;
}
