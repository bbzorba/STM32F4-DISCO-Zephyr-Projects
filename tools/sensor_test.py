#!/usr/bin/env python3
"""Sensor tests on the STM32F407G-DISC1 over the micro-USB port (CN5). Runs with Python on Windows or Linux, needs pyserial.

  sensor_test.py upload file.apj uploader.py     uploader.py is the one of ArduPilot, Tools/scripts
  sensor_test.py monitor [seconds]

Upload works from a running sensor test, from ArduPilot and from its bootloader. Only sectors 4-11 are written.
"""
import subprocess
import sys
import time

import serial
from serial.tools import list_ports

TEST, ARDUPILOT = (0x2FE3, 0x0100), (0x1209, 0x5741)


def find(ids, seconds):
    end = time.time() + seconds
    while True:
        for p in list_ports.comports():
            if (p.vid, p.pid) in ids:
                return p.device, (p.vid, p.pid)
        if time.time() > end:
            return None, None
        time.sleep(0.2)


def upload(apj, uploader):
    port, kind = find((TEST, ARDUPILOT), 10)
    if port is None:
        sys.exit('No board found. Is the micro-USB cable (CN5) in, and is it a data cable?')
    if kind == TEST:
        print('sensor test on %s: restart into the bootloader' % port)
        with serial.Serial(port, 115200, timeout=1, write_timeout=2) as s:
            s.write(b'\rreboot -b\n')
            time.sleep(0.3)
        port, kind = find((ARDUPILOT,), 15)
        if port is None:
            sys.exit('The bootloader did not show up. Unplug the cable, plug it in and start the upload within 5 s.')
    print('bootloader or ArduPilot on', port)
    try:
        r = subprocess.run([sys.executable, uploader, '--port', port, apj], timeout=180).returncode
    except subprocess.TimeoutExpired:
        sys.exit('Upload stopped after 180 s')
    if r:
        sys.exit('Upload failed')
    print('Upload done')


def monitor(seconds):
    end = time.time() + seconds if seconds else None
    while end is None or time.time() < end:
        port, _ = find((TEST,), 15)
        if port is None:
            sys.exit('No sensor test found on USB')
        try:
            with serial.Serial(port, 115200, timeout=0.3) as s:
                s.dtr = True
                while end is None or time.time() < end:
                    sys.stdout.write(s.read(512).decode('ascii', 'replace'))
                    sys.stdout.flush()
        except (serial.SerialException, OSError):
            print('\n[connection lost, trying again]')
            time.sleep(1)


if __name__ == '__main__':
    a = sys.argv[1:]
    try:
        if len(a) == 3 and a[0] == 'upload':
            upload(a[1], a[2])
        elif a and a[0] == 'monitor' and len(a) < 3:
            monitor(float(a[1]) if len(a) == 2 else 0)
        else:
            sys.exit(__doc__)
    except KeyboardInterrupt:
        pass
