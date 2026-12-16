//Host tests for ecg_long.c. The fixed packet below is also decoded by
//SickSinusAnalysis (UecgLongPacketTests.swift): change both together.
#include <stdio.h>
#include <stdlib.h>
#include "../ecg_long.h"

static int failures = 0;
#define CHECK(c) do { if(!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while(0)

static int scale_of_code(int code) { return code <= 100 ? code : 100 + (code - 100) * 4; }

//decode as the app does; returns the number of samples
static int decode(const uint8_t *b, int *v)
{
	int scale = scale_of_code(b[4]);
	int n = b[7];
	v[0] = (int16_t)((b[5] << 8) | b[6]);
	for(int i = 1; i < n; i++) v[i] = v[i-1] + (b[7 + i] - 128) * scale;
	return n;
}

//the fixed vector: a slow wave with one QRS-like spike
static void vector(int *s)
{
	for(int i = 0; i < ECG_LONG_SAMPLES; i++)
		s[i] = -1200 + i * 7 + (i % 5) * 3;
	s[20] += 900; s[21] += 2600; s[22] -= 700;
}

int main(void)
{
	int s[ECG_LONG_SAMPLES], v[ECG_LONG_SAMPLES];
	uint8_t b[ECG_LONG_SIZE];

	vector(s);
	CHECK(ecg_long_encode(s, ECG_LONG_FORMAT, 0xBEEF, 72, b) == ECG_LONG_SIZE);
	CHECK(b[0] == 9 && b[1] == 1 && b[2] == 0xBE && b[3] == 0xEF && b[7] == ECG_LONG_SAMPLES && b[56] == 72);
	CHECK(decode(b, v) == ECG_LONG_SAMPLES);
	int scale = scale_of_code(b[4]);
	for(int i = 0; i < ECG_LONG_SAMPLES; i++)
		CHECK(abs(v[i] - s[i]) <= scale / 2 + 1); //within half a step: no drift
	if(getenv("PRINT_VECTOR"))
	{
		for(int i = 0; i < ECG_LONG_SIZE; i++) printf("%d,", b[i]);
		printf("\n");
	}

	//scale 1 is lossless
	for(int i = 0; i < ECG_LONG_SAMPLES; i++) s[i] = 300 + (i * 37) % 100 - 50;
	ecg_long_encode(s, ECG_LONG_FORMAT, 1, 0, b);
	CHECK(b[4] == 1);
	decode(b, v);
	for(int i = 0; i < ECG_LONG_SAMPLES; i++) CHECK(v[i] == s[i]);

	//very large deltas use the coarse codes and still do not drift
	for(int i = 0; i < ECG_LONG_SAMPLES; i++) s[i] = (i % 2) ? 30000 : -30000;
	ecg_long_encode(s, ECG_LONG_FORMAT, 1, 0, b);
	CHECK(b[4] > 100);
	scale = scale_of_code(b[4]);
	decode(b, v);
	for(int i = 0; i < ECG_LONG_SAMPLES; i++) CHECK(abs(v[i] - s[i]) <= scale / 2 + 1);

	if(failures) { printf("ecg_long: %d failed\n", failures); return 1; }
	printf("ecg_long: all checks passed\n");
	return 0;
}
