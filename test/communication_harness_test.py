"""Communication grammar, evidence correlation and finite no-replay procedures."""
import copy
import importlib.util
import json
import sys
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
spec = importlib.util.spec_from_file_location("bench_communication", ROOT / "scripts/bench_probe.py")
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


def endpoint(address=1, baud=115200):
    return dict(target=1,address=address,generation=9,baud=baud,data_bits=8,parity=1,stop_bits=1,serial_known=True)


def observation(step=0, *, failed=False):
    raw=bytes.fromhex("010600140003") if step==0 else bytes.fromhex("0103020003")
    raw+=bench.wire_crc(raw).to_bytes(2,"little")
    wire=dict(step=step,event=1 if failed else 0,tx_accepted=8,tx_complete=True,response_confirmed=not failed,
              qualified=not failed,execution_unknown=failed,earliest_us=0 if failed else 1100,
              latest_us=0 if failed else 1150,delivered_us=1200,frame_error=0,status="TIMEOUT" if failed else "OK",detail=0,
              raw_hex="" if failed else raw.hex(),received_length=0 if failed else len(raw))
    return dict(eligible_us=1000,deadline_us=20000,wire=wire,endpoint=endpoint(),readback_known=bool(step and not failed),readback=3 if step else 0)


def context(**changes):
    c=dict(operation_id=5,field="baud",register=20,previous=0,requested=3,readback=0,readback_known=False,
           observed_active_known=False,activation_unknown=True,effects=True,uncertain=True,execution=1,state=2,
           outcome=1,write_outcome=1,step=0,confirmations=0,save="unresolved",restart="required",status="OK",detail=0,
           deadline_us=20000,before=endpoint(),requested_endpoint=endpoint(baud=9600),observed_active=endpoint(),
           write_evidence=observation(),confirmation_evidence=[])
    c.update(changes)
    return c


def response(tokens=(), **changes):
    expected=bench.communication_arguments(tokens)
    plan=None
    if expected["action"] in (0,1):
        plan={k:v for k,v in expected.items() if k!="action"}
        plan.setdefault("address",1)
        address=plan["field"]=="address"
        plan.update(writes=1,save="required" if address else "unresolved",restart="unresolved" if address else "required",activation="unresolved")
    item=dict(type="reply",profile="ess_rs",id=1,command="communication",ok=True,result="done",action=expected["action"],
              pending=False,owned=False,route_ready=True,save_sent=False,restart_performed=False,write_replayed=False,plan=plan,context=None,
              host=dict(active=dict(baud=115200,format="8N1"),active_known=True,blocked=False,serial_generation=1,actual_baud=115200,failure="none"))
    item.update(changes)
    return item


class Clock:
    def __init__(self):self.now=0
    def __call__(self):return self.now
    def sleep(self,duration):self.now+=duration


class Port:
    def __init__(self, factory):self.factory=factory;self.data=b"";self.sent=[]
    def write(self,data):
        self.sent.append(data)
        tokens=data.decode().strip().split()
        item=self.factory(tuple(tokens[2:]))
        item["id"]=int(tokens[0][1:])
        self.data+=json.dumps(item).encode()+b"\n"
        return len(data)
    def read(self,size):
        out,self.data=self.data[:size],self.data[size:]
        return out


class Campaign:
    def __init__(self, fail=None, route=True):
        self.clock=Clock();self.sleep=self.clock.sleep;self.calls=[];self.events=[];self.fail=fail;self.route=route;self.emit=lambda *a,**k:self.events.append((a,k))
    def command(self,name,*,host_args,timeout_s):
        assert name=="communication"
        self.calls.append(host_args)
        item=response(host_args,route_ready=self.route)
        if host_args[0] in ("host", "finish"):item["context"]=context()
        if host_args[0]=="begin":item.update(owned=True,pending=self.fail=="pending",context=context())
        if host_args[0]=="inspect":item.update(owned=True,pending=self.fail=="pending",context=context())
        if host_args[0]=="confirm":item.update(owned=True,context=context(observed_active_known=True))
        if self.fail==host_args[0]:item.update(ok=False,result="failed")
        if self.fail=="lost_ack" and host_args[0]=="begin":item.update(context=context(state=3,status="TIMEOUT",uncertain=True))
        return item


