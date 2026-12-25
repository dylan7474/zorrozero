#!/usr/bin/env python3
"""How fast does the Pico take characters from the Amiga? python3 check_speed.py /dev/ttyACM0
The emulator sends them one at a time, so the first line matters: it must stay well above 11520 a second."""
import os,sys,time,termios,tty,fcntl
fd=os.open(sys.argv[1],os.O_RDWR|os.O_NOCTTY); tty.setraw(fd)
a=termios.tcgetattr(fd); a[4]=a[5]=termios.B115200; termios.tcsetattr(fd,termios.TCSANOW,a)
for size in (1,2,8,64):
    n=4000 if size<8 else 40000; d=b"\xc0"*size; t=time.monotonic(); w=0
    while w<n: w+=os.write(fd,d)
    termios.tcdrain(fd); t=time.monotonic()-t; print(f"{size:3} at a time: {n/t:8.0f} bytes a second, {n/size/t:6.0f} writes a second")
os.write(fd,b"AT\r"); time.sleep(.5); termios.tcflush(fd,termios.TCIFLUSH)
