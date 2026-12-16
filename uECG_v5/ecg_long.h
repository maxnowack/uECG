//Long ECG packet, type 9 (workspace docs/adr/0007-long-ecg-packets.md).
//Plain C without hardware access: tests/test_ecg_long.c checks it on the host,
//and SickSinusAnalysis/UecgParser.swift decodes the same bytes.
//
//57 bytes, big-endian:
//  0 type 9, 1 format (1 = 122 Hz, 2 = 488 Hz), 2-3 data id of the newest sample, 4 scale code
//  (1-100 = scale, above: 100 + 4 per step), 5-6 first sample (signed),
//  7 sample count n, 8.. n-1 deltas (byte - 128, times scale), then BPM.
//Each delta is taken against the value the receiver reconstructs, so
//rounding never adds up along the packet.
#ifndef ECG_LONG_H
#define ECG_LONG_H

#include <stdint.h>

#define ECG_LONG_TYPE		9
#define ECG_LONG_FORMAT		1 //122 Hz, packets overlap (only firmware 9a2bd4f)
#define ECG_LONG_FORMAT_488	2 //488 Hz, each sample once (ecg_stream.h)
#define ECG_LONG_SIZE		57
#define ECG_LONG_SAMPLES	(ECG_LONG_SIZE - 8) //49: header 7, BPM 1, n-1 deltas plus the first sample

//samples: ECG_LONG_SAMPLES values, oldest first; returns ECG_LONG_SIZE
int ecg_long_encode(const int *samples, uint8_t format, uint16_t data_id, uint8_t bpm, uint8_t *out);

#endif
