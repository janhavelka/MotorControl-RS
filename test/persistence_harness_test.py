"""Strict persistence evidence, finite procedures and no hidden write replay."""
import copy
import importlib.util
import json
import subprocess
import sys
from pathlib import Path
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import bench_persistence as campaign  # noqa: E402
spec=importlib.util.spec_from_file_location("bench_persistence",ROOT/"scripts/bench_probe.py")
bench=importlib.util.module_from_spec(spec);spec.loader.exec_module(bench)
FIXTURES = []
if __name__ == "__main__" and sys.argv[1:2] == ["--fixtures"]:
    FIXTURES = sys.argv[2:]
    del sys.argv[1:]

WINDOWS=((16,2),(19,3),(23,3),(64,5),(256,2),(0,4),(6,7))  # State: one 0x0006/7 read (image S).
REGS=(16,17,19,20,21,23,24,25,64,65,66,67,68,256,257)

def snapshot(at=100):
    config=[0,1000,0,0,0,0,0,0,0,0,0,0,0,2,4000]
    identity=[0x4EEA,0x29,1,0];motion=[0,0]
    result=dict(endpoint=dict(target=1,address=1,generation=9,baud=115200,data_bits=8,parity=1,stop_bits=1,serial_known=True),
                configuration_generation=2,operation_ids=[3]*3,config_words=config,identity_words=identity,motion_words=motion,provenance=[])
    offset=0
    for index,(reg,count) in enumerate(WINDOWS):
        words=config[offset:offset+count] if index<5 else identity if index==5 else motion+[0]*5
        if index<5:offset+=count
        raw=bytes([1,3,count*2])+b"".join(v.to_bytes(2,"big") for v in words)
        raw+=bench.wire_crc(raw).to_bytes(2,"little")
        # Identity precedes the five configuration windows and final state.
        start = at + 3 * (5,0,1,2,3,4,6).index(index)
        result["provenance"].append([reg,count,raw.hex(),start,start+1,start+2,start+3])
    return result

def context(*,kind="save",failed=False,unconfirmed=False,verified=False,restarted=False):
    before=snapshot();raw=bytes([1,6,0,45,0,66 if kind=="save" else 65]);raw+=bench.wire_crc(raw).to_bytes(2,"little")
    wire=dict(step=0,event=1 if failed else 0,raw_hex="" if failed else raw.hex(),received_length=0 if failed else 8,
              tx_accepted=8,tx_complete=True,response_confirmed=not failed and not unconfirmed,qualified=not failed,
              execution_unknown=failed,earliest_us=0 if failed else 1010,latest_us=0 if failed else 1020,delivered_us=1030,
              status="ILLEGAL_VALUE" if failed else "OK",detail=0,frame_error=0,transport_detail=0)
    result=dict(operation_id=7,kind=kind,state=3 if failed or unconfirmed else 2,outcome=3 if failed else 7 if unconfirmed else 1,
                execution=3 if failed or unconfirmed else 1,persistence=int(restarted),status="ILLEGAL_VALUE" if failed or unconfirmed else "OK",detail=0,
                register=45,value=66 if kind=="save" else 65,effects=True,uncertain=failed or unconfirmed,snapshot_complete=False,
                verification_known=verified,live_readback_known=verified,restart_required_for_proof=not restarted,
                manual_intervention_required=kind=="factory-restore",communication_changed=False,configuration_invalidated=True,
                matching_fields=32767 if verified else 0,verified_fields=32767 if restarted else 0,verification_count=int(verified),
                started_us=1000,deadline_us=20000,backup_source=1,complete_backup=kind=="factory-restore",before=before,
                write_evidence=wire,verification=snapshot(2_004_000) if verified else None,restart_observed=restarted,restart_us=2_002_000 if restarted else 0,
                restart_source=99 if restarted else 0,
                fields=[[reg,value,value if verified else 0,"RW/S" if reg>=256 else "RW",verified,restarted] for reg,value in zip(REGS,before["config_words"])])
    if verified:
        result["verification"].update(operation_ids=[11,11,11], configuration_generation=5)
    return result

def jog_write(restore=False):
    def evidence(data, size, t):
        return dict(event=0, tx_accepted=size, tx_complete=True, qualified=True, response_confirmed=True,
                    execution_unknown=False, earliest_us=t, latest_us=t+1, delivered_us=t+2, status="OK", detail=0,
                    rx_hex=(data+bench.wire_crc(data).to_bytes(2, "little")).hex().upper())
    ts = 2_002_100 if restore else 2_001_100
    words = [120 if restore else 7, 100, 100]
    return dict(kind="velocity_restore" if restore else "velocity_jog_set", operation_id=10 if restore else 9,
                snapshot_id=6 if restore else 8, address=1, target_generation=9, configuration_generation=4 if restore else 3,
                serial_generation=1, first=29, count=3, words=words, readback=words[:], pending=False, session_ok=True,
                readback_known=True, cancelled=False, unsettled=False, execution="acknowledged", error="none",
                started_us=ts, deadline_us=ts+1_000_000, finished_us=ts+6,
                write_evidence=evidence(bytes([1,16,0,29,0,3]),15,ts+1),
                read_evidence=evidence(bytes([1,3,6])+b"".join(w.to_bytes(2,"big") for w in words),8,ts+4))

def witness(restore=False):
    return dict(phase="restored" if restore else "restarted", boot_id=123, address=1, binding=9, serial_generation=1,
                configuration_generation=2, snapshot_id=3, save_id=7, baseline_source=44, baseline_us=150,
                stored=[120,100,100], prior_id=6, prior_us=200, prior=[120,100,100], marker=jog_write(),
                observation_source=99, observed_us=2_002_000, power_cycle=not restore, after_id=10,
                after_us=2_002_106 if restore else 2_003_000, after=[120,100,100], error="none",
                restore=jog_write(True) if restore else None)