# Exact inspection replies emitted by the real application/owner/runner with UART
# fakes at 4a5d09d. Calls use the existing communication_app_test.cpp helpers.
# Cases: rejected03; rejected03 plus unchanged readback; exception05;
# rejected03 plus requested-then-previous readbacks; address echo;
# pending write; rejected03 plus pending confirmation. Each starts fresh.
APPLICATION_INSPECTIONS = tuple(json.loads(line) for line in r'''
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":false,"observed_active_known":false,"activation_unknown":true,"effects":true,"uncertain":false,"execution":2,"state":3,"outcome":5,"write_outcome":5,"step":0,"confirmations":0,"save":"unresolved","restart":"required","status":"EXCEPTION","detail":3,"deadline_us":742738,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"0186030261","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248240,"latest_us":248268,"delivered_us":248290,"transport_detail":1,"status":"EXCEPTION","detail":3,"frame_error":10}},"confirmation_evidence":[]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":true,"observed_active_known":true,"activation_unknown":true,"effects":true,"uncertain":false,"execution":2,"state":3,"outcome":4,"write_outcome":5,"step":1,"confirmations":1,"save":"unresolved","restart":"required","status":"ILLEGAL_VALUE","detail":18,"deadline_us":954631,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"0186030261","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248240,"latest_us":248268,"delivered_us":248290,"transport_detail":1,"status":"EXCEPTION","detail":3,"frame_error":10}},"confirmation_evidence":[{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":454631,"deadline_us":954631,"readback_known":true,"readback":0,"wire":{"step":1,"event":0,"raw_hex":"0103020000B844","received_length":7,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":460305,"latest_us":460337,"delivered_us":460367,"transport_detail":1,"status":"OK","detail":0,"frame_error":0}}]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":false,"observed_active_known":false,"activation_unknown":true,"effects":true,"uncertain":true,"execution":3,"state":3,"outcome":5,"write_outcome":5,"step":0,"confirmations":0,"save":"unresolved","restart":"required","status":"EXCEPTION","detail":5,"deadline_us":742738,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"0186058263","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248240,"latest_us":248268,"delivered_us":248290,"transport_detail":1,"status":"EXCEPTION","detail":5,"frame_error":10}},"confirmation_evidence":[]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":true,"observed_active_known":true,"activation_unknown":true,"effects":true,"uncertain":true,"execution":2,"state":3,"outcome":4,"write_outcome":5,"step":2,"confirmations":2,"save":"unresolved","restart":"required","status":"ILLEGAL_VALUE","detail":18,"deadline_us":756040,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"0186030261","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248240,"latest_us":248268,"delivered_us":248290,"transport_detail":1,"status":"EXCEPTION","detail":3,"frame_error":10}},"confirmation_evidence":[{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":249299,"deadline_us":749299,"readback_known":true,"readback":1,"wire":{"step":1,"event":0,"raw_hex":"01030200017984","received_length":7,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":254969,"latest_us":255001,"delivered_us":255031,"transport_detail":1,"status":"OK","detail":0,"frame_error":0}},{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":256040,"deadline_us":756040,"readback_known":true,"readback":0,"wire":{"step":2,"event":0,"raw_hex":"0103020000B844","received_length":7,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":261720,"latest_us":261752,"delivered_us":261782,"transport_detail":1,"status":"OK","detail":0,"frame_error":0}}]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":false,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"address","register":19,"previous":1,"requested":2,"readback":0,"readback_known":false,"observed_active_known":false,"activation_unknown":true,"effects":true,"uncertain":true,"execution":3,"state":3,"outcome":2,"write_outcome":2,"step":0,"confirmations":0,"save":"required","restart":"unresolved","status":"ILLEGAL_VALUE","detail":19,"deadline_us":742738,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":2,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"010600130002F9CE","received_length":8,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248508,"latest_us":248548,"delivered_us":248554,"transport_detail":1,"status":"OK","detail":0,"frame_error":0}},"confirmation_evidence":[]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":true,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":false,"observed_active_known":false,"activation_unknown":true,"effects":false,"uncertain":false,"execution":0,"state":1,"outcome":0,"write_outcome":0,"step":0,"confirmations":0,"save":"unresolved","restart":"required","status":"OK","detail":0,"deadline_us":742738,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"write_evidence":{"endpoint":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"eligible_us":0,"deadline_us":0,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"","received_length":0,"tx_accepted":0,"tx_complete":false,"response_confirmed":false,"qualified":false,"execution_unknown":false,"earliest_us":0,"latest_us":0,"delivered_us":0,"transport_detail":0,"status":"OK","detail":0,"frame_error":0}},"confirmation_evidence":[]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":1,"actual_baud":115211,"failure":"none"}}
{"type":"reply","profile":"ess_rs","id":999,"command":"communication","ok":true,"result":"done","action":-1,"pending":true,"owned":true,"route_ready":true,"save_sent":false,"restart_performed":false,"write_replayed":false,"plan":null,"context":{"operation_id":2,"field":"baud","register":20,"previous":0,"requested":1,"readback":0,"readback_known":false,"observed_active_known":false,"activation_unknown":true,"effects":true,"uncertain":false,"execution":2,"state":1,"outcome":0,"write_outcome":5,"step":1,"confirmations":1,"save":"unresolved","restart":"required","status":"OK","detail":0,"deadline_us":749299,"before":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"requested_endpoint":{"target":1,"address":1,"generation":1,"baud":38400,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"observed_active":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"write_evidence":{"endpoint":{"target":1,"address":1,"generation":1,"baud":115200,"data_bits":8,"parity":1,"stop_bits":1,"serial_known":true},"eligible_us":242738,"deadline_us":742738,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"0186030261","received_length":5,"tx_accepted":8,"tx_complete":true,"response_confirmed":true,"qualified":true,"execution_unknown":false,"earliest_us":248240,"latest_us":248268,"delivered_us":248290,"transport_detail":1,"status":"EXCEPTION","detail":3,"frame_error":10}},"confirmation_evidence":[{"endpoint":{"target":0,"address":0,"generation":0,"baud":0,"data_bits":0,"parity":0,"stop_bits":0,"serial_known":false},"eligible_us":0,"deadline_us":0,"readback_known":false,"readback":0,"wire":{"step":0,"event":0,"raw_hex":"","received_length":0,"tx_accepted":0,"tx_complete":false,"response_confirmed":false,"qualified":false,"execution_unknown":false,"earliest_us":0,"latest_us":0,"delivered_us":0,"transport_detail":0,"status":"OK","detail":0,"frame_error":0}}]},"host":{"active":{"baud":115200,"format":"8N1"},"active_known":true,"blocked":false,"serial_generation":2,"actual_baud":115211,"failure":"none"}}
'''.strip().splitlines())


