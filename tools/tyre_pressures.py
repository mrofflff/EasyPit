import sys,struct,datetime; sys.path.insert(0,"tools")
from pathlib import Path
import read_recording as r
D=Path(r"C:/Program Files (x86)/Steam/steamapps/common/Automobilista 2/EasyPit_recordings")
def run(n):
    it=r.records(D/n); next(it)
    t0=datetime.datetime.strptime(n[4:19],"%Y%m%d_%H%M%S"); ms0=None; last=None; lt=-9
    print("==",n)
    for (ms,_,d),m in it:
        if ms0 is None: ms0=ms
        x=r.decode(d,m); P=struct.unpack_from("<4f",d,7372); comp=d[19388:19548]
        comp=[comp[i*40:i*40+40].split(b"\0")[0].decode()[:6] for i in range(4)]
        key=(x["pit_mode"],tuple(comp)); t=(ms-ms0)/1000
        jump=last and any(abs(a-b)>0.8 for a,b in zip(P,last[1]))
        if last is None or key!=last[0] or jump or t-lt>20:
            print((t0+datetime.timedelta(seconds=t)).strftime("%T"),f"{x['speed']*3.6:4.0f}km/h",x["pit_mode"][:20].ljust(20),comp,"P",*["%.1f"%p for p in P]); lt=t
        last=(key,P)
for n in sys.argv[1:]: run(n)
