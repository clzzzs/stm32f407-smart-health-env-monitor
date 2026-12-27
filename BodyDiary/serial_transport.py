"""Local, read-only measurement bridge. Writes only time and telemetry requests."""
import sys
import time
import math
import socket
import threading
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent/'vendor'))
import serial

class LocalFireWater:
    """One-way, loopback-only FireWater fan-out. A slow client must not block UART."""
    def __init__(self, port):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.bind(('127.0.0.1', port))
        self.server.listen(4)
        self.server.setblocking(False)
        self.clients = set()

    def send(self, parts):
        try:
            client, _ = self.server.accept()
        except OSError:
            pass
        else:
            if len(self.clients) >= 4:
                client.close()
            else:
                client.setblocking(False)
                client.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                self.clients.add(client)
        if not self.clients:
            return
        packet = (','.join(parts) + '\n').encode('ascii')
        for c in tuple(self.clients):
            try:
                c.sendall(packet)
            except OSError:
                self.clients.remove(c)
                c.close()

    def close(self):
        for client in self.clients:
            client.close()
        self.clients.clear()
        self.server.close()


class Board:
    def __init__(self, port, vofa=0):
        self.mirror = LocalFireWater(vofa) if vofa else None
        self.port=port
        self.lock=threading.Lock()
        self.row=None
        self.ctrl={}
        self.stamp=0
        self.status_at=0
        self.error=''
        self.packets=0
        self.good_hr=0
        self.good_spo2=0
        self.peak_ir=0
        self.loss=0
        self.seq=None
        self.stop=threading.Event()

    def consume(self, raw):
        parts=raw.strip().split(',')
        now=time.time()
        if parts[0]=='#BOARD' and len(parts)==11:
            names=('scene_id','alarm_level','tenths','wifi','mqtt','reply','accepted','backlog','join_error','stage')
            status=dict(zip(names,map(int,parts[1:])))
            with self.lock:
                self.ctrl=status
                self.status_at=now
            return
        if len(parts)!=13:
            return
        values=tuple(map(float,parts))
        if not all(map(math.isfinite,values)):return
        ir,_,_,_,hr,oxygen,t,h,lux,finger,night,bits,seq=values
        if finger not in (0,1) or night not in (-1,0,1):return
        flags=int(bits)
        if flags<0 or flags>255 or not 0<=seq<=65535:return
        if self.mirror:self.mirror.send(parts)
        row=dict(finger_present=bool(finger and flags&1),hr_valid=bool(finger and flags&2),
                 spo2_valid=bool(finger and flags&4),dht_valid=bool(flags&8),lux_valid=bool(flags&16))
        if row['hr_valid']:row['heart_rate']=int(hr)
        if row['spo2_valid']:row['spo2']=int(oxygen)
        if row['dht_valid']:row.update(temperature=t,humidity=h)
        if row['lux_valid']:row['illuminance']=lux
        if flags&32 and flags&16 and night>=0:row['is_night']=bool(night)
        with self.lock:
            if self.seq is not None and (self.seq+1)%65536!=seq:self.loss+=1
            self.seq=int(seq)
            self.row=row
            self.packets+=1
            self.good_hr+=int(row['hr_valid'])
            self.good_spo2+=int(row['spo2_valid'])
            self.peak_ir=max(int(ir),self.peak_ir)
            self.stamp=int(now*1000)
            self.error=''

    def read_properties(self):
        with self.lock:
            if not self.row or time.time()*1000-self.stamp>3000:
                raise RuntimeError(self.error or '等待实板串口数据')
            values=self.row.copy()
            if self.status_at+5>time.time():
                values.update(scene_id=self.ctrl['scene_id'],alarm_level=self.ctrl['alarm_level'],
                              target_temp=self.ctrl['tenths']/10)
            return [dict(identifier=k,time=self.stamp,value=v) for k,v in values.items()]

    def status(self):
        with self.lock:
            return dict(source='serial',port=self.port,frames=self.packets,gaps=self.loss,
                        hr_frames=self.good_hr,spo2_frames=self.good_spo2,peak_ir=self.peak_ir,
                        fresh=self.stamp>time.time()*1000-3000,**(self.ctrl if self.status_at+5>time.time() else {}))

    def run(self):
        while not self.stop.is_set():
            try:
                with serial.Serial(self.port,115200,timeout=.3,write_timeout=.5) as s:
                    next_req=next_time=0
                    while not self.stop.is_set():
                        now=time.monotonic()
                        if now>=next_req:
                            s.write(b'BOARD\n')
                            next_req=now+6
                        if now>=next_time:
                            s.write(time.strftime('TIME %H:%M:%S\n').encode('ascii'))
                            next_time=now+60
                        try:self.consume(s.readline().decode('ascii'))
                        except (ValueError,OverflowError,UnicodeError):pass
            except (OSError,serial.SerialException):
                with self.lock:self.error='串口断开或被其他程序占用'
                self.stop.wait(2)

