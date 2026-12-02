"""Check the admitted TL57 probe and passive copied requests."""
from _bench_evidence import check_cached_word, check_family_probe
import _bench_tl57_access as access

PROFILE = "lichuan_tl57_rs485"
COMMAND = "tl57-probe"


def check_cached_probe(value):
    check_cached_word(value, "raw_version")


def check_probe(item, address, pending):
    check_family_probe(item, address, pending, PROFILE, 1, "raw_version", (9600, 19200, 38400, 115200),
                       ("8N1", "8N2", "8E1", "8O1"), (1, 2, 3, 4), 0)


def traffic_window(function, first, count, request):
    if function == 3:
        return any(start <= first and first + count <= start + size for start, size in access.FC03)
    if function == 16:
        return (first, count) in access.FC10
    value = int.from_bytes(request[4:6], "big")
    return function == 6 and (first in access.SETTINGS or value in access.SPECIAL.get(first, ()))
