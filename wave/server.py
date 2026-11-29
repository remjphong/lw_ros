import json, os, re, statistics, subprocess, threading
from pathlib import Path
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
root=Path(__file__).resolve().parent
gate=threading.Lock()

def experiment(mode):
    q=subprocess.Popen(['qemu-system-arm','-M','lm3s6965evb','-display','none','-monitor','none','-serial','stdio','-kernel',str(root/f'mode{mode}.elf')],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
    timer=threading.Timer(8,q.kill)
    timer.start()
    events=[]
    clean=False
    try:
        for raw in q.stdout:
            line=raw.decode(errors='replace').strip()
            if line=='WAIT_HELLO':
                q.stdin.write(b'H');q.stdin.flush()
            if line.startswith('TRACE BEGIN'): clean=' lost=0 ' in line
            m=re.fullmatch(r'(\d+),(\w+),(-?\d+),(\d+)',line)
            if m: events.append((int(m[1]),m[2],int(m[3])))
            if line=='FINISHED':break
        else: raise ValueError('QEMU không hoàn thành trong 8 giây')
    finally:
        timer.cancel();q.kill();q.wait()
    if not clean:raise ValueError('Trace bị mất sự kiện')
    def times(name):return [t for t,e,i in events if e==name]
    a,b,c=[times(k)[0] for k in ('HELLO','DECISION','APPLY')]
    if not a<=b<=c:raise ValueError('Sai thứ tự xử lý')
    run=[(t,i) for t,e,i in events if e=='RUN']
    end=times('END')[0]
    spans=[[t,u,i] for (t,i),(u,_) in zip(run,run[1:]+[(end,0)]) if u>=t]
    cpu=100*(1-sum(u-t for t,u,i in spans if i==0)/(end-run[0][0]))
    polls=times('POLL')
    switches=[y-x for x,y in zip(times('SWITCH_BEGIN'),times('SWITCH_END'))]
    return dict(spans=spans,marks=[a,b,c],cpu=round(cpu,1),latency=c-a,jitter=max(abs(y-x-1000) for x,y in zip(polls,polls[1:])),switch=statistics.median(switches))
class Handler(SimpleHTTPRequestHandler):
    def do_POST(self):
        if self.path not in ['/hello/0','/hello/1']:return self.send_error(404)
        if not gate.acquire(False):return self.send_error(409)
        try:
            data=experiment(int(self.path[-1]));status=200
        except Exception as exc:data={'error':str(exc)};status=500
        finally:gate.release()
        body=json.dumps(data).encode();self.send_response(status);self.send_header('Content-Type','application/json');self.end_headers();self.wfile.write(body)
os.chdir(root/'web')
print('Mở http://localhost:8766 trong trình duyệt',flush=True)
ThreadingHTTPServer(('127.0.0.1',8766),Handler).serve_forever()
