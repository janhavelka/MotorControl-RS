"""Deterministic K2 Console recordings from the existing per-member stress simulator."""
from contextlib import redirect_stdout
import gzip

import hil_stress
from stress_cleanup import ComparisonConsole


class Device:
    def __init__(self, stream):
        # This is the stage 17 comparison model. Its word 29 does not cover drive 4 word 30.
        self.model = ComparisonConsole(start=29)
        self.stream = stream

    def time(self):
        return self.model.time

    monotonic = time

    def __getattr__(self, name):
        target = getattr(self.model, name)
        if name not in ("send", "simple", "terminal", "pump", "release_all", "reset_mcu"):
            return target

        def call(*args):
            result = target(*args)
            if name == "send" and args[0] == "drv":
                result.update(output_blocked=0, output_short_writes=0, input_dropped=0,
                              stop_evidence_overwritten=0, usb_stall=dict(count=0, active=False))
            if name == "send" and args[0] == "memory":
                result.update(valid=True, internal_min=90000, stack_free_bytes=4096)
            if name == "send" and args[0] == "stats":
                result.update(capture_faults=0, rx_errors=0, timeouts=0, sample_gap_exceeded=False,
                              cache_interrupted=False, max_poll_gap_us=26, trace_overwritten=0)
            if name == "send" and args[0] == "bench":
                result.update(outputs=[dict(name=n, ons=0, active=False, off_reason="boot")
                                       for n in ("relay1", "relay2", "mosfet1", "mosfet2")])
            if name == "send" and len(args) == 1:
                args = (*args, None)
            self.stream.write(hil_stress.encode(dict(request=[name, *args], next_id=self.model.next_id,
                                                     reply=result)))
            return result
        return call


def record(path, root, framework, image, key, relays):
    args, spec = hil_stress.arguments(key.split("/")[-1], root, relays)
    with gzip.open(path, "xb", compresslevel=1) as stream:
        stream.write(hil_stress.encode(dict(case=key, fixture="sim-ess", framework=framework, image=image)))
        device = Device(stream)
        with (path.parent / (path.stem + ".log")).open("x", encoding="utf-8") as log, redirect_stdout(log):
            code = hil_stress.stress.run_workload(args, console=device, timer=device)
        if code or not device.closed or any(v != device.original for v in device.profile.values()):
            raise AssertionError((key, code, device.sent[-5:]))
    return spec