def response(tokens=(),**changes):
    expected=bench.persistence_arguments(tokens);plan=None
    if expected["action"] in (0,1):
        plan={k:v for k,v in expected.items() if k!="action"}
        plan.update(writes=1,scope="all_parameters",stopped_required=True,completion="unresolved",durability="unverified",restart="required_for_proof",backup="partial_standard_config")
    item=dict(type="reply",profile="ess_rs",id=1,command="persistence",ok=True,result="done",action=expected["action"],boot_id=123,pending=False,owned=False,
              route_ready=True,snapshot_known=False,snapshot_failed=False,verification_attempts=0,parent_session=False,finished=False,invocations=0,invocation_limit=2,
              restart_performed=False,write_replayed=False,plan=plan,baseline=None,context=None,
              host=dict(active=dict(baud=115200,format="8N1"),active_known=True,blocked=False,serial_generation=1,actual_baud=115200,failure="none"))
    if "context" in changes:
        item["verification_attempts"] = changes["context"]["verification_count"]
    item.update(changes);return item

class Clock:
    def __init__(self):self.now=0
    def __call__(self):return self.now
    def sleep(self,t):self.now+=t

class Port:
    def __init__(self,factory):self.factory=factory;self.data=b"";self.sent=[]
    def write(self,data):
        self.sent.append(data);tokens=data.decode().strip().split();item=self.factory(tuple(tokens[2:]));item["id"]=int(tokens[0][1:])
        self.data+=json.dumps(item).encode()+b"\n";return len(data)
    def read(self,n):result,self.data=self.data[:n],self.data[n:];return result

class Campaign:
    def __init__(self,fail=None):self.clock=Clock();self.sleep=self.clock.sleep;self.fail=fail;self.calls=[];self.events=[];self.emit=lambda *a,**k:self.events.append((a,k))
    def command(self,name,*,host_args,timeout_s):
        assert name=="persistence";self.calls.append(host_args)
        r=response(host_args)
        action=host_args[0]
        if action=="snapshot":r.update(snapshot_known=True,baseline=snapshot(),owned=True)
        if action in ("begin","inspect","verify","finish"):
            c=context(failed=self.fail=="lost_ack",verified=action in ("verify","finish"))
            r.update(context=c,owned=action!="finish",snapshot_known=True,invocations=1,finished=action=="finish")
        if self.fail=="pending" and action in ("begin","inspect"):r["pending"]=True
        if self.fail==action:r.update(ok=False,result="failed")
        return r

