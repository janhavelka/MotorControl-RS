"""Validate the ordinary Arduino and IDF TL57 transcripts through the bench client."""
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_probe as bench


def transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    handles, terminals, received = {}, [], []
    operation = None
    for line in subprocess.check_output([executable, "--transcript"], text=True, timeout=30).splitlines():
        item = json.loads(line, object_pairs_hook=bench.unique_object)
        if item["type"] == "traffic":
            console._dispatch(item)
            assert item["profile"] == bench.tl57.PROFILE
            if item["kind"] in ("TX", "RX"):
                decoded = item["decoded"]
                assert decoded["register_start"] == decoded["register_count"] == 1
                assert decoded["register_names"] == ["RAW_VERSION_WORD"]
                if item["kind"] == "RX":
                    received.append(decoded["exception_code"])
            continue
        request = item["id"]
        if request not in handles:
            command = "debug" if request == 10 else ("tl57-probe", "result", "result", "release")[(request - 20) % 4]
            handle = bench.Command(console, request, command, 0, 1, 2 if command == "tl57-probe" else None,
                                   None, operation if command in ("result", "release") else None)
            if command == "debug":
                handle.host_args = ("decoded",)
            handles[request] = console.pending[request] = handle
        console._dispatch(item)
        if item["command"] == "tl57-probe" and item["type"] == "reply":
            operation = handles[request].operation_id
        if item["type"] == "tl57_probe":
            terminals.append((item["raw_version"], item["detail"], item["execution"]))
            forged = dict(item, raw_version=1)
            try:
                bench.tl57.check_probe(forged, 2, False)
            except bench.BenchError:
                pass
            else:
                raise AssertionError("forged raw version accepted")
    assert received == [0, 1, 5, 255]
    assert terminals == [(0x4eea, 0, "acknowledged"), (None, 1, "rejected"),
                         (None, 5, "unknown"), (None, 255, "unknown")]
    return terminals


if __name__ == "__main__":
    assert len(sys.argv) == 3 and transcript(sys.argv[1]) == transcript(sys.argv[2])
