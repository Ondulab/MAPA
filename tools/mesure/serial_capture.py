"""Capture la console série d'un nœud MAPA, après un reset matériel (RTS).

Usage : python serial_capture.py [-p PORT] [-b BAUD] [-t SECONDES] [--no-reset]
Nécessite pyserial : utiliser le Python d'ESP-IDF
(~/.espressif/python_env/idf5.5_py3.15_env/bin/python). Ne jamais lire le port
depuis deux programmes à la fois.
"""
import argparse, sys, time
import serial

ap = argparse.ArgumentParser()
ap.add_argument("-p", "--port", default="/dev/cu.usbserial-0001")
ap.add_argument("-b", "--baud", type=int, default=115200)
ap.add_argument("-t", "--seconds", type=float, default=15)
ap.add_argument("--no-reset", action="store_true")
a = ap.parse_args()

p = serial.Serial()
p.port = a.port; p.baudrate = a.baud; p.timeout = 0.2
p.dtr = False; p.rts = False
p.open()
if not a.no_reset:
    # EN (RTS) bas puis haut, IO0 (DTR) laissé haut : démarrage normal
    p.rts = True; time.sleep(0.15); p.rts = False
t = time.time(); buf = b""
while time.time() - t < a.seconds:
    buf += p.read(4096)
p.close()
sys.stdout.write(buf.decode("utf-8", "replace"))
