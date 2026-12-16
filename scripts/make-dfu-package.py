#!/usr/bin/env python3
"""Builds a signed Secure DFU package for the application, the zip the app's
DFU library sends to the bootloader (workspace
docs/adr/0011-nordic-softdevice-and-secure-dfu.md).

It writes what Nordic's nrfutil `pkg generate` writes for an application
with ECDSA P-256 signing, without the tool: the init packet is the
protobuf of nrf5_sdk/components/libraries/bootloader/dfu/dfu-cc.proto,
the firmware hash and the signature halves little-endian, as
pc-nrfutil's package.py and signing.py order them. Standard library and
the openssl command only.

    make-dfu-package.py --app build/uECG5_sd.bin --key key.pem \
        --version 123 --out uECG5.zip
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import zipfile

SD_REQ_S132_7_2_0 = 0x0101  # FWID at 0x300C of s132_nrf52_7.2.0_softdevice.hex
HW_VERSION = 52             # NRF_DFU_HW_VERSION in bootloader/config/sdk_config.h

FW_TYPE_APPLICATION = 0
HASH_TYPE_SHA256 = 3
VALIDATE_GENERATED_CRC = 1
OP_CODE_INIT = 1
SIGNATURE_ECDSA_P256_SHA256 = 0


def varint(n):
	out = bytearray()
	while True:
		b = n & 0x7F
		n >>= 7
		out.append(b | (0x80 if n else 0))
		if not n:
			return bytes(out)


def field_varint(number, value):
	return varint(number << 3) + varint(value)


def field_bytes(number, value):
	return varint((number << 3) | 2) + varint(len(value)) + value


def init_command(app, version):
	digest = hashlib.sha256(app).digest()[::-1]
	hash_msg = field_varint(1, HASH_TYPE_SHA256) + field_bytes(2, digest)
	boot_validation = field_varint(1, VALIDATE_GENERATED_CRC) + field_bytes(2, b"")
	return (field_varint(1, version)
		+ field_varint(2, HW_VERSION)
		+ field_bytes(3, varint(SD_REQ_S132_7_2_0))  # packed repeated
		+ field_varint(4, FW_TYPE_APPLICATION)
		+ field_varint(5, 0)
		+ field_varint(6, 0)
		+ field_varint(7, len(app))
		+ field_bytes(8, hash_msg)
		+ field_varint(9, 0)
		+ field_bytes(10, boot_validation))


def der_int(data, pos):
	assert data[pos] == 0x02
	length = data[pos + 1]
	value = int.from_bytes(data[pos + 2:pos + 2 + length], "big")
	return value, pos + 2 + length


def sign(data, key):
	der = subprocess.run(["openssl", "dgst", "-sha256", "-sign", key],
		input=data, capture_output=True, check=True).stdout
	assert der[0] == 0x30
	r, pos = der_int(der, 2)
	s, _ = der_int(der, pos)
	return r.to_bytes(32, "big")[::-1] + s.to_bytes(32, "big")[::-1]


def verify(data, signature, key):
	"""Checks the signature against the key's public half, so a package that
	the bootloader would refuse is never written."""
	r = int.from_bytes(signature[:32][::-1], "big")
	s = int.from_bytes(signature[32:][::-1], "big")

	def der(v):
		b = v.to_bytes(33, "big").lstrip(b"\x00")
		if b[0] & 0x80:
			b = b"\x00" + b
		return b"\x02" + bytes([len(b)]) + b
	body = der(r) + der(s)
	with tempfile.TemporaryDirectory() as tmp:
		pub = os.path.join(tmp, "pub.pem")
		sig = os.path.join(tmp, "sig.der")
		subprocess.run(["openssl", "ec", "-in", key, "-pubout", "-out", pub],
			capture_output=True, check=True)
		with open(sig, "wb") as f:
			f.write(b"\x30" + bytes([len(body)]) + body)
		result = subprocess.run(["openssl", "dgst", "-sha256", "-verify", pub,
			"-signature", sig], input=data, capture_output=True)
	return result.returncode == 0


def main():
	p = argparse.ArgumentParser()
	p.add_argument("--app", required=True)
	p.add_argument("--key", required=True)
	p.add_argument("--version", required=True, type=int)
	p.add_argument("--out", required=True)
	a = p.parse_args()

	with open(a.app, "rb") as f:
		app = f.read()
	command = init_command(app, a.version)
	signature = sign(command, a.key)
	if not verify(command, signature, a.key):
		sys.exit("signature does not verify")
	signed = (field_bytes(1, field_varint(1, OP_CODE_INIT) + field_bytes(2, command))
		+ field_varint(2, SIGNATURE_ECDSA_P256_SHA256)
		+ field_bytes(3, signature))
	packet = field_bytes(2, signed)

	manifest = {"manifest": {"application": {"bin_file": "app.bin", "dat_file": "app.dat"}}}
	with zipfile.ZipFile(a.out, "w", zipfile.ZIP_DEFLATED) as z:
		z.writestr("manifest.json", json.dumps(manifest, indent=4, sort_keys=True))
		z.writestr("app.bin", app)
		z.writestr("app.dat", packet)
	print(f"wrote {a.out}: {len(app)} bytes, version {a.version}")


if __name__ == "__main__":
	main()
