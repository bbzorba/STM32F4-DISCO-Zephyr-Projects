#!/usr/bin/env python3
"""Packs a .bin for the ArduPilot bootloader of the STM32F407G-DISC1 (board ID 99): make_apj.py in.bin out.apj "text"."""
import base64
import json
import struct
import sys
import zlib

APP, SIZE = 0x08010000, 0xF0000
src, dst, text = sys.argv[1:4]
img = open(src, 'rb').read()
img += b'\xff' * (-len(img) % 4)
sp, pc = struct.unpack('<II', img[:8])
if not (0x10000000 < sp <= 0x10010000 or 0x20000000 < sp <= 0x20020000) or not APP <= pc < APP + len(img) or len(img) > SIZE:
    sys.exit('make_apj: %s is not linked for 0x%08x' % (src, APP))
json.dump({'board_id': 99, 'magic': 'APJFWv1', 'description': text, 'image': base64.b64encode(zlib.compress(img, 9)).decode(),
           'summary': text, 'version': '0.1', 'image_size': len(img), 'image_maxsize': SIZE, 'flash_free': SIZE - len(img),
           'git_identity': '', 'board_revision': 0, 'USBID': '0x1209/0x5741'}, open(dst, 'w'), indent=1)
print('wrote %s, %d bytes' % (dst, len(img)))
