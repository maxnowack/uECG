//Host tests for ecg_stream.c: filter response, numbering, ring order,
//overflow and rewind.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ecg_stream.h"

static int failures = 0;
#define CHECK(c) do { if(!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while(0)

static const double fs = 976.5625;
static uint32_t pos;

static void feed(int n, double freq, double amp)
{
	for(int i = 0; i < n; i++, pos++)
		ecg_stream_push((int)lround(amp * sin(2 * M_PI * freq * pos / fs)), pos, 60);
}

static int decode(const uint8_t *b, int *v, uint16_t *id)
{
	int code = b[4];
	int scale = code <= 100 ? code : 100 + (code - 100) * 4;
	int n = b[7];
	*id = (b[2] << 8) | b[3];
	v[0] = (int16_t)((b[5] << 8) | b[6]);
	for(int i = 1; i < n; i++) v[i] = v[i-1] + (b[7 + i] - 128) * scale;
	return n;
}

//amplitude of the 488 Hz output for a sine at freq, after settling
static double gain(double freq)
{
	ecg_stream_init();
	pos = 0;
	feed(4000, freq, 10000);
	uint8_t b[ECG_LONG_SIZE];
	int v[ECG_LONG_SAMPLES];
	uint16_t id;
	double peak = 0;
	int k = 0;
	while(ecg_stream_next(b))
		if(++k > 4) //skip the start
		{
			decode(b, v, &id);
			for(int i = 0; i < ECG_LONG_SAMPLES; i++) if(abs(v[i]) > peak) peak = abs(v[i]);
		}
	return peak / 10000;
}

int main(void)
{
	//filter: flat up to 150 Hz, aliases suppressed
	CHECK(fabs(gain(5) - 1) < 0.01);
	CHECK(fabs(gain(40) - 1) < 0.01);
	CHECK(fabs(gain(150) - 1) < 0.02);
	CHECK(gain(260) < 0.002);
	CHECK(gain(400) < 0.002);

	//numbering: sample j is ADC position 2j, the data id the newest plus one;
	//a ramp p -> p shows the positions directly (the filter keeps a ramp)
	ecg_stream_init();
	for(pos = 0; pos < 2000; pos++) ecg_stream_push(pos, pos, 60);
	uint8_t b[ECG_LONG_SIZE];
	int v[ECG_LONG_SAMPLES];
	uint16_t id;
	CHECK(ecg_stream_next(b) == ECG_LONG_SIZE);
	CHECK(b[0] == 9 && b[1] == 2);
	CHECK(ecg_stream_next(b) == ECG_LONG_SIZE); //the second packet: no start-up transient
	decode(b, v, &id);
	//(the filter starts at an odd wrapped position, so packets need not start at 0)
	for(int i = 0; i < ECG_LONG_SAMPLES; i++)
		CHECK(abs(v[i] - 2 * (id - ECG_LONG_SAMPLES + i)) <= 1);

	//order and each packet once, rewind
	ecg_stream_init();
	for(pos = 0; pos < ECG_STREAM_DELAY + 2 * ECG_LONG_SAMPLES * 5; pos++) ecg_stream_push(0, pos, 60);
	CHECK(ecg_stream_backlog() == 5);
	uint16_t ids[5];
	for(int i = 0; i < 5; i++) { ecg_stream_next(b); decode(b, v, &ids[i]); }
	for(int i = 1; i < 5; i++) CHECK((uint16_t)(ids[i] - ids[i-1]) == ECG_LONG_SAMPLES);
	CHECK(ecg_stream_next(b) == 0);
	ecg_stream_rewind(2);
	CHECK(ecg_stream_backlog() == 2);
	ecg_stream_next(b); decode(b, v, &id);
	CHECK(id == ids[3]);
	ecg_stream_rewind(100); //no further back than the ring holds
	CHECK(ecg_stream_backlog() == 5);
	CHECK(ecg_stream_taken() == 6); //five, then one after the rewind
	CHECK(ecg_stream_dropped() == 0);

	//overflow: the oldest are dropped, ids keep counting, the 16-bit id wraps
	ecg_stream_init();
	int total = ECG_STREAM_RING + 1000; //more than 65536 samples
	for(pos = 0; pos < ECG_STREAM_DELAY + 2u * ECG_LONG_SAMPLES * total; pos++) ecg_stream_push(0, pos, 60);
	CHECK(ecg_stream_backlog() == ECG_STREAM_RING);
	CHECK(ecg_stream_dropped() == 1000);
	ecg_stream_next(b); decode(b, v, &id);
	uint16_t first = id, prev = id;
	int steps_ok = 1;
	while(ecg_stream_next(b)) { decode(b, v, &id); if((uint16_t)(id - prev) != ECG_LONG_SAMPLES) steps_ok = 0; prev = id; }
	CHECK(steps_ok);
	CHECK((uint16_t)(prev - first) == (ECG_STREAM_RING - 1) * ECG_LONG_SAMPLES);

	//resend: a requested packet goes again before the next new one, once
	ecg_stream_init();
	for(pos = 0; pos < ECG_STREAM_DELAY + 2 * ECG_LONG_SAMPLES * 4; pos++) ecg_stream_push(0, pos, 60);
	uint16_t sent[4];
	for(int i = 0; i < 3; i++) { ecg_stream_next(b); decode(b, v, &sent[i]); }
	ecg_stream_request(sent[1]);
	ecg_stream_request(sent[1]); //asked twice: queued once
	ecg_stream_request(0x1234);  //not in the ring: ignored
	ecg_stream_next(b); decode(b, v, &id);
	CHECK(id == sent[1]);
	ecg_stream_next(b); decode(b, v, &id);
	CHECK((uint16_t)(id - sent[2]) == ECG_LONG_SAMPLES); //then the next new one
	CHECK(ecg_stream_next(b) == 0);
	CHECK(ecg_stream_requests() == 3);
	CHECK(ecg_stream_resent() == 1);
	//a packet not sent yet is not sent twice
	ecg_stream_init();
	for(pos = 0; pos < ECG_STREAM_DELAY + 2 * ECG_LONG_SAMPLES * 2; pos++) ecg_stream_push(0, pos, 60);
	ecg_stream_next(b); decode(b, v, &sent[0]);
	ecg_stream_request((uint16_t)(sent[0] + ECG_LONG_SAMPLES)); //queued, then skipped
	ecg_stream_next(b); decode(b, v, &id);
	CHECK(id == (uint16_t)(sent[0] + ECG_LONG_SAMPLES));
	CHECK(ecg_stream_next(b) == 0);
	CHECK(ecg_stream_resent() == 0);
	//at most ECG_STREAM_RESEND_QUEUE wait
	ecg_stream_init();
	for(pos = 0; pos < ECG_STREAM_DELAY + 2u * ECG_LONG_SAMPLES * 40; pos++) ecg_stream_push(0, pos, 60);
	uint16_t all[40];
	for(int i = 0; i < 40; i++) { ecg_stream_next(b); decode(b, v, &all[i]); }
	for(int i = 0; i < 20; i++) ecg_stream_request(all[i]);
	int again = 0;
	while(ecg_stream_next(b)) again++;
	CHECK(again == ECG_STREAM_RESEND_QUEUE);

	if(failures) { printf("ecg_stream: %d failed\n", failures); return 1; }
	printf("ecg_stream: all checks passed\n");
	return 0;
}