class CommunicationTests(unittest.TestCase):
    def console(self, factory=response):
        clock=Clock();port=Port(factory);console=bench.Console(port,clock=clock,sleeper=clock.sleep);console.identified=True
        return console,port
    def emitted(self, index, mutate=None):
        item = copy.deepcopy(APPLICATION_INSPECTIONS[index])
        if mutate:
            mutate(item["context"])
        c, _ = self.console(lambda tokens: item)
        return c.command("communication", host_args=("inspect",), timeout_s=.1)
    def test_actual_application_rejections_history_address_echo_and_pending(self):
        for index, original in enumerate(APPLICATION_INSPECTIONS):
            with self.subTest(index=index):
                self.assertEqual(self.emitted(index)["context"], original["context"])
    def test_actual_write_closure_and_supplied_uncertainty_determine_execution(self):
        def boundary(c, late):
            e = c["write_evidence"]
            e["deadline_us"] = c["deadline_us"] = e["wire"]["latest_us"] - int(late)
            e["wire"]["delivered_us"] += 1000000
        self.assertEqual(self.emitted(0, lambda c: boundary(c, False))["context"]["execution"], 2)
        mutations = (
            lambda c: boundary(c, True),
            lambda c: c["write_evidence"]["wire"].update(execution_unknown=True),
            lambda c: c["write_evidence"]["wire"].update(detail=5),
            lambda c: c["write_evidence"]["wire"].update(raw_hex="0186030000"),
        )
        for mutate in mutations:
            with self.subTest(mutate=mutate), self.assertRaises(bench.BenchError):
                self.emitted(0, mutate)
        for execution in (0, 1, 2):
            with self.subTest(execution=execution), self.assertRaises(bench.BenchError):
                self.emitted(2, lambda c: c.update(execution=execution, uncertain=False))
        with self.assertRaises(bench.BenchError):
            self.emitted(4, lambda c: c.update(execution=1))  # Address echo remains UNKNOWN.
    def test_actual_rejected_readbacks_retain_uncertainty_history(self):
        with self.assertRaises(bench.BenchError):
            self.emitted(1, lambda c: c.update(uncertain=True))  # Unchanged previous value is expected.
        with self.assertRaises(bench.BenchError):
            self.emitted(3, lambda c: c.update(uncertain=False))  # Requested, then previous, is contradictory.
        def contradictory(c):
            e = c["confirmation_evidence"][0]
            prefix = bytes.fromhex(e["wire"]["raw_hex"])[:3] + bytes((0, 2))
            e["wire"]["raw_hex"] = (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
            e["readback"] = c["readback"] = 2
        with self.assertRaises(bench.BenchError):
            self.emitted(1, contradictory)  # A third value cannot retain the unchanged-value disposition.
    def test_grammar_is_finite(self):
        for tokens in [("begin","address","0"),("begin","baud","57600"),("plan","format","8E2"),("save",),("host","all"),("confirm","random"),("begin","baud","9600","248")]:
            with self.subTest(tokens=tokens),self.assertRaises(ValueError):bench.communication_arguments(tokens)
        for i,name in enumerate(bench.HOST_FORMATS):self.assertEqual(bench.communication_arguments(("plan","format",name))["value"],i)
    def test_real_console_wire_is_correlated_and_not_generic_operation(self):
        c,p=self.console()
        r=c.command("communication",host_args=("plan","baud","9600","1"),timeout_s=.1)
        self.assertTrue(r["ok"]);self.assertEqual(p.sent,[b"@1 communication plan baud 9600 1\n"])
        self.assertFalse(c.operations)
    def test_rejects_wrong_plan_and_action_and_false_activation(self):
        for mutate in [lambda r:r.update(action=6),lambda r:r["plan"].update(value=0),lambda r:r.update(save_sent=True),
                       lambda r:r.update(context=context(activation_unknown=False))]:
            def factory(tokens):
                r=response(tokens);mutate(r);return r
            c,p=self.console(factory)
            with self.assertRaises(bench.BenchError):c.command("communication",host_args=("plan","baud","9600","1"),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
    def test_refused_begin_preserves_diagnostics(self):
        c,p=self.console(lambda t:response(t,ok=False,result="unavailable",route_ready=False))
        r=c.command("communication",host_args=("begin","baud","9600"),timeout_s=.1)
        self.assertFalse(r["ok"]);self.assertFalse(r["route_ready"]);self.assertEqual(len(p.sent),1)
    def test_first_refused_begin_can_inspect_existing_different_session(self):
        retained=context(step=1,confirmations=1,state=3,outcome=6,status="TIMEOUT",
                         confirmation_evidence=[observation(1,failed=True)])
        c,p=self.console(lambda t:response(t,ok=False,result="busy",owned=True,context=retained))
        r=c.command("communication",host_args=("begin","baud","38400","2"),timeout_s=.1)
        self.assertFalse(r["ok"])
        self.assertEqual(r["context"],retained)
        self.assertEqual(len(p.sent),1)
    def test_begin_requires_context_and_exact_target(self):
        for retained in (None, context()):
            c,p=self.console(lambda t:response(t,owned=True,context=retained))
            with self.subTest(retained=retained),self.assertRaises(bench.BenchError):
                c.command("communication",host_args=("begin","baud","9600","2"),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
        c,p=self.console(lambda t:response(t,owned=True,context=context()))
        self.assertTrue(c.command("communication",host_args=("begin","baud","9600","1"),timeout_s=.1)["ok"])
    def test_selected_host_and_confirmation_match_requested_candidate(self):
        confirmed=context(step=1,confirmations=1,outcome=3,readback_known=True,readback=3,uncertain=False,
                          observed_active_known=True,confirmation_evidence=[observation(1)])
        for action,retained in (("host",context()),("confirm",confirmed)):
            def factory(tokens):
                r=response(tokens,owned=True,context=retained)
                # For confirm the host switched correctly, but the evidence is
                # from the other candidate. Both must be independently checked.
                if action=="confirm":r["host"]["active"]["baud"]=9600
                return r
            c,p=self.console(factory)
            with self.subTest(action=action),self.assertRaises(bench.BenchError):
                c.command("communication",host_args=(action,"requested"),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
        c,p=self.console(lambda t:response(t,owned=True,context=confirmed))
        self.assertTrue(c.command("communication",host_args=("confirm","before"),timeout_s=.1)["ok"])
    def test_pending_confirmation_retains_selected_candidate_through_inspection(self):
        pending=context(step=1,confirmations=1,state=1,outcome=0,confirmation_evidence=[
            dict(eligible_us=0,deadline_us=0,wire={})])
        confirmed=context(step=1,confirmations=1,outcome=3,readback_known=True,readback=3,uncertain=False,
                          observed_active_known=True,confirmation_evidence=[observation(1)])
        def factory(tokens):
            r=response(tokens,owned=True,pending=tokens[0]=="confirm",
                       context=pending if tokens[0]=="confirm" else confirmed)
            r["host"]["active"]["baud"]=9600
            return r
        c,p=self.console(factory)
        self.assertTrue(c.command("communication",host_args=("confirm","requested"),timeout_s=.1)["pending"])
        with self.assertRaises(bench.BenchError):
            c.command("communication",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(len(p.sent),2)
    def test_false_context_source_requirements_are_rejected(self):
        for field in ("save","restart"):
            retained=context(**{field:"not_required"})
            c,p=self.console(lambda t:response(t,context=retained))
            with self.subTest(field=field),self.assertRaises(bench.BenchError):
                c.command("communication",host_args=("inspect",),timeout_s=.1)
    def test_inspection_cannot_replace_or_drop_session(self):
        for replacement in (None,context(operation_id=6)):
            retained=context()
            c,p=self.console(lambda t:response(t,context=retained))
            c.command("communication",host_args=("inspect",),timeout_s=.1)
            retained=replacement
            with self.subTest(replacement=replacement),self.assertRaises(bench.BenchError):
                c.command("communication",host_args=("inspect",),timeout_s=.1)
            self.assertEqual(len(p.sent),2)
    def test_refused_selection_and_new_begin_preserve_valid_diagnostics(self):
        retained=context(state=3,outcome=6,status="TIMEOUT",write_outcome=6,execution=3,
                         uncertain=True,write_evidence=observation(failed=True))
        c,p=self.console(lambda t:response(t,owned=True,context=retained,
            ok=t[0]!="host",result="failed" if t[0]=="host" else "done"))
        c.command("communication",host_args=("inspect",),timeout_s=.1)
        self.assertFalse(c.command("communication",host_args=("host","requested"),timeout_s=.1)["ok"])
        # An explicit new begin may replace the historical session.
        retained=context(operation_id=6)
        self.assertTrue(c.command("communication",host_args=("begin","baud","9600","1"),timeout_s=.1)["ok"])
    def test_begin_cannot_reuse_old_session_or_confirmation(self):
        for replacement in (context(), context(operation_id=6,step=1,confirmations=1,outcome=3,
                readback_known=True,readback=3,uncertain=False,observed_active_known=True,confirmation_evidence=[observation(1)])):
            retained=context()
            c,p=self.console(lambda t:response(t,owned=t[0]=="begin",context=retained))
            c.command("communication",host_args=("plan","baud","9600","1"),timeout_s=.1)
            retained=replacement
            with self.subTest(replacement=replacement),self.assertRaises(bench.BenchError):
                c.command("communication",host_args=("begin","baud","9600","1"),timeout_s=.1)
            self.assertEqual(len(p.sent),2)
    def test_retained_candidates_cannot_change_on_inspection(self):
        retained=context()
        c,p=self.console(lambda t:response(t,owned=True,context=copy.deepcopy(retained)))
        c.command("communication",host_args=("inspect",),timeout_s=.1)
        retained["before"]["generation"]+=1
        with self.assertRaises(bench.BenchError):c.command("communication",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(len(p.sent),2)
    def test_preview_never_writes(self):
        c=Campaign();bench.communication_campaign(c,field="baud",value="9600",address=1,timeout_s=1)
        self.assertEqual(c.calls,[("plan","baud","9600","1")])
    def test_lost_write_budget_cannot_change_after_confirmation(self):
        retained=context(state=3,outcome=6,status="TIMEOUT",write_outcome=6,execution=3,uncertain=True,write_evidence=observation(failed=True))
        c,p=self.console(lambda t:response(t,owned=True,context=copy.deepcopy(retained)))
        c.command("communication",host_args=("inspect",),timeout_s=.1)
        retained.update(confirmations=1,step=1,deadline_us=40000,
                        confirmation_evidence=[observation(1,failed=True)])
        c.command("communication",host_args=("inspect",),timeout_s=.1)
        retained["write_evidence"]["deadline_us"]=40000
        with self.assertRaises(bench.BenchError):c.command("communication",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(len(p.sent),3)
    def test_completed_confirmation_budget_is_immutable(self):
        retained=context(confirmations=1,step=1,state=3,outcome=6,status="TIMEOUT",
            confirmation_evidence=[observation(1,failed=True)])
        c,p=self.console(lambda t:response(t,owned=True,context=copy.deepcopy(retained)))
        c.command("communication",host_args=("inspect",),timeout_s=.1)
        retained["confirmation_evidence"][0]["eligible_us"]+=1
        with self.assertRaises(bench.BenchError):c.command("communication",host_args=("inspect",),timeout_s=.1)
        self.assertEqual(len(p.sent),2)
    def test_fabricated_confirmation_or_provenance_is_rejected(self):
        valid=context(step=1,confirmations=1,outcome=3,readback_known=True,readback=3,uncertain=False,
            observed_active_known=True,confirmation_evidence=[observation(1)])
        mutations=[lambda r:r.update(write_evidence={}),lambda r:r.update(confirmations=0),
            lambda r:r.update(outcome=1),lambda r:r["observed_active"].update(address=4),
            lambda r:r["confirmation_evidence"][0]["endpoint"].update(generation=10),
            lambda r:r["confirmation_evidence"][0]["wire"].update(raw_hex="01030200030000"),
            lambda r:r["confirmation_evidence"][0].update(readback=2),
            lambda r:r["confirmation_evidence"][0]["wire"].update(response_confirmed=False)]
        for mutate in mutations:
            broken=copy.deepcopy(valid);mutate(broken)
            c,p=self.console(lambda t:response(t,owned=True,context=broken))
            with self.subTest(broken=broken),self.assertRaises(bench.BenchError):c.command("communication",host_args=("inspect",),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
        c,p=self.console(lambda t:response(t,owned=True,context=valid))
        self.assertTrue(c.command("communication",host_args=("inspect",),timeout_s=.1)["ok"])
    def test_finish_requires_proven_matching_host_context(self):
        confirmed=context(step=1,confirmations=1,outcome=3,readback_known=True,readback=3,uncertain=False,
            observed_active_known=True,confirmation_evidence=[observation(1)])
        for retained,bad_host in ((context(),False),(confirmed,True)):
            def factory(tokens):
                r=response(tokens,context=retained)
                if bad_host:r["host"]["active"]["baud"]=9600
                return r
            c,p=self.console(factory)
            with self.assertRaises(bench.BenchError):c.command("communication",host_args=("finish",),timeout_s=.1)
            self.assertEqual(len(p.sent),1)
        c,p=self.console(lambda t:response(t,context=confirmed))
        self.assertTrue(c.command("communication",host_args=("finish",),timeout_s=.1)["ok"])
    def test_missing_route_no_begin(self):
        c=Campaign(route=False)
        with self.assertRaises(bench.BenchError):bench.communication_campaign(c,field="baud",value="9600",address=1,timeout_s=1,execute=True)
        self.assertEqual(len(c.calls),1)
    def test_explicit_success_one_write_one_read_finish(self):
        c=Campaign();bench.communication_campaign(c,field="baud",value="9600",address=1,timeout_s=1,execute=True,confirm="before",finish=True)
        self.assertEqual([x[0] for x in c.calls],["plan","begin","host","confirm","finish"])
    def test_address_echo_continues_to_confirmation(self):
        # Wired bench 17 D1 (10 December 2026): the designed ADDRESS_ACK_UNRESOLVED
        # outcome continues to the confirmation read; anything else still stops.
        echoed=dict(APPLICATION_INSPECTIONS[4]["context"],operation_id=5) # The fake session's ID.
        def run(begin_context, field="address", value="2"):
            class AddressCampaign(Campaign):
                def command(self,name,*,host_args,timeout_s):
                    item=super().command(name,host_args=host_args,timeout_s=timeout_s)
                    if host_args[0]=="begin":item["context"]=copy.deepcopy(begin_context)
                    return item
            c=AddressCampaign()
            bench.communication_campaign(c,field=field,value=value,address=1,timeout_s=1,execute=True,confirm="before")
            return [x[0] for x in c.calls]
        self.assertEqual(run(echoed),["plan","begin","host","confirm"])
        for mutate in (lambda r:r.update(detail=0),lambda r:r.update(step=1),
                       lambda r:r["write_evidence"]["wire"].update(execution_unknown=True),
                       lambda r:r["write_evidence"]["wire"].update(response_confirmed=False)):
            broken=copy.deepcopy(echoed);mutate(broken)
            with self.subTest(broken=broken),self.assertRaises(bench.BenchError):run(broken)
        with self.assertRaises(bench.BenchError):run(echoed,field="baud",value="9600")
    def test_campaign_stops_if_pending_session_changes(self):
        class ReplacedCampaign(Campaign):
            def command(self,name,*,host_args,timeout_s):
                item=super().command(name,host_args=host_args,timeout_s=timeout_s)
                if host_args[0]=="begin":item["pending"]=True
                if host_args[0]=="inspect":item["context"]["operation_id"]+=1
                return item
        c=ReplacedCampaign()
        with self.assertRaises(bench.BenchError):
            bench.communication_campaign(c,field="baud",value="9600",address=1,
                                         timeout_s=1,execute=True,confirm="requested",finish=True)
        self.assertEqual([x[0] for x in c.calls],["plan","begin","inspect"])
    def test_campaign_stops_if_write_poll_returns_confirmation(self):
        class AdvancedCampaign(Campaign):
            def command(self,name,*,host_args,timeout_s):
                item=super().command(name,host_args=host_args,timeout_s=timeout_s)
                if host_args[0]=="begin":item["pending"]=True
                if host_args[0]=="inspect":item["context"]["step"]=1
                return item
        c=AdvancedCampaign()
        with self.assertRaises(bench.BenchError):
            bench.communication_campaign(c,field="baud",value="9600",address=1,
                                         timeout_s=1,execute=True,confirm="requested",finish=True)
        self.assertEqual([x[0] for x in c.calls],["plan","begin","inspect"])
    def test_failure_has_no_replay_or_automatic_cleanup(self):
        for failure in ("begin","lost_ack","host","confirm","pending"):
            c=Campaign(fail=failure)
            with self.subTest(failure=failure),self.assertRaises(bench.BenchError):
                bench.communication_campaign(c,field="baud",value="9600",address=1,timeout_s=.1,execute=True,confirm="requested",finish=True)
            self.assertEqual(sum(x[0]=="begin" for x in c.calls),1)
            self.assertLessEqual(sum(x[0]=="confirm" for x in c.calls),1)
            self.assertNotIn(("finish",),c.calls)
            if failure in ("begin","lost_ack","pending"):self.assertNotIn(("host","requested"),c.calls)


if __name__=="__main__":unittest.main()
