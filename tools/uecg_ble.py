#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["bleak>=0.22"]
# ///
"""Read live data from a uECG (firmware uECG_v5) over Bluetooth LE on a computer.

Usage:
    uv run tools/uecg_ble.py                 # scan, connect, print status, record CSVs
    uv run tools/uecg_ble.py --scan          # only list nearby uECG devices
    uv run --with matplotlib tools/uecg_ble.py --plot   # plus a live ECG plot

Writes into recordings/<timestamp>/:
    ecg.csv  sample, t_s, value     ECG at 976.6/8 = 122 Hz (the rate the firmware sends over BLE)
    rr.csv   t_s, rr_id, rr_ms, bpm
    imu.csv  t_s, ax, ay, az, gx, gy, gz (raw counts, 12 bit), temp_c, steps
    hrv.csv  t_s, sdrr, rmssd, battery_mv, pnn0..pnn14
    beats.csv  t_s, beat_id, pos_976, sample, phase   the sensor's beats (firmware with
             packet type 7): pos_976 in ADC samples (976.6 Hz); the beat lies in ECG
             sample `sample` (= pos_976 // 8, same numbering as ecg.csv) at `phase` (0..7)

Packet format: see data_prepare_ble_conn() and fill_imu_rr_buf()/fill_hrv_buf()/
fill_beats_buf() in uECG_v5/data_packing.c.
"""

import argparse
import asyncio
import csv
import os
import shutil
import sys
import time
from collections import deque
from datetime import datetime

from bleak import BleakClient, BleakScanner

ECG_RATE_HZ = 976.5625 / 8
HR_MEASUREMENT = "00002a37-0000-1000-8000-00805f9b34fb"
BATTERY_LEVEL = "00002a19-0000-1000-8000-00805f9b34fb"

PACK_ECG = 1
PACK_IMU_RR = 2
PACK_HRV = 3
PACK_BEATS = 7
NO_BEAT = 0xFFFFFFFF


def s16(hi, lo):
    v = (hi << 8) | lo
    return v - 0x10000 if v & 0x8000 else v


