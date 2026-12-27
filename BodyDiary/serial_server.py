"""Body Diary UART input, localhost only. All cloud reads remain in onenet_server.py."""
import argparse
import threading
import time
import webbrowser
from pathlib import Path
import onenet_server as backend
from serial_transport import Board

ROOT=Path(__file__).resolve().parent

class SerialHandler(backend.DashboardHandler):
    def do_GET(self):
        if self.path.split('?')[0]=='/api/board':
            self._send_json(self.server.board.status())
            return
        super().do_GET()

    def _send_json(self,obj,status=200):
        if isinstance(obj,dict) and obj.get('source')=='onenet':
            obj=dict(obj,source='serial')
        super()._send_json(obj,status)

    def send_head(self):
        # Same template for both transports. Keep the USB source explicit.
        from io import BytesIO
        f=super().send_head()
        if f and f.name.endswith(('.js','.html')):
            body=f.read().decode('utf8')
            f.close()
            body=body.replace("'onenet'","'serial'").replace('onenet:', 'serial:')
            body=body.replace('OneNET 真实设备','USB 实板串口').replace('OneNET 属性：每 2 秒上报，页面每秒刷新。','串口数据，页面每秒刷新。')
            body=body.replace('MQTT 上报','USB 串口').replace('OneNET 物模型','FireWater').replace('onenet_server.py','serial_server.py')
            body=body.replace('OneNET 接口','本地串口').replace('OneNET 可以访问','本地服务运行中')
            body=body.replace('正在等待 OneNET 返回设备属性','正在等待串口数据').replace('正在读取 OneNET 数据','正在读取串口数据')
            body=body.replace('后端每约 2 秒调用 FireWater接口读取设备','后端每秒读取一次最新串口帧，来自设备')
            if f.name.endswith('.html'):
                body=body.replace('</body>','<script src="board-status.js"></script></body>')
            b=body.encode('utf8')
            return BytesIO(b)
        return f

    def send_header(self,k,v):
        if k.lower()=='content-length' and not self.path.startswith('/api/'):
            return
        super().send_header(k,v)

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--port',default='COM3')
    ap.add_argument('--vofa',type=int,default=0,help='只向本机转发 FireWater 数据，默认关闭')
    ap.add_argument('--http',type=int,default=8124)
    ap.add_argument('--no-open',action='store_true')
    args=ap.parse_args()
    cfg=dict(device_name=args.port,product_id='STM32F407VET6',stale_after_s=3,offline_after_s=5,
             gap_after_s=4,history_limit=600,hold_after_s=4,poll_interval_s=1)
    backend._add_mime_types()
    server=backend.LocalHTTPServer(('127.0.0.1',args.http),SerialHandler)
    board=Board(args.port,args.vofa)
    storage=backend.Storage(str(ROOT/'data'/'serial.sqlite3'))
    monitor=backend.Monitor(cfg,storage)
    monitor.read_properties=board.read_properties
    server.monitor=monitor
    server.storage=storage
    server.board=board
    server.dashboard_dir=backend.DASHBOARD_DIR
    reader=threading.Thread(target=board.run,daemon=True)
    reader.start()
    time.sleep(.6)
    poller=threading.Thread(target=backend.poll_loop,args=(monitor,1,board.stop),daemon=True)
    poller.start()
    url='http://127.0.0.1:%d/'%args.http
    print('Body Diary  '+args.port+'  '+url,flush=True)
    if not args.no_open:webbrowser.open(url)
    try:server.serve_forever()
    except KeyboardInterrupt:pass
    finally:
        board.stop.set()
        reader.join(3)
        poller.join(3)
        if board.mirror:board.mirror.close()
        server.server_close()
        storage.close()
if __name__=='__main__':main()

