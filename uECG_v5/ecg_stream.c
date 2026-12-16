#include "ecg_stream.h"

//Hamming-windowed sinc, cutoff 200 Hz at 976.5625 Hz, normalized to a gain
//of 1. Response: tests/test_ecg_stream.c.
static const float fir[ECG_STREAM_TAPS] = {
	0.000742789f, -0.001518431f, -0.002501902f, 0.001173310f, 0.006724696f, 0.002933928f,
	-0.011738029f, -0.014969363f, 0.010846419f, 0.035903221f, 0.007371148f, -0.061247744f,
	-0.063790589f, 0.082291653f, 0.302780560f, 0.409996667f, 0.302780560f, 0.082291653f,
	-0.063790589f, -0.061247744f, 0.007371148f, 0.035903221f, 0.010846419f, -0.014969363f,
	-0.011738029f, 0.002933928f, 0.006724696f, 0.001173310f, -0.002501902f, -0.001518431f,
	0.000742789f
};

static float hist[ECG_STREAM_TAPS];
static int hist_pos;
static int block[ECG_LONG_SAMPLES];
static int block_len;

static uint8_t ring[ECG_STREAM_RING][ECG_LONG_SIZE];
static uint32_t head; //packets written so far
static uint32_t next; //next packet to take
static uint32_t dropped;
static uint32_t taken;
static uint16_t ring_id[ECG_STREAM_RING]; //the id in each packet's header
static uint32_t queue[ECG_STREAM_RESEND_QUEUE]; //packet numbers to send again
static int queue_len;
static uint32_t requests;
static uint32_t resent;

void ecg_stream_init(void)
{
	for(int i = 0; i < ECG_STREAM_TAPS; i++) hist[i] = 0;
	hist_pos = 0;
	block_len = 0;
	head = 0;
	next = 0;
	dropped = 0;
	taken = 0;
	queue_len = 0;
	requests = 0;
	resent = 0;
}

static uint32_t oldest(void)
{
	return head > ECG_STREAM_RING ? head - ECG_STREAM_RING : 0;
}

void ecg_stream_push(int value, uint32_t pos976, uint8_t bpm)
{
	hist[hist_pos] = value;
	if(++hist_pos >= ECG_STREAM_TAPS) hist_pos = 0;
	//the filter's output now belongs to position pos976 - DELAY; keep the even ones
	uint32_t center = pos976 - ECG_STREAM_DELAY;
	if(center & 1) return;
	float acc = 0;
	int h = hist_pos; //oldest value
	for(int i = 0; i < ECG_STREAM_TAPS; i++)
	{
		acc += fir[i] * hist[h];
		if(++h >= ECG_STREAM_TAPS) h = 0;
	}
	block[block_len++] = (int)(acc >= 0 ? acc + 0.5f : acc - 0.5f);
	if(block_len < ECG_LONG_SAMPLES) return;
	block_len = 0;
	uint16_t data_id = (uint16_t)(center / 2 + 1);
	ecg_long_encode(block, ECG_LONG_FORMAT_488, data_id, bpm, ring[head % ECG_STREAM_RING]);
	ring_id[head % ECG_STREAM_RING] = data_id;
	head++;
	if(next < oldest()) //full: the oldest packet is gone
	{
		dropped += oldest() - next;
		next = oldest();
	}
}

int ecg_stream_next(uint8_t *out)
{
	while(queue_len > 0) //requested packets first, if the ring still holds them
	{
		uint32_t n = queue[0];
		queue_len--;
		for(int i = 0; i < queue_len; i++) queue[i] = queue[i + 1];
		if(n < oldest() || n >= next) continue; //gone, or not sent yet anyway
		const uint8_t *p = ring[n % ECG_STREAM_RING];
		for(int i = 0; i < ECG_LONG_SIZE; i++) out[i] = p[i];
		resent++;
		return ECG_LONG_SIZE;
	}
	if(next >= head) return 0;
	const uint8_t *p = ring[next % ECG_STREAM_RING];
	for(int i = 0; i < ECG_LONG_SIZE; i++) out[i] = p[i];
	next++;
	taken++;
	return ECG_LONG_SIZE;
}

void ecg_stream_rewind(int n)
{
	uint32_t back = next > (uint32_t)n ? next - n : 0;
	next = back < oldest() ? oldest() : back;
}

int ecg_stream_backlog(void)
{
	return head - next;
}

void ecg_stream_request(uint16_t id)
{
	requests++;
	if(queue_len >= ECG_STREAM_RESEND_QUEUE) return;
	//newest first: a missed packet is usually recent
	for(uint32_t n = next; n > oldest(); n--)
	{
		if(ring_id[(n - 1) % ECG_STREAM_RING] != id) continue;
		for(int i = 0; i < queue_len; i++) if(queue[i] == n - 1) return;
		queue[queue_len++] = n - 1;
		return;
	}
}

uint32_t ecg_stream_requests(void)
{
	return requests;
}

uint32_t ecg_stream_resent(void)
{
	return resent;
}

uint32_t ecg_stream_dropped(void)
{
	return dropped;
}

uint32_t ecg_stream_taken(void)
{
	return taken;
}
