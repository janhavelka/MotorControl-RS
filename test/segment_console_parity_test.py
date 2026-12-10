"""Actual C++ segment core/formatter records checked by strict Python transport."""
import copy
import json
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from bench_probe import BenchError, Console, MAX_LINE, segment_arguments
from bench_probe_test import check_fixture_routes
rows=subprocess.check_output([sys.argv[1],"--segment-fixtures"],text=True,timeout=10).splitlines()
assert len(rows)==19  # 18 plus the signed PV speed update (wired bench 21 PV4).
for row in rows:
    fixture=json.loads(row); r=fixture["record"]
    Console._check_driver(r,1,None,"segment")
    check_fixture_routes(r)
    assert len(row)<MAX_LINE
    kind={"position_segment":"position","speed_segment":"speed","segment_start_speed":"start"}[r["driver_group"]]
    speed="-30" if fixture["case"]=="signed_update" else "60"
    args=(kind,str(r["segment_index"]),"read") if r["driver_kind"]=="read" else (kind,str(r["segment_index"]),"set","value","60") if kind=="start" else (kind,str(r["segment_index"]),"set","speed",speed,"acceleration","90","deceleration","80")
    if fixture["case"]=="signed_update":
        assert r["progress"][0][3]==0xFFE2 and r["progress"][0][6]==0xFFE2 and r["evidence"][0][5].startswith("010600C0FFE2")
        try: Console._check_driver(r,1,(*args[:4],"30",*args[5:]),"segment")
        except BenchError: pass
        else: raise AssertionError("signed speed matched the positive command")
    Console._check_driver(r,1,args,"segment")
    for mutate in (lambda b:b.update(segment_index=0),lambda b:b.update(segment_index=17),lambda b:b.update(active_settings_known=True),lambda b:b.update(driver_group="io"),lambda b:b.update(execution_path="serial"),lambda b:b.update(echo_readback_policy=False) if b["driver_kind"]=="update" else b["observation"].update(raw=[0]*5)):
        broken=copy.deepcopy(r); mutate(broken)
        try: Console._check_driver(broken,1,args,"segment")
        except BenchError: pass
        else: raise AssertionError((fixture["case"],"invalid evidence accepted"))
    wrong=(kind,str(17-r["segment_index"]),*args[2:])
    try: Console._check_driver(r,1,wrong,"segment")
    except BenchError: pass
    else: raise AssertionError("record correlation bypass")
for args in (("position","0","read"),("speed","17","read"),("start","1","set","value","1/1"),("speed","1","set","speed","2147483648")):
    try: segment_arguments(args)
    except ValueError: pass
    else: raise AssertionError("invalid grammar")
print("PASS: 19 actual segment core/console terminals and mutated correlation/evidence")

# Run the actual accepted/terminal/inspect/release transport, then check the
# campaign's diagnostic mode without weakening the record correlation checks.
from bench_probe_test import Clock, Serial, encoded, reply
import bench_probe
fixture=json.loads(rows[0])["record"]
terminal=None
def handler(i,command,args):
    global terminal
    if command=="segment":
        assert args==["position","1","read","1"]
        terminal={**fixture,"id":i,"command_id":i,"operation_id":101}
        return encoded(reply(i,"segment",result="accepted",address=1,operation_id=101))+encoded(terminal)
    if command=="result": return encoded({**terminal,"type":"reply","id":i,"command":"result"})
    return Serial.normal(i,command,args)
clock=Clock();port=Serial(handler);events=[]
console=bench_probe.Console(port,clock=clock,sleeper=clock.sleep,on_event=lambda event,**data:events.append((event,data)))
console.identify(timeout_s=0.1)
bench_probe.driver_read_campaign(console,timeout_s=0.1,address=1,command="segment",driver_args=("position","1","read"))
assert events[-1][0]=="summary" and events[-1][1]["mode"]=="segment-read"
assert [line.decode().split()[1] for line in port.writes]==["version","segment","result","release"]
parsed=bench_probe.arguments(["--port","fake","--log","unused.jsonl","segment","position","1","read"])
assert parsed.mode=="segment" and parsed.driver_args==("position","1","read")
print("PASS: segment lifecycle, CLI parser and summary vocabulary")
