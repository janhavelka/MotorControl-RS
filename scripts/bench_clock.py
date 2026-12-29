"""Use one monotonic time source for a recorded case and its nested helpers."""
from contextlib import contextmanager
from contextvars import ContextVar
import time


_timing = ContextVar("bench_timing", default=None)


@contextmanager
def using(clock, sleeper):
    token = _timing.set((clock, sleeper))
    try:
        yield
    finally:
        _timing.reset(token)


def monotonic():
    timing = _timing.get()
    return timing[0]() if timing else time.monotonic()


def sleep(seconds):
    timing = _timing.get()
    return timing[1](seconds) if timing else time.sleep(seconds)