# Exact inspection replies emitted by the real application/owner/runner with UART
# fakes at 4a5d09d. Calls use the existing persistence_app_test.cpp helpers.
# Cases: save rejected03; save exception05; pending save. Each starts with
# baseline(), begin(), then reply(crc({1,0x86,code})) where applicable.
APPLICATION_INSPECTIONS = tuple(json.loads(line) for line in r'''
{"type":"reply","profile":"ess_rs","id":999,"command":"persistence","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"snapshot_known":false,"snapshot_failed":false,"verification_attempts":0,"parent_session":false,"finished":false,"invocations":1,"invocation_limit":2,"restart_performed":false,"write_replayed":false,"plan":null,"baseline":null,"context":{"operation_id":4,"kind":"save","state":3,"outcome":2,"execution":2,"persistence":0,"status":"EXCEPTION","detail":3,"register":45,"value":66,"effects":true,"uncertain":false,"snapshot_complete":false,"verification_known":false,"live_readback_known":false,"restart_required_for_proof":true,"manual_intervention_required":false,"communication_changed":false,"configuration_invalidated":true,"matching_fields":0,"verified_fields":0,"verification_count":0,"started_us":477052,"deadline_us":977052,"backup_source":77,"complete_backup":false,"before":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true} ,"configuration_generation":1,"operation_ids":[2,1,3],"config_words":[0,400,0,0,0,1,0,0,0,0,0,0,0,0,4000],"identity_words":[20202,41,1,0],"motion_words":[0,1],"provenance":[[16,2,"01030400000190FBCF",8470,14530,14554,14591],[19,3,"0103060000000000002175",14591,21812,21840,21865],[23,3,"0103060001000000001CB5",21865,29086,29114,29139],[64,5,"01030A0000000000000000000024B6",29139,36712,36748,36757],[256,2,"01030400000FA0FFBB",36757,43810,43834,43871],[0,4,"0103084EEA00290001000057A3",1002,7398,7430,7463],[6,7,"01030E0000000100000000000000000000EBE9",250210,256264,256288,256325]]},"write_evidence":{"step":0,"event":0,"raw_hex":"0186030261","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":482746,"latest_us":482782,"delivered_us":482789,"transport_detail":1,"status":"EXCEPTION","detail":3,"frame_error":10},"verification":null,"restart_observed":false,"restart_us":0,"restart_source":0,"fields":[[16,0,0,"RW",false,false],[17,400,0,"RW",false,false],[19,0,0,"RW",false,false],[20,0,0,"RW",false,false],[21,0,0,"RW",false,false],[23,1,0,"RW",false,false],[24,0,0,"RW",false,false],[25,0,0,"RW",false,false],[64,0,0,"RW",false,false],[65,0,0,"RW",false,false],[66,0,0,"RW",false,false],[67,0,0,"RW",false,false],[68,0,0,"RW",false,false],[256,0,0,"RW/S",false,false],[257,4000,0,"RW/S",false,false]]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":1,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"persistence","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"snapshot_known":false,"snapshot_failed":false,"verification_attempts":0,"parent_session":false,"finished":false,"invocations":1,"invocation_limit":2,"restart_performed":false,"write_replayed":false,"plan":null,"baseline":null,"context":{"operation_id":4,"kind":"save","state":3,"outcome":2,"execution":3,"persistence":0,"status":"EXCEPTION","detail":5,"register":45,"value":66,"effects":true,"uncertain":true,"snapshot_complete":false,"verification_known":false,"live_readback_known":false,"restart_required_for_proof":true,"manual_intervention_required":false,"communication_changed":false,"configuration_invalidated":true,"matching_fields":0,"verified_fields":0,"verification_count":0,"started_us":477052,"deadline_us":977052,"backup_source":77,"complete_backup":false,"before":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true} ,"configuration_generation":1,"operation_ids":[2,1,3],"config_words":[0,400,0,0,0,1,0,0,0,0,0,0,0,0,4000],"identity_words":[20202,41,1,0],"motion_words":[0,1],"provenance":[[16,2,"01030400000190FBCF",8470,14530,14554,14591],[19,3,"0103060000000000002175",14591,21812,21840,21865],[23,3,"0103060001000000001CB5",21865,29086,29114,29139],[64,5,"01030A0000000000000000000024B6",29139,36712,36748,36757],[256,2,"01030400000FA0FFBB",36757,43810,43834,43871],[0,4,"0103084EEA00290001000057A3",1002,7398,7430,7463],[6,7,"01030E0000000100000000000000000000EBE9",250210,256264,256288,256325]]},"write_evidence":{"step":0,"event":0,"raw_hex":"0186058263","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":482746,"latest_us":482782,"delivered_us":482789,"transport_detail":1,"status":"EXCEPTION","detail":5,"frame_error":10},"verification":null,"restart_observed":false,"restart_us":0,"restart_source":0,"fields":[[16,0,0,"RW",false,false],[17,400,0,"RW",false,false],[19,0,0,"RW",false,false],[20,0,0,"RW",false,false],[21,0,0,"RW",false,false],[23,1,0,"RW",false,false],[24,0,0,"RW",false,false],[25,0,0,"RW",false,false],[64,0,0,"RW",false,false],[65,0,0,"RW",false,false],[66,0,0,"RW",false,false],[67,0,0,"RW",false,false],[68,0,0,"RW",false,false],[256,0,0,"RW/S",false,false],[257,4000,0,"RW/S",false,false]]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":1,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"persistence","ok":true,"result":"done","action":-1,"pending":true,"owned":true,"route_ready":true,"snapshot_known":false,"snapshot_failed":false,"verification_attempts":0,"parent_session":false,"finished":false,"invocations":1,"invocation_limit":2,"restart_performed":false,"write_replayed":false,"plan":null,"baseline":null,"context":{"operation_id":4,"kind":"save","state":1,"outcome":0,"execution":0,"persistence":0,"status":"OK","detail":0,"register":45,"value":66,"effects":false,"uncertain":false,"snapshot_complete":false,"verification_known":false,"live_readback_known":false,"restart_required_for_proof":true,"manual_intervention_required":false,"communication_changed":false,"configuration_invalidated":false,"matching_fields":0,"verified_fields":0,"verification_count":0,"started_us":477052,"deadline_us":977052,"backup_source":77,"complete_backup":false,"before":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true} ,"configuration_generation":1,"operation_ids":[2,1,3],"config_words":[0,400,0,0,0,1,0,0,0,0,0,0,0,0,4000],"identity_words":[20202,41,1,0],"motion_words":[0,1],"provenance":[[16,2,"01030400000190FBCF",8470,14530,14554,14591],[19,3,"0103060000000000002175",14591,21812,21840,21865],[23,3,"0103060001000000001CB5",21865,29086,29114,29139],[64,5,"01030A0000000000000000000024B6",29139,36712,36748,36757],[256,2,"01030400000FA0FFBB",36757,43810,43834,43871],[0,4,"0103084EEA00290001000057A3",1002,7398,7430,7463],[6,7,"01030E0000000100000000000000000000EBE9",250210,256264,256288,256325]]},"write_evidence":{"step":0,"event":0,"raw_hex":"","received_length":0,"tx_accepted":0,"tx_complete":false,"response_confirmed":false,"qualified":false,"execution_unknown":false,"earliest_us":0,"latest_us":0,"delivered_us":0,"transport_detail":0,"status":"OK","detail":0,"frame_error":0},"verification":null,"restart_observed":false,"restart_us":0,"restart_source":0,"fields":[[16,0,0,"RW",false,false],[17,400,0,"RW",false,false],[19,0,0,"RW",false,false],[20,0,0,"RW",false,false],[21,0,0,"RW",false,false],[23,1,0,"RW",false,false],[24,0,0,"RW",false,false],[25,0,0,"RW",false,false],[64,0,0,"RW",false,false],[65,0,0,"RW",false,false],[66,0,0,"RW",false,false],[67,0,0,"RW",false,false],[68,0,0,"RW",false,false],[256,0,0,"RW/S",false,false],[257,4000,0,"RW/S",false,false]]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":1,"actual_baud":115211,"failure":"none"}}
'''.strip().splitlines())


