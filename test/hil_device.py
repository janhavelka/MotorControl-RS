"""Record synthetic USB bytes from the native reference application on its fake UART."""
import subprocess

from hil_rehearsal import Clock, MAX_EXCHANGES, hil_stress, records


def relations(addresses, functions=None):
    baseline = records.load_baseline()
    members = []
    for address in addresses:
        reads = baseline["drives"][str(address)]["reads"]
        members.append(dict(address=address, raw_word=reads["motion-profile"]["raw"][0],
                            config=reads["config"]["raw"], minimum_rpm=47,
                            input_functions=functions or reads["io"]["raw"][1:5],
                            evidence="synthetic:minimum", activation_evidence="synthetic:activation"))
    return members


class Device:
    def __init__(self, executable, profile="ESS"):
        self.clock = Clock()
        self.rows = []
        self.pending = bytearray()
        self.closed = False
        self.last = 0
        mode = {"ESS": "console", "LC57BK": "lc57", "TL57": "tl57"}[profile]
        self.child = subprocess.Popen([executable, "--synthetic-" + mode], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, text=True, encoding="utf-8")
        if profile != "ESS":
            return
        baseline = records.load_baseline()
        for address in (1, 2, 4):
            drive = baseline["drives"][str(address)]
            ident = drive["live"]["identity"]["raw"]
            words = [0] * 0x140
            words[:4] = [ident[k] for k in ("raw_model", "raw_version", "raw_active_node", "raw_dip")]
            words[7] = 1
            for field in drive["fields"]:
                value = field["value"]
                values = value if isinstance(value, list) else [value]
                offset = int(field["register"], 16)
                words[offset:offset+len(values)] = [v & 65535 for v in values]
            self.child.stdin.write(" ".join(map(str, words)) + "\n")
        self.child.stdin.flush()

    def tick(self, line):
        if self.closed:
            raise RuntimeError("fake USB closed")
        self.child.stdin.write(line + "\n")
        self.child.stdin.flush()
        for received in self.child.stdout:
            if received.startswith("#tick "):
                now = int(received.split()[1])
                elapsed = now - self.last
                self.last = now
                self.clock.sleep(elapsed / 1e6)
                self.rows[-1]["ticks"].append([elapsed, len(self.rows[-1]["rx"])])
                return
            if received.strip():
                self.rows[-1]["rx"].append(received.rstrip("\n"))
                self.pending.extend(received.encode("utf-8"))
        raise RuntimeError("native console stopped")

    def write(self, data):
        if len(self.rows) >= MAX_EXCHANGES:
            raise ValueError("too many exchanges")
        tx = data.decode("utf-8").rstrip("\n")
        self.rows.append(dict(tx=tx, rx=[], ticks=[]))
        self.tick(tx)
        return len(data)

    def sleep(self, seconds):
        delay = round(seconds * 1e6)
        if not self.rows or not 1 <= delay <= 2000000:
            self.clock.sleep(seconds)
            return
        self.tick("#" + str(delay))
        self.rows[-1]["ticks"][-1].append(delay)

    def read(self, size):
        if not self.pending:
            if not self.rows:
                self.clock.sleep(.01)
            else:
                self.tick("")
        data = bytes(self.pending[:size])
        del self.pending[:size]
        return data

    def close(self):
        if not self.closed:
            self.closed = True
            self.child.stdin.close()
            self.child.stdout.close()
            try:
                self.child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.child.kill()
                self.child.wait()
                raise
            if self.child.returncode:
                raise RuntimeError("fake console exited with %d" % self.child.returncode)


class StreamDevice(Device):
    """Keep only the current K1 exchange in memory."""
    def __init__(self, executable, stream):
        super().__init__(executable)
        self.stream = stream
        self.count = 0

    def flush(self):
        if self.rows:
            if self.count >= MAX_EXCHANGES:
                raise ValueError("too many exchanges")
            self.stream.write(hil_stress.encode(self.rows.pop()))
            self.count += 1

    def write(self, data):
        self.flush()
        return super().write(data)

    def close(self):
        try:
            self.flush()
        finally:
            super().close()