class Decoder:
    def __init__(self, outdir):
        self.t0 = time.monotonic()
        self.last_id = None       # last unwrapped ECG sample id written
        self.pending = {}         # sample id -> (position in packet, value)
        self.id_offset = 0
        self.prev_raw_id = None
        self.ecg_tail = deque(maxlen=int(ECG_RATE_HZ * 8))
        self.samples = 0
        self.packets = {PACK_ECG: 0, PACK_IMU_RR: 0, PACK_HRV: 0, PACK_BEATS: 0}
        self.beat_id = None       # unwrapped id of the newest beat written
        self.beat_offset = 0
        self.beat_prev_raw = None
        self.beats = 0
        self.bpm = None
        self.bpm_mom = None
        self.rr = None
        self.last_rr_id = None
        self.battery_mv = None
        self.steps = None
        self.temp = None
        self.acc = None
        self.lost = 0
        os.makedirs(outdir, exist_ok=True)
        self.files = {}
        self.w = {}
        for name, header in (
            ("ecg", ["sample", "t_s", "value"]),
            ("rr", ["t_s", "rr_id", "rr_ms", "bpm"]),
            ("imu", ["t_s", "ax", "ay", "az", "gx", "gy", "gz", "temp_c", "steps", "skin"]),
            ("hrv", ["t_s", "sdrr", "rmssd", "battery_mv"] + [f"pnn{i}" for i in range(15)]),
            ("beats", ["t_s", "beat_id", "pos_976", "sample", "phase"]),
        ):
            f = open(os.path.join(outdir, name + ".csv"), "w", newline="")
            self.files[name] = f
            self.w[name] = csv.writer(f)
            self.w[name].writerow(header)

    def now(self):
        return round(time.monotonic() - self.t0, 3)

    def close(self):
        if self.pending:
            self.flush(max(self.pending))
        for f in self.files.values():
            f.close()

    def unwrap(self, raw_id):
        # ble_data_id is a 16-bit counter
        if self.prev_raw_id is not None and raw_id < self.prev_raw_id and self.prev_raw_id - raw_id > 0x8000:
            self.id_offset += 0x10000
        self.prev_raw_id = raw_id
        return raw_id + self.id_offset

    def feed(self, data: bytearray):
        if len(data) < 20:
            return
        kind = data[0]
        if kind in self.packets:
            self.packets[kind] += 1
        if kind == PACK_ECG:
            self.ecg(data)
        elif kind == PACK_IMU_RR:
            self.imu_rr(data)
        elif kind == PACK_HRV:
            self.hrv(data)
        elif kind == PACK_BEATS:
            self.beat_packet(data)

    def ecg(self, d):
        data_id = self.unwrap((d[1] << 8) | d[2])
        code = d[3]
        scale = code if code <= 100 else 100 + (code - 100) * 4
        v = s16(d[4], d[5])  # sample data_id - 14, exact
        values = []
        for n in range(13):
            v += (d[6 + n] - 128) * scale
            values.append(v)
        self.bpm_mom = d[19]
        first_id = data_id - 13  # ids of the 13 points: data_id-13 .. data_id-1
        # Packets overlap. Each value is a running sum of rounded differences, so the copy
        # closest to the exact start value (smallest n) is the most accurate one: keep that.
        for n, val in enumerate(values):
            sid = first_id + n
            if self.last_id is not None and sid <= self.last_id:
                continue
            best = self.pending.get(sid)
            if best is None or n < best[0]:
                self.pending[sid] = (n, val)
        # later packets start at first_id or later: everything before it is final
        self.flush(first_id - 1)

    def flush(self, upto):
        t = self.now()
        for sid in sorted(k for k in self.pending if k <= upto):
            n, val = self.pending.pop(sid)
            if self.last_id is not None and sid > self.last_id + 1:
                self.lost += sid - self.last_id - 1
            self.w["ecg"].writerow([sid, t, val])
            self.ecg_tail.append(val)
            self.samples += 1
            self.last_id = sid

    def imu_rr(self, d):
        b = d[1:]
        aX = (b[0] << 4) | (b[1] >> 4)
        aY = ((b[1] & 0x0F) << 8) | b[2]
        aZ = (b[3] << 4) | (b[4] >> 4)
        wX = ((b[4] & 0x0F) << 8) | b[5]
        wY = (b[6] << 4) | (b[7] >> 4)
        wZ = ((b[7] & 0x0F) << 8) | b[8]
        center = lambda x: x - 2048  # firmware sends (raw + 32768) >> 4
        temp = (b[9] + 200) / 10.0
        steps = (b[10] << 8) | b[11]
        rr_id = b[12]
        rr1 = (b[13] << 4) | (b[14] >> 4)
        bpm = b[16]
        skin = (b[17] << 8) | b[18]
        t = self.now()
        self.w["imu"].writerow([t, center(aX), center(aY), center(aZ), center(wX), center(wY), center(wZ), temp, steps, skin])
        self.bpm, self.steps, self.temp = bpm, steps, temp
        self.acc = (center(aX), center(aY), center(aZ))
        if rr_id != self.last_rr_id:
            if self.last_rr_id is not None:
                self.w["rr"].writerow([t, rr_id, rr1, bpm])
                self.rr = rr1
            self.last_rr_id = rr_id

    def hrv(self, d):
        b = d[1:]
        pnn = list(b[0:15])
        sdrr = (b[15] << 4) | (b[16] >> 4)
        rmssd = ((b[16] & 0x0F) << 8) | b[17]
        self.battery_mv = b[18] * 10 + 2000
        self.w["hrv"].writerow([self.now(), sdrr, rmssd, self.battery_mv] + pnn)

    def beat_packet(self, d):
        # type, format, beat id (16 bit, newest), 4 positions (32 bit, newest first)
        if d[1] != 1:
            return
        raw = (d[2] << 8) | d[3]
        if self.beat_prev_raw is not None and raw < self.beat_prev_raw and self.beat_prev_raw - raw > 0x8000:
            self.beat_offset += 0x10000
        self.beat_prev_raw = raw
        newest = raw + self.beat_offset
        t = self.now()
        rows = []
        for n in range(4):
            pos = int.from_bytes(d[4 + 4 * n:8 + 4 * n], "big")
            bid = newest - n
            if pos == NO_BEAT or bid <= 0:
                break
            if self.beat_id is not None and bid <= self.beat_id:
                break
            rows.append([t, bid, pos, pos // 8, pos % 8])
        for row in reversed(rows):
            self.w["beats"].writerow(row)
            self.beats += 1
        if rows:
            self.beat_id = newest

    def status(self):
        lost_pct = 100.0 * self.lost / max(self.samples + self.lost, 1)
        dash = lambda v: "-" if v is None else v
        return (f"{self.now():6.0f}s  EKG {self.samples} ({lost_pct:.1f}% verloren)  "
                f"HF {dash(self.bpm)}  RR {dash(self.rr)} ms  "
                f"Akku {dash(self.battery_mv)} mV  Schritte {dash(self.steps)}  "
                f"Sensor-Schläge {self.beats}")


async def find_device(name_filter, timeout):
    found = await BleakScanner.discover(timeout=timeout, return_adv=True)
    hits = []
    for dev, adv in found.values():
        name = adv.local_name or dev.name or ""
        services = [s.lower() for s in (adv.service_uuids or [])]
        if name_filter.lower() in name.lower() or (not name and "0000180d-0000-1000-8000-00805f9b34fb" in services):
            hits.append((dev, adv, name))
    hits.sort(key=lambda h: h[1].rssi or -999, reverse=True)
    return hits


async def run(args):
    print(f"Suche nach Geräten mit „{args.name}“ ({args.scan_time:.0f} s) …")
    hits = await find_device(args.name, args.scan_time)
    if not hits:
        print("Kein Gerät gefunden. Ist es an (blauer Blitz alle 4 s) und nicht mit dem Handy verbunden?")
        return 1
    for dev, adv, name in hits:
        print(f"  {name or '(ohne Namen)'}  {dev.address}  RSSI {adv.rssi} dBm")
    if args.scan:
        return 0

    dev = hits[0][0]
    outdir = os.path.join(args.out, datetime.now().strftime("%Y-%m-%d_%H%M%S"))
    dec = Decoder(outdir)
    print(f"Verbinde mit {dev.address} …")
    disconnected = asyncio.Event()
    async with BleakClient(dev, disconnected_callback=lambda c: disconnected.set()) as client:
        notify_chars = []
        for service in client.services:
            for ch in service.characteristics:
                if "notify" in ch.properties and ch.uuid.lower() != HR_MEASUREMENT:
                    notify_chars.append(ch)
        if not notify_chars:
            print("Keine Datenkanäle gefunden.")
            return 1

        def on_data(_ch, data):
            dec.feed(data)
            if plot_queue is not None:
                plot_queue.append(1)

        plot_queue = deque(maxlen=1) if args.plot else None
        for ch in notify_chars:
            try:
                await client.start_notify(ch, on_data)
            except Exception as exc:  # some characteristics may refuse, the ECG one is what matters
                print(f"  {ch.uuid}: {exc}")
        print(f"Verbunden. Aufnahme in {outdir}  (Strg+C beendet)")

        fig = line = None
        if args.plot:
            import matplotlib.pyplot as plt
            plt.ion()
            fig, ax = plt.subplots(figsize=(11, 3.5))
            (line,) = ax.plot([], [], lw=0.9)
            ax.set_xlabel("s")
            ax.set_title("uECG live")

        last_print = 0.0
        try:
            while not disconnected.is_set():
                await asyncio.sleep(0.05 if args.plot else 0.25)
                if time.monotonic() - last_print >= 1.0:
                    last_print = time.monotonic()
                    line_txt = dec.status()
                    width = shutil.get_terminal_size((100, 20)).columns - 1
                    print("\r" + line_txt[:width] + "\033[K", end="", flush=True)
                    for f in dec.files.values():
                        f.flush()
                if args.plot and dec.ecg_tail:
                    y = list(dec.ecg_tail)
                    x = [i / ECG_RATE_HZ for i in range(len(y))]
                    line.set_data(x, y)
                    ax = line.axes
                    ax.set_xlim(0, max(x[-1], 1))
                    lo, hi = min(y), max(y)
                    pad = max((hi - lo) * 0.1, 10)
                    ax.set_ylim(lo - pad, hi + pad)
                    fig.canvas.draw_idle()
                    fig.canvas.flush_events()
        except (KeyboardInterrupt, asyncio.CancelledError):
            pass
        finally:
            print()
            if disconnected.is_set():
                print("Verbindung getrennt.")
            dec.close()
            print(f"Gespeichert in {outdir}")
    return 0


def main():
    p = argparse.ArgumentParser(description="uECG-Daten per Bluetooth LE lesen und als CSV speichern")
    p.add_argument("--name", default="uECG", help="Teil des Gerätenamens (Standard: uECG)")
    p.add_argument("--scan", action="store_true", help="nur suchen, nicht verbinden")
    p.add_argument("--scan-time", type=float, default=6.0, help="Suchdauer in Sekunden")
    p.add_argument("--out", default="recordings", help="Zielordner für die Aufnahmen")
    p.add_argument("--plot", action="store_true", help="Live-Plot (braucht matplotlib)")
    args = p.parse_args()
    try:
        sys.exit(asyncio.run(run(args)))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