class PersistenceTests(unittest.TestCase):
    def console(self,factory=response):
        clock=Clock();port=Port(factory);c=bench.Console(port,clock=clock,sleeper=clock.sleep);c.identified=True;return c,port
    def emitted(self, index, mutate=None):
        item = copy.deepcopy(APPLICATION_INSPECTIONS[index])
        if mutate:
            mutate(item["context"])
        c, _ = self.console(lambda tokens: item)
        return c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_actual_application_rejection_unknown_and_pending(self):
        for index, original in enumerate(APPLICATION_INSPECTIONS):
            with self.subTest(index=index):
                self.assertEqual(self.emitted(index)["context"], original["context"])
    def test_actual_unknown_write_cannot_be_relabelled(self):
        for execution in (0, 1, 2):
            with self.subTest(execution=execution), self.assertRaises(bench.BenchError):
                self.emitted(1, lambda c: c.update(execution=execution, uncertain=False))
        with self.assertRaises(bench.BenchError):
            self.emitted(0, lambda c: c.update(execution=3, uncertain=True))
    def test_actual_write_closure_and_raw_status_determine_execution(self):
        def boundary(c, late):
            c["deadline_us"] = c["write_evidence"]["latest_us"] - int(late)
            c["write_evidence"]["delivered_us"] += 1000000
        self.assertEqual(self.emitted(0, lambda c: boundary(c, False))["context"]["execution"], 2)
        mutations = (
            lambda c: boundary(c, True),
            lambda c: c["write_evidence"].update(execution_unknown=True),
            lambda c: c["write_evidence"].update(detail=5),
            lambda c: c["write_evidence"].update(raw_hex="0186030000"),
        )
        for mutate in mutations:
            with self.subTest(mutate=mutate), self.assertRaises(bench.BenchError):
                self.emitted(0, mutate)
    def test_strict_grammar_has_no_write_escape_or_guessed_candidate(self):
        for tokens in (("begin",),("begin","all"),("begin","save","1"),("save",),("host","requested"),("verify","extra")):
            with self.subTest(tokens=tokens),self.assertRaises(ValueError):bench.persistence_arguments(tokens)
        self.assertEqual(bench.persistence_arguments(("plan","save"))["value"],66)
        self.assertEqual(bench.persistence_arguments(("begin","factory-restore"))["value"],65)
        self.assertEqual(bench.persistence_arguments(("host","before"))["action"],5)
    def test_real_wire_is_profile_route_and_inspect_does_not_create_motor_operation(self):
        c,p=self.console();c.command("persistence",host_args=("plan","save"),timeout_s=.1)
        self.assertEqual(p.sent,[b"@1 persistence plan save\n"]);self.assertFalse(c.operations)
    def test_explicit_witness_steps_require_correlated_ids_and_a_clock(self):
        baseline = ("baseline", "1", "3", "stored", "44", "18446744073709551615", "120", "100", "100")
        for action, tokens in enumerate((baseline, ("marker", "1", "7", "60"),
                                         ("restart", "1", "7", "9", "power-cycle", "99", "5000000000"),
                                         ("restore", "1", "7", "9", "no-restart", "99", "5000000000")), 6):
            with self.subTest(tokens=tokens):
                parsed = bench.persistence_arguments(tokens + ("18446744073709551615",))
                self.assertEqual(parsed["action"], action)
                self.assertEqual(parsed["boot_id"], 0xffffffffffffffff)
            for suffix in ((), ("0",), ("-1",), ("18446744073709551616",)):
                with self.assertRaises(ValueError):
                    bench.persistence_arguments(tokens + suffix)
        for bad in ("marker 1 7 61", "marker 1 7 0", "marker 1 7 -1", "marker 1 0 7", "marker 0 7 7",
                    "marker 248 7 7", "restart 1 7 9 power-cycle 99 18446744073709551616",
                    "restart 1 7 9 no-restart 99 1", "restore 1 7 9 power-cycle 99 1",
                    "restart 1 7 9 power-cycle 0 1", "restore 1 7 9 no-restart 99 0",
                    "baseline 1 3 stored 44 1 0 100 100", "baseline 1 3 stored 44 1 120 2001 100",
                    "baseline 1 3 stored 44 1 120 100 100 1", "baseline 1 3 stored 3 1 120 100 100",
                    "restart 1 7 9 power-cycle 7 1", "restore 1 7 9 no-restart 9 1"):
            c, p = self.console()
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                c.command("persistence", host_args=tuple(bad.split()) + ("123",), timeout_s=.1)
            self.assertFalse(p.sent)
    def test_unavailable_begin_retains_diagnostic_reply_without_retry(self):
        c,p=self.console(lambda t:response(t,ok=False,result="unavailable",route_ready=False))
        self.assertFalse(c.command("persistence",host_args=("begin","save"),timeout_s=.1)["ok"]);self.assertEqual(len(p.sent),1)
    def test_invalid_plan_and_false_source_claims_reject(self):
        for mutate in (lambda r:r.update(action=5),lambda r:r["plan"].update(value=65),lambda r:r["plan"].update(durability="verified"),lambda r:r.update(write_replayed=True),lambda r:r.update(invocations=3)):
            def factory(t):r=response(t);mutate(r);return r
            c,p=self.console(factory)
            with self.assertRaises(bench.BenchError):c.command("persistence",host_args=("plan","save"),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
    def test_checked_ack_and_live_readback_never_infer_durability(self):
        retained=context(verified=True)
        c,p=self.console(lambda t:response(t,owned=True,context=retained,snapshot_known=True,invocations=1))
        result=c.command("persistence",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(result["context"]["verified_fields"],0);self.assertTrue(result["context"]["restart_required_for_proof"])
    def test_lost_ack_remains_uncertain_after_verified_readback(self):
        c,p=self.console(lambda t:response(t,owned=True,context=context(failed=True,verified=True),snapshot_known=True,invocations=1))
        result=c.command("persistence",host_args=("inspect",),timeout_s=.1)
        self.assertTrue(result["context"]["uncertain"]);self.assertEqual(result["context"]["execution"],3)
    def test_source_unconfirmed_echo_has_unknown_execution(self):
        c,p=self.console(lambda t:response(t,owned=True,context=context(unconfirmed=True),snapshot_known=True,invocations=1))
        self.assertEqual(c.command("persistence",host_args=("inspect",),timeout_s=.1)["context"]["execution"],3)
    def test_only_explicit_actual_restart_can_prove_matching_individual_fields(self):
        c,p=self.console(lambda t:response(t,owned=True,context=context(verified=True,restarted=True),witness=witness(),snapshot_known=True,invocations=1))
        self.assertEqual(c.command("persistence",host_args=("inspect",),timeout_s=.1)["context"]["verified_fields"],32767)
    def test_fabricated_proof_and_raw_readback_are_rejected(self):
        mutations=(lambda r:r.update(snapshot_complete=True),lambda r:r.update(verified_fields=1),lambda r:r["write_evidence"].update(response_confirmed=False),
                   lambda r:r["before"]["provenance"][0].__setitem__(2,"010304000000000000"),lambda r:r["fields"][0].__setitem__(2,5),
                   lambda r:r.update(restart_source=0),lambda r:r.update(kind="factory-restore",value=65))
        for mutate in mutations:
            retained=context(verified=True,restarted=True);mutate(retained)
            c,p=self.console(lambda t:response(t,owned=True,context=retained,witness=witness(),snapshot_known=True,invocations=1))
            with self.subTest(retained=retained),self.assertRaises(bench.BenchError):c.command("persistence",host_args=("inspect",),timeout_s=.1)
    def test_marker_restore_stays_live_only(self):
        c, _ = self.console(lambda t: response(t, finished=True, context=context(verified=True), witness=witness(True), invocations=1))
        result = c.command("persistence", host_args=("finish",), timeout_s=.1)
        self.assertEqual(result["context"]["verified_fields"], 0)
    def test_explicit_witness_steps_keep_the_owner_until_fresh_verification(self):
        baseline = ("baseline", "1", "3", "stored", "44", "150", "120", "100", "100", "123")
        marker = ("marker", "1", "7", "7", "123")
        for restore in (False, True):
            fact = ("restore" if restore else "restart", "1", "7", "9", "no-restart" if restore else "power-cycle",
                    "99", "2002000", "123")
            phase = ""
            def reply(tokens):
                nonlocal phase
                if tokens != ("inspect",):
                    phase = tokens[0]
                pending = tokens in (baseline, marker, fact)
                w = witness(restore)
                if phase in ("baseline", "begin", "marker"):
                    w.update(phase={"baseline":"baseline" if pending else "ready", "begin":"saved",
                                    "marker":"marking" if pending else "marked"}[phase],
                             observation_source=0, observed_us=0, power_cycle=False, after_id=0, after_us=0, after=[0]*3,
                             marker=w["marker"] if phase == "marker" and not pending else None, restore=None)
                elif pending:
                    w.update(phase="restoring" if restore else "restarting", after_id=0, after_us=0, after=[0]*3, restore=None)
                if phase == "baseline":
                    w.update(save_id=0)
                    if pending:
                        w.update(prior_id=0, prior_us=0, prior=[0]*3)
                    return response(tokens, pending=pending, owned=True, baseline=snapshot(), snapshot_known=True, witness=w)
                verified = phase in ("verify", "finish")
                return response(tokens, pending=pending, owned=phase != "finish", finished=phase == "finish",
                                context=context(verified=verified, restarted=verified and not restore), witness=w, invocations=1)
            c, p = self.console(reply)
            with self.subTest(restore=restore):
                campaign.witness_step(c, baseline, 1)
                c.command("persistence", host_args=("begin", "save"), timeout_s=.1)
                campaign.witness_step(c, marker, 1)
                campaign.witness_step(c, fact, 1)
                c.command("persistence", host_args=("verify",), timeout_s=.1)
                result = c.command("persistence", host_args=("finish",), timeout_s=.1)
                self.assertEqual(result["context"]["verified_fields"], 0 if restore else 32767)
                self.assertEqual([x.decode().split()[2] for x in p.sent],
                                 ["baseline", "inspect", "begin", "marker", "inspect", fact[0], "inspect", "verify", "finish"])
    @unittest.skipUnless(FIXTURES, "native fixtures supplied by CTest")
    def test_retained_owner_reports(self):
        for path in FIXTURES:
            trace = subprocess.check_output([path, "--emit-witness"], text=True)
            rows = iter(json.loads(line) for line in trace.splitlines() if line.strip())
            for mask, execution in ((0x7ffe, 1), (0x7ffe, 3), (0, 1)):
                with self.subTest(path=path, mask=mask, execution=execution):
                    c, _ = self.console(lambda t: next(rows))
                    row = c.command("persistence", host_args=("inspect",), timeout_s=.1)
                    result = row["context"]
                    self.assertEqual((row["verification_attempts"], result["verification_count"]), (2, 2))
                    self.assertEqual((result["matching_fields"], result["verified_fields"]), (0x7ffe, mask))
                    self.assertEqual((result["execution"], result["uncertain"]), (execution, execution == 3))
            for mask in (0x7fff, 0):
                with self.subTest(path=path, mask=mask):
                    c, _ = self.console(lambda t: next(rows))
                    first = c.command("persistence", host_args=("inspect",), timeout_s=.1)
                    failed = c.command("persistence", host_args=("inspect",), timeout_s=.1)
                    self.assertEqual(failed["context"], first["context"])
                    self.assertEqual(failed["context"]["verified_fields"], mask)
                    self.assertEqual(failed["context"]["verification_count"], 1)
                    self.assertEqual(failed["verification_attempts"], 2)
                    self.assertEqual(failed["witness"]["error"], "endpoint_changed")
                    self.assertTrue(failed["owned"] and failed["snapshot_failed"])
                    self.assertFalse(failed["finished"])
            c, _ = self.console(lambda t: next(rows))
            recovered = c.command("persistence", host_args=("inspect",), timeout_s=.1)
            self.assertEqual(recovered["witness"]["error"], "stale_binding")
            self.assertEqual(recovered["witness"]["snapshot_id"], recovered["baseline"]["operation_ids"][0])
            self.assertIsNone(next(rows, None))

    def test_pinned_baseline_cannot_disappear_or_change_before_save(self):
        for fault in ("missing", "changed", "different_read"):
            w = witness()
            w.update(phase="ready", save_id=0, marker=None, observation_source=0, observed_us=0,
                     power_cycle=False, after_id=0, after_us=0, after=[0]*3)
            record = response(owned=True, baseline=snapshot(), snapshot_known=True, witness=w)
            c, _ = self.console(lambda t: record)
            c.command("persistence", host_args=("inspect",), timeout_s=.1)
            if fault == "missing":
                del record["witness"]
            elif fault == "different_read":
                record["baseline"] = snapshot(101)
            else:
                w["snapshot_id"] = record["baseline"]["operation_ids"][0] = 4
            with self.subTest(fault=fault), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)

    def test_retained_verification_cannot_change_without_a_new_capture(self):
        record = response(owned=True, context=context(verified=True, restarted=True), witness=witness(), invocations=1)
        c, _ = self.console(lambda t: record)
        c.command("persistence", host_args=("inspect",), timeout_s=.1)
        record["context"]["verification"]["operation_ids"] = [22] * 3
        with self.assertRaises(bench.BenchError):
            c.command("persistence", host_args=("inspect",), timeout_s=.1)

    def test_second_verification_requires_a_newer_capture(self):
        for fault in ("same_id", "older_time"):
            record = response(owned=True, context=context(verified=True, restarted=True), witness=witness(), invocations=1)
            c, _ = self.console(lambda t: record)
            c.command("persistence", host_args=("inspect",), timeout_s=.1)
            record["verification_attempts"] = record["context"]["verification_count"] = 2
            capture = record["context"]["verification"]
            if fault == "older_time":
                capture["operation_ids"] = [12]*3
            else:
                for window in capture["provenance"]:
                    window[3:] = [t + 1000 for t in window[3:]]
            with self.subTest(fault=fault), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)

    def test_witness_requires_one_ordered_capture_and_a_consistent_lease(self):
        for fault in ("baseline_id", "baseline_order", "verification_order", "conflict", "lost_owner", "parent"):
            result = context(verified=True, restarted=True)
            row = response(owned=True, context=result, witness=witness(), invocations=1)
            if fault == "baseline_id":
                result["before"]["operation_ids"][1] = 4
            elif fault in ("baseline_order", "verification_order"):
                capture = result["before" if fault == "baseline_order" else "verification"]
                capture["provenance"][0][3:] = capture["provenance"][5][3:]
            elif fault == "conflict":
                row.update(snapshot_known=True, baseline=snapshot(101))
            else:
                row.update(owned=fault == "parent", parent_session=fault == "parent", snapshot_failed=True)
                row["witness"].update(phase="failed", error="capture_failed")
                row["context"] = context()
            c, _ = self.console(lambda t: row)
            with self.subTest(fault=fault), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)

    def test_new_ordinary_begin_replaces_finished_witness_only(self):
        for finished in (False, True):
            old = response(owned=not finished, finished=finished, context=context(verified=True, restarted=True),
                           witness=witness(), invocations=1)
            new = context()
            new.update(operation_id=20, started_us=3_000_000, deadline_us=3_100_000, before=snapshot(2_900_000))
            new["before"].update(operation_ids=[17,16,18], configuration_generation=6)
            new["write_evidence"].update(earliest_us=3_000_010, latest_us=3_000_020, delivered_us=3_000_030)
            c, _ = self.console(lambda t: old if t == ("inspect",) else response(t, owned=True, context=new, invocations=2))
            c.command("persistence", host_args=("inspect",), timeout_s=.1)
            if finished:
                current = c.command("persistence", host_args=("begin","save"), timeout_s=.1)
                self.assertIsNone(current.get("witness"))
                self.assertFalse(current["context"]["verified_fields"])
            else:
                with self.assertRaises(bench.BenchError):
                    c.command("persistence", host_args=("begin","save"), timeout_s=.1)

    def test_failed_second_capture_cannot_finish_on_the_first(self):
        for inverse in (False, True):
            record = response(("finish",), finished=True, snapshot_failed=True, verification_attempts=2,
                              context=context(verified=True, restarted=not inverse), witness=witness(inverse), invocations=1)
            c, _ = self.console(lambda t: record)
            with self.subTest(inverse=inverse), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("finish",), timeout_s=.1)

    def test_prior_verification_cannot_release_an_unconfirmed_marker(self):
        w = witness()
        w.update(phase="failed", error="write_unknown", power_cycle=False, observed_us=0, observation_source=0,
                 after_id=0, after_us=0, after=[0]*3)
        w["marker"].update(execution="unknown", unsettled=True, session_ok=False, error="write_unknown",
                           readback_known=False, readback=[])
        retained = context(verified=True)
        retained["verification"] = snapshot(2_001_035)
        retained["verification"].update(operation_ids=[8]*3, configuration_generation=3)
        w["marker"].update(snapshot_id=9, operation_id=10)
        c, _ = self.console(lambda t: response(t, owned=t==("inspect",), finished=t==("finish",),
                                               context=retained, witness=w, invocations=1))
        inspected = c.command("persistence", host_args=("inspect",), timeout_s=.1)
        self.assertTrue(inspected["witness"]["marker"]["unsettled"])
        with self.assertRaises(bench.BenchError):
            c.command("persistence", host_args=("finish",), timeout_s=.1)
        # A later report cannot erase the lost write and reuse the older verification.
        w.update(phase="saved", error="none", marker=None)
        with self.assertRaises(bench.BenchError):
            c.command("persistence", host_args=("finish",), timeout_s=.1)
    def test_live_verification_cannot_contradict_the_witness_or_follow_the_marker(self):
        for fault in ("none", "wrong_generation", "later_operation", "route_changed", "old_operation"):
            w, retained = witness(), context(verified=True)
            w.update(phase="marked", power_cycle=False, observed_us=0, observation_source=0,
                     after_id=0, after_us=0, after=[0]*3)
            w["marker"].update(snapshot_id=9, operation_id=10)
            after = retained["verification"] = snapshot(2_001_035)
            after.update(operation_ids=[8]*3, configuration_generation=3)
            if fault == "wrong_generation":
                after["configuration_generation"] += 1
            elif fault == "later_operation":
                after["operation_ids"] = [11]*3
            elif fault == "route_changed":
                retained["communication_changed"] = True
            elif fault == "old_operation":
                after["operation_ids"] = [7]*3
            c, _ = self.console(lambda t: response(t, owned=True, context=retained, witness=w, invocations=1))
            if fault == "none":
                self.assertFalse(c.command("persistence", host_args=("inspect",), timeout_s=.1)["context"]["verified_fields"])
            else:
                with self.subTest(fault=fault), self.assertRaises(bench.BenchError):
                    c.command("persistence", host_args=("inspect",), timeout_s=.1)

    def test_failed_power_check_or_inverse_keeps_unknown_save(self):
        for inverse in (False, True):
            w = witness(inverse)
            w.update(phase="failed", error="jog_mismatch", after=[7, 100, 100])
            if inverse:
                w.update(after_id=0, after_us=0, after=[0]*3)
                w["restore"].update(execution="unknown", unsettled=True, session_ok=False,
                                    error="write_unknown", readback_known=False, readback=[])
            retained = context(failed=True)
            c, _ = self.console(lambda t: response(t, owned=True, snapshot_failed=True, context=retained,
                                                   witness=w, invocations=1))
            with self.subTest(inverse=inverse):
                result = c.command("persistence", host_args=("inspect",), timeout_s=.1)
                self.assertEqual(result["context"], retained)
                self.assertEqual(result["witness"], w)
                self.assertFalse(result["context"]["restart_observed"])
                self.assertEqual(result["context"]["verified_fields"], 0)
    def test_power_source_must_survive_verification(self):
        w = witness()
        retained = context()
        c, _ = self.console(lambda t: response(t, owned=True, context=retained, witness=w, invocations=1))
        c.command("persistence", host_args=("inspect",), timeout_s=.1)
        retained = context(verified=True, restarted=True)
        w["observation_source"] = retained["restart_source"] = 987
        with self.assertRaises(bench.BenchError):
            c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_restart_requires_the_complete_in_lease_chain(self):
        valid = response(owned=True, context=context(verified=True, restarted=True), witness=witness(), invocations=1)
        bad = (lambda r: r.pop("witness"), lambda r: r.update(witness=witness(True)),
               lambda r: r.update(boot_id=124), lambda r: r["witness"].update(boot_id=0), lambda r: r.pop("boot_id"),
               lambda r: r["witness"].update(save_id=8), lambda r: r["witness"].update(serial_generation=2),
               lambda r: r["witness"].update(snapshot_id=88), lambda r: r["witness"].update(prior=[120,99,100]),
               lambda r: r["witness"].update(after=[7,100,100]), lambda r: r["witness"].update(after_us=2_005_000),
               lambda r: r["witness"].update(observation_source=10), lambda r: r["witness"].update(power_cycle=False),
               lambda r: r["witness"]["marker"].update(started_us=2_001_029),
               lambda r: r["witness"]["marker"]["write_evidence"].update(rx_hex="0110001D00030000"),
               lambda r: r["witness"]["marker"]["read_evidence"].update(tx_complete=False),
               lambda r: r["witness"]["marker"]["words"].__setitem__(1,99),
               lambda r: r["witness"]["marker"].update(configuration_generation=2),
               lambda r: r["context"]["verification"].update(configuration_generation=4),
               lambda r: r["context"]["verification"].update(operation_ids=[11,11,12]),
               lambda r: r.update(invocations=0),
               lambda r: r.update(verification_attempts=0))
        for mutate in bad:
            row = copy.deepcopy(valid)
            mutate(row)
            c, _ = self.console(lambda t: row)
            with self.subTest(mutate=mutate), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_field_difference_and_unknown_execution_survive_restart(self):
        retained = context(failed=True, verified=True, restarted=True)
        after = retained["verification"]
        after["config_words"][0] = 1
        before_crc = bytes([1,3,4,0,1,3,232])
        after["provenance"][0][2] = (before_crc+bench.wire_crc(before_crc).to_bytes(2,"little")).hex()
        retained["fields"][0] = [16,0,1,"RW",True,False]
        retained.update(matching_fields=0x7ffe, verified_fields=0x7ffe)
        c, _ = self.console(lambda t: response(t, owned=True, context=retained, witness=witness(), invocations=1))
        proven = c.command("persistence", host_args=("inspect",), timeout_s=.1)["context"]
        self.assertEqual(proven["matching_fields"], 0x7ffe)
        self.assertEqual(proven["verified_fields"], 0x7ffe)
        self.assertTrue(proven["uncertain"])
        self.assertEqual(proven["execution"], 3)
    def test_new_boot_with_reused_ids_cannot_continue_the_witness(self):
        record = response(owned=True, context=context(verified=True, restarted=True), witness=witness(), invocations=1)
        c, _ = self.console(lambda t: copy.deepcopy(record))
        c.command("persistence", host_args=("inspect",), timeout_s=.1)
        record["boot_id"] = record["witness"]["boot_id"] = 124
        with self.assertRaisesRegex(bench.BenchError, "boot changed"):
            c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_external_id_must_not_be_a_snapshot_or_marker(self):
        for source in (3, 7, 9, 44):
            w, retained = witness(), context(verified=True, restarted=True)
            w["observation_source"] = retained["restart_source"] = source
            c, _ = self.console(lambda t: response(t, owned=True, context=retained, witness=w, invocations=1))
            with self.subTest(source=source), self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_inspect_cannot_replace_session_or_write_evidence(self):
        retained=context();c,p=self.console(lambda t:response(t,owned=True,context=copy.deepcopy(retained),snapshot_known=True,invocations=1))
        c.command("persistence",host_args=("inspect",),timeout_s=.1);retained["write_evidence"]["delivered_us"]+=1
        with self.assertRaises(bench.BenchError):c.command("persistence",host_args=("inspect",),timeout_s=.1)
    def test_snapshot_raw_evidence_can_precede_context(self):
        c,p=self.console(lambda t:response(t,owned=True,snapshot_known=True,baseline=snapshot()))
        self.assertTrue(c.command("persistence",host_args=("snapshot",),timeout_s=.1)["snapshot_known"])
    def test_diagnostic_snapshot_can_report_moving_alarm_or_unknown_state(self):
        for alarm, motion in ((0, 4), (1, 0), (0, 0x8000)):
            baseline = snapshot()
            baseline["motion_words"] = [alarm, motion]
            raw = bytes([1, 3, 14]) + alarm.to_bytes(2, "big") + motion.to_bytes(2, "big") + bytes(10)
            baseline["provenance"][-1][2] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
            c, _ = self.console(lambda t: response(t, owned=True, snapshot_known=True, baseline=baseline))
            with self.subTest(alarm=alarm, motion=motion):
                self.assertEqual(c.command("persistence", host_args=("snapshot",), timeout_s=.1)["baseline"]["motion_words"], [alarm, motion])
                retained = context()
                retained["before"] = baseline
                c, _ = self.console(lambda t: response(t, owned=True, context=retained, invocations=1))
                with self.assertRaises(bench.BenchError):
                    c.command("persistence", host_args=("inspect",), timeout_s=.1)
    def test_parent_finish_keeps_communication_lease(self):
        c,p=self.console(lambda t:response(t,owned=True,parent_session=True,finished=True,context=context(verified=True),snapshot_known=True,invocations=1))
        self.assertTrue(c.command("persistence",host_args=("finish",),timeout_s=.1)["owned"])
    def test_read_only_snapshot_finish_needs_no_invocation_context(self):
        c,p=self.console(lambda t:response(t,finished=True,snapshot_known=True,baseline=snapshot()))
        self.assertIsNone(c.command("persistence",host_args=("finish",),timeout_s=.1)["context"])
    def test_new_baseline_visible_with_historical_context(self):
        retained=context(verified=True);new=snapshot(3000);new["operation_ids"]=[8,9,10]
        c,p=self.console(lambda t:response(t,owned=True,finished=True,snapshot_known=True,baseline=new,context=retained,invocations=1))
        r=c.command("persistence",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(r["baseline"]["operation_ids"],[8,9,10]);self.assertEqual(r["context"]["before"]["operation_ids"],[3,3,3])
    def test_host_before_uses_new_baseline_when_old_invocation_finished(self):
        next=snapshot(3000);next["endpoint"]["baud"]=38400
        r=response(("host","before"),owned=True,finished=True,snapshot_known=True,baseline=next,context=context(verified=True),invocations=1)
        r["host"]["active"]["baud"]=38400
        c,p=self.console(lambda t:r)
        self.assertTrue(c.command("persistence",host_args=("host","before"),timeout_s=.1)["ok"])
    def test_failed_verification_attempt_and_invocation_budgets_remain_visible(self):
        r=response(("inspect",),owned=True,context=context(),invocations=1,snapshot_failed=True,verification_attempts=2)
        c,p=self.console(lambda t:copy.deepcopy(r));first=c.command("persistence",host_args=("inspect",),timeout_s=.1)
        self.assertTrue(first["snapshot_failed"]);self.assertEqual(first["verification_attempts"],2)
        for key in ("verification_attempts", "invocations"):
            original = r[key]
            r[key] = 0
            with self.assertRaises(bench.BenchError):
                c.command("persistence", host_args=("inspect",), timeout_s=.1)
            r[key] = original
    def test_finish_without_post_action_snapshot_rejects(self):
        c,p=self.console(lambda t:response(t,finished=True,context=context(),invocations=1))
        with self.assertRaises(bench.BenchError):c.command("persistence",host_args=("finish",),timeout_s=.1)
    def test_preview_sends_no_snapshot_or_write(self):
        c=Campaign();bench.persistence_campaign(c,kind="save",timeout_s=1)
        self.assertEqual(c.calls,[("plan","save")])
    def test_explicit_campaign_has_one_write_and_no_recovery(self):
        c=Campaign();bench.persistence_campaign(c,kind="save",timeout_s=1,execute=True,verify=True,finish=True)
        self.assertEqual(c.calls,[("plan","save"),("snapshot",),("begin","save"),("verify",),("finish",)])
    def test_failed_lost_and_pending_write_never_replay_or_cleanup(self):
        for fault in ("begin","lost_ack","pending"):
            c=Campaign(fault)
            with self.subTest(fault=fault),self.assertRaises(bench.BenchError):bench.persistence_campaign(c,kind="save",timeout_s=2,execute=True,verify=True,finish=True)
            self.assertEqual(c.calls.count(("begin","save")),1);self.assertNotIn(("verify",),c.calls);self.assertNotIn(("finish",),c.calls)
            self.assertLessEqual(c.calls.count(("inspect",)),100)
    def test_bad_campaign_options_fail_before_console(self):
        c=Campaign()
        with self.assertRaises(ValueError):bench.persistence_campaign(c,kind="save",timeout_s=1,verify=True)
        self.assertFalse(c.calls)

if __name__ == "__main__":
    unittest.main()
