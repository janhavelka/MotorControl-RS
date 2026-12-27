"""PT stop attempts belong to the possible start, across all cleanup paths."""

import bench_group
import bench_probe as probe
import bench_pt_settings as settings
import bench_records as records
import bench_stop_inputs as stops


def stop_confirmed(reply, addresses):
    """A checked stop terminal for every requested member. A later idle read is separate."""
    def identified(row):
        return type(row.get("operation_id")) is int and row["operation_id"] > 0

    def observed(row):
        return (identified(row) and row.get("state") == "succeeded" and
                row.get("execution") == "acknowledged" and row.get("outcome") == "observed" and
                row.get("completion") == "observed" and row.get("uncertain", False) is False
                and row.get("status", "OK") == "OK" and not row.get("raw_alarm"))

    if not isinstance(reply, dict) or reply.get("ok") is not True or not identified(reply):
        return False
    if len(addresses) == 1:
        return (reply.get("address") == addresses[0] and reply.get("action_kind", "stop") == "stop" and
                observed(reply))
    rows = reply.get("members") or []
    return (reply.get("group_kind") == "stop" and reply.get("state") == "succeeded"
            and not reply.get("aborted") and isinstance(rows, list) and all(isinstance(row, dict) for row in rows)
            and len(rows) == len(addresses) and {row.get("address") for row in rows} == set(addresses)
            and len({row.get("operation_id") for row in rows} | {reply["operation_id"]}) == len(rows) + 1
            and all(row.get("admission") == "admitted" and row.get("uncertain") is False
                    and observed(row) for row in rows))


def reset_stops(live, members):
    """Begin a new obligation only when starting another case, arm or serial move."""
    if live.stop_unconfirmed:
        raise probe.BenchError("prior PT stop unconfirmed")
    for address in members:
        live.pt_attempts.pop(address, None)


def current_group(case, reply):
    return (reply.get("binding_generation") == case["binding"] and case.get("declaration")
            and reply.get("declaration") == case["declaration"]
            and (reply.get("host_serial") or {}).get("generation") == case["serial"])


def request_stop(live, addresses, policy, attempt):
    """Record the attempt before calling the console, including on interruption."""
    attempts = live.pt_attempts
    if any(a in attempts for a in addresses):
        raise probe.BenchError("PT stop already attempted")
    prior_unconfirmed = live.stop_unconfirmed
    live.stop_unconfirmed = True
    attempt.update(addresses=list(addresses), policy=policy, confirmed=False)
    live.snapshots.setdefault("pt_stops", []).append(attempt)
    attempts.update(dict.fromkeys(addresses, attempt))
    live.deadman_on_us = None  # The firmware turns the outputs off before servicing a stop.
    try:
        if not live.console.synchronized:
            raise probe.BenchError("console framing lost before PT stop")
        if len(addresses) > 1:
            reply = live.call("group-stop", host_args=(policy,), timeout_s=max(live.timeout, 10))
        else:
            reply = live.call("stop", stop_policy=policy, address=addresses[0])
        attempt["reply"] = reply
        case = live.pt_case
        group = len(addresses) > 1
        bound = not group or (current_group(case, reply) and reply.get("operation_id", 0) > case.get("last_id", 0))
        if not bound or not stop_confirmed(reply, addresses) or reply.get("stop_policy") != policy:
            # The group terminal can prove that some unicasts never went out.
            # Only those drives still need their first independent stop.
            if group and (bound or "members" not in reply):
                for address in bench_group._unsent_stops(reply):
                    if address not in addresses or not live.console.synchronized:
                        continue
                    attempts.pop(address)
                    try:
                        request_stop(live, [address], "fast", {})
                    except BaseException as error:
                        attempt.setdefault("independent_errors", {})[address] = repr(error)
            raise probe.BenchError("unconfirmed PT stop on %s" % list(addresses))
        if group:
            if any(row["operation_id"] <= reply["operation_id"] for row in reply["members"]):
                raise probe.BenchError("stale PT group stop member")
            case["last_id"] = max(row["operation_id"] for row in reply["members"])
        else:
            settings.receipt(live, addresses[0], reply, selected=False)
        attempt["confirmed"] = True
        live.stop_unconfirmed = prior_unconfirmed
        return reply
    except BaseException as error:
        attempt["error"] = repr(error)
        raise


def prepared_stop(live, members, group=False):
    """Stop every outstanding member once, even after a peer's negative terminal."""
    attempts = live.pt_attempts
    pending = [a for a in members if a not in attempts]
    if group and len(pending) > 1 and len(pending) == len(members):
        return request_stop(live, pending, "fast", {})
    first_error = None
    replies = []
    for address in pending:
        try:
            replies.append(request_stop(live, [address], "fast", {}))
        except BaseException as error:
            # Preserve the first failure. A synchronized peer can still be stopped.
            if first_error is None:
                first_error = error
    if first_error is not None:
        raise first_error
    if live.stop_unconfirmed:
        raise probe.BenchError("unconfirmed PT stop, no replay")
    return replies


def verify_stopped(live, members, *, idle_inputs=False):
    """Two immediate consecutive stopped reads at identical raw position per drive."""
    observations = {}
    for address in members:
        rows = observations[address] = []
        evidence = {"address": address, "samples": [], "verified": False}
        live.snapshots.setdefault("pt_standstill", []).append(evidence)

        def capture(row):
            rows.append(row)
            sample = stops.sample(row)
            evidence["samples"].append(dict(sample or {}, operation_id=row.get("operation_id"),
                                            binding=row.get("generation"), serial=(row.get("host_serial") or {}).get("generation")))
            settings.receipt(live, address, row, selected=False)
            if idle_inputs:
                blocks = records._blocks(row)
                if (blocks[0].get("enabled") is not True or blocks[0].get("released") is not False
                        or blocks[1].get("raw_inputs") != 0):
                    raise probe.BenchError("drive %d not ready before PT motion or setup" % address)
            if sample:
                live.samples.append(sample)

        try:
            probe.observe_stopped(live.console, address=address, timeout_s=live.timeout,
                                  attempts=2, stable=True, on_sample=capture)
        except BaseException as error:
            evidence["error"] = repr(error)
            raise
        evidence["verified"] = True
    return observations


def stop_and_verify(live, members):
    """Case and return cleanup share the timed, guard and exception stop history."""
    prepared_stop(live, members)
    return verify_stopped(live, members)
