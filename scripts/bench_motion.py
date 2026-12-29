"""Short, explicitly selected free-shaft experiment phases; never replay writes.

Prepare/print the complete phase before opening COM13. Uses the public console
operations, checked host harness, and the regular firmware image.
No persistence, power control, continuous velocity or endurance loop is included.
"""
import argparse
import json
from pathlib import Path
import time

from bench_probe import (BenchError, board_declares_connected, debug_session,
                         drive_reported_stopped, observe_stopped, stop_observed, wire_crc)
from bench_session import run_recorded

PHASES = ('inspect', 'actions', 'forward', 'absolute', 'return', 'stop-normal', 'stop-fast', 'restore', 'status')
MOTION_PHASES = ('forward', 'absolute', 'return', 'stop-normal', 'stop-fast')
EVENT_TAIL = 32


def profile_snapshot(console, action='read', timeout_s=5, on_command=None):
    """One explicit read/restore attempt and bounded passive settlement.

    The original snapshot belongs to this open console/firmware session. A
    failed restore never triggers another write or implicit recovery.
    """
    if action not in ('read', 'restore') or not 0 < timeout_s <= 60:
        raise ValueError('profile snapshot requires read/restore and a 0..60s deadline')
    clock = getattr(console, 'clock', time.monotonic)
    sleep = getattr(console, 'sleep', time.sleep)
    deadline = clock() + timeout_s
    tokens = (action,)
    for _ in range(101):
        remaining = deadline - clock()
        if remaining <= 0:
            break
        kwargs = dict(host_args=tokens)
        result = console.command('motion-profile', timeout_s=remaining, **kwargs)
        if on_command is not None:
            on_command('motion-profile', kwargs, result)
        if not result['ok']:
            raise BenchError('motion-profile refused/failed: ' + str(result.get('result')))
        if not result['pending']:
            if not result['session_ok']:
                raise BenchError('motion snapshot/restoration failed: ' + result['error'])
            return result
        sleep(min(.01, max(0, deadline - clock())))
        tokens = ('inspect',)
    raise BenchError('motion snapshot/restoration observation bound exhausted')


def restore_profile(console, timeout_s=5, on_command=None):
    """Restore once after the caller's explicit stop/standstill cleanup."""
    result = profile_snapshot(console, 'restore', timeout_s, on_command)
    if not result['restored'] or result['original'] != result['current']:
        raise BenchError('exact motion profile restoration not established')
    return result


def profile_inverse_confirmed(reply, address, binding):
    """Match the FC10 echo and write generations to the pre-restore profile."""
    ack = bytes.fromhex(reply.get("write_reply_hex", ""))
    return (reply.get("phase") == 3 and reply.get("write_tx_complete") is True
            and reply.get("write_closure_qualified") is True and reply.get("write_tx_accepted") == 19
            and len(ack) == 8 and ack[:6] == bytes((address, 16, 0, 0x21, 0, 5)) and wire_crc(ack) == 0
            and all(reply.get("write_" + k) == binding[k] for k in
                    ("binding_generation", "configuration_generation", "serial_generation")))


def check_fixture_identities(console, timeout_s, first=None):
    """Match all three wired ESS drives before changing any drive."""
    identities = {}
    for address in (1, 2, 4):
        read = first if address == 1 and first is not None else console.command(
            'read-identity', address=address, timeout_s=timeout_s)
        identity = read.get('identity') or {}
        if (not read.get('ok') or identity.get('raw_model') != 0x4eea
                or identity.get('raw_version') != 0x29 or identity.get('raw_active_node') != address):
            raise BenchError('unexpected fixture drive at address %d' % address)
        identities[address] = read
    return identities


def signed_position(blocks):
    value = blocks[2].get('raw_position')
    if type(value) is not int or not 0 <= value <= 0xffffffff:
        raise BenchError('missing order-0 feedback')
    return value if value < 0x80000000 else value - 0x100000000


def phase_plan(phase, address=None, comparison=None):
    """Exact plan. An explicit address adds the local drive selection steps."""
    if phase not in PHASES:
        raise ValueError('unknown finite experiment phase')
    if address is not None and (type(address) is not int or not 1 <= address <= 247):
        raise ValueError('ESS address must be an integer within 1..247')
    common = ['version', 'host', 'config', 'stats', 'load', 'read-config 1', 'read-state 1']
    steps = {
        'inspect': ['read-identity 1', 'motion-profile read', 'motion-profile inspect'],
        'actions': ['stop normal 1', 'read-state 1', 'stop fast 1', 'read-state 1',
                    'motor-release 1', 'read-state 1', 'stop fast 1',
                    'enable 1', 'read-state 1', 'stop fast 1', 'read-state 1'],
        'forward': ['motion-profile read', 'read-state 1', 'move relative 100 steps native 60 configured 1', 'read-state 1',
                    'stop fast 1', 'read-state 1'],
        'absolute': ['motion-profile read', 'read-state 1', 'move absolute 100 steps native 60 configured 1', 'read-state 1', 'stop fast 1', 'read-state 1'],
        'return': ['motion-profile read', 'read-state 1', 'move absolute 0 steps native 60 configured 1', 'read-state 1',
                   'stop fast 1', 'read-state 1'],
        'stop-normal': ['motion-profile read', 'read-state 1', 'move relative 250 steps native 60 configured 1',
                        'read-state 1 until new running report (at most 32 reads)',
                        'stop normal 1', 'inspect interrupted move result', 'read-state 1'],
        'stop-fast': ['motion-profile read', 'read-state 1', 'move relative 250 steps native 60 configured 1',
                        'read-state 1 until new running report (at most 32 reads)',
                        'stop fast 1', 'inspect interrupted move result', 'read-state 1'],
        'restore': ['stop fast 1', 'read-state 1', 'motion-profile restore',
                    'motion-profile inspect until settled (at most 100 reads)', 'probe 1'],
        'status': ['motion-profile inspect', 'probe 1'],
    }
    cleanup = ['on failed accepted finite move: one fast stop only if no stop was attempted and framing remains synchronized; then read-state 1'] if phase in MOTION_PHASES else []
    settling = ['after motion/stop: read-state 1 up to ten times, 50ms apart, until not running and raw speed zero'] if phase in MOTION_PHASES else []
    restoration = ['before closing this same connection: restore the saved original motion profile once, only after successful stop and fresh non-running/zero-speed evidence; verify exact readback',
                   'on failed/unknown stop or broken framing: no restore write; retain backup and unknown cleanup'] if phase in MOTION_PHASES else []
    if comparison is not None:
        form, sign = comparison
        if (phase not in ('forward', 'stop-normal', 'stop-fast') or form not in ('relative', 'absolute')
                or sign not in (-1, 1) or address not in (None, 1)):
            raise ValueError('comparison requires drive 1, forward or dynamic stop, and a signed direction')
        delta = sign * (100 if phase == 'forward' else 250)
        target = ('P0' if form == 'absolute' else '') + '%+d' % delta
        steps[phase][2] = 'move %s %s steps native 60 configured 1' % (form, target)
        common.insert(0, 'verify COM13, identity, all three idle with baseline inputs and outputs off')
        common.append('P0 = two matching stopped signed order-0 positions, profile [30,100,100,60,0,5000]')
        settling.append('within those ten reads require consecutive zeros at the same position with RUNNING clear')
    plan = common + steps[phase] + settling + cleanup + restoration + ['stats', 'load', 'drv', 'memory', 'host']
    if address is None:
        return plan
    selection = ['wiring (local selected target)',
                 'if another target is selected: motion-profile inspect; forget only a restored or unchanged snapshot; useaddr ' + str(address)]
    if address != 1:
        plan = [item.replace(' 1 ', f' {address} ') for item in plan]
        plan = [item[:-2] + f' {address}' if item.endswith(' 1') else item for item in plan]
    return plan[:5] + selection + plan[5:]


def run_phase(console, phase, record, address=None, declare_unconnected=False, comparison=None):
    """Run one phase. address=None keeps node 1 without a selection step."""
    phase_plan(phase, address, comparison)  # Validate even direct callers before version/debug or device I/O.
    if comparison and declare_unconnected:
        raise ValueError('comparison requires the wired fixture')
    record['version'] = console.identify()
    with debug_session(console, record.get('debug_mode'), 5) as diagnostics:
        record['debug'] = diagnostics
        return _run_phase(console, phase, record, address, declare_unconnected, comparison)


TERMINALS = ('x0', 'x1', 'x2', 'x3', 'y0', 'y1')


def unconnected_refusal(wiring):
    """Why declare_unconnected must not run for this selected-drive wiring reply, or None.

    The check reads the immutable board declaration, so an earlier host
    override cannot unlock a false bulk "unconnected" declaration.
    """
    if any(key not in wiring for key in ('board', 'fixture')):
        return 'wiring reply lacks the board declaration; cannot check declare_unconnected'
    if wiring['fixture'] == 'invalid':
        return 'board fixture table is invalid (%s); declare terminals individually' % wiring.get('fixture_error')
    if board_declares_connected(wiring):
        return 'board declares connected terminals on drive %s; declare_unconnected refused' % wiring.get('address')
    return None


def _select(console, address, command, declare_unconnected=False):
    """Select another drive locally. Never forget a snapshot that still needs restoring.

    useaddr resets the host's terminal declarations to the board table (or
    the application default) and makes earlier reads of the new drive stale,
    so its identity and configuration are read again. declare_unconnected
    states, for every terminal of the new drive, that nothing is wired: an
    owner fact, never a drive change or bus traffic. It is refused, before any
    declaration or read, when the board declares a terminal of that drive
    connected or the board table is invalid.
    """
    selected = command('wiring')
    record = dict(before=dict(target=selected['target'], address=selected['address']))
    if selected['address'] == address:
        record['changed'] = False
        if declare_unconnected:
            refusal = unconnected_refusal(selected)
            if refusal:
                raise BenchError(refusal)
            record['wiring'] = [command('wiring', host_args=(terminal, 'unconnected')) for terminal in TERMINALS]
        return record
    profile = command('motion-profile', host_args=('inspect',))
    record['profile'] = profile
    if profile['pending'] or profile['restore_unsettled']:
        raise BenchError('profile snapshot is pending or unsettled; no target change')
    if profile['saved']:
        if not (profile['restored'] or profile['original'][1:] == profile['current'][1:]):
            raise BenchError('another drive has an unrestored profile snapshot; restore it first')
        record['forgotten'] = command('motion-profile', host_args=('forget',))
    record['useaddr'] = command('useaddr', address=address)
    record['changed'] = True
    if declare_unconnected:
        current = command('wiring')
        record['board'] = current.get('board')
        refusal = unconnected_refusal(current)
        if refusal:
            raise BenchError(refusal)
        record['wiring'] = [command('wiring', host_args=(terminal, 'unconnected')) for terminal in TERMINALS]
    record['identity'] = command('read-identity', address=address)
    record['configuration'] = command('read-config', address=address)
    return record


def select_drive(console, address, on_command=None, declare_unconnected=False):
    """Select a drive for writes or moves; refuse while a snapshot still needs restoring."""
    if type(address) is not int or not 1 <= address <= 247:
        raise ValueError('ESS address must be an integer within 1..247')

    def command(name, **kwargs):
        result = console.command(name, timeout_s=5, **kwargs)
        if on_command is not None:
            on_command(name, kwargs, result)
        if not result['ok']:
            raise BenchError(f'{name} refused/failed: {result.get("result", result.get("outcome"))}')
        return result
    return _select(console, address, command, declare_unconnected)


def _run_phase(console, phase, record, address=None, declare_unconnected=False, comparison=None):
    select = address is not None
    address = 1 if address is None else address
    record['events'] = []
    move = None
    move_request_id = None
    stop_attempted = False
    stop_confirmed = False
    standing = None
    settlement_failed = False
    record['event_count'] = 0

    def retain_command(name, kwargs, result):
        event = dict(command=name, arguments=kwargs, result=result)
        console.emit('phase_command', phase=phase, **event)
        record['event_count'] += 1
        record['events'].append(event)
        if len(record['events']) > EVENT_TAIL:
            del record['events'][0]

    def command(name, **kwargs):
        result = console.command(name, timeout_s=5, **kwargs)
        retain_command(name, kwargs, result)
        if not result['ok']:
            raise BenchError(f'{name} refused/failed: {result.get("result", result.get("outcome"))}')
        return result

    def state_blocks(result, require_stopped=True):
        blocks = {b['block']: b for b in result['state_blocks']}
        if blocks[0]['raw_alarm'] or blocks[0]['alarm_flag']:
            raise BenchError('drive reports an alarm; no subsequent move')
        if require_stopped and not drive_reported_stopped(result):
            raise BenchError('drive does not report stopped and zero raw speed')
        return blocks

    def state(require_stopped=True):
        return state_blocks(command('read-state', address=address), require_stopped)

    def stop(policy):
        nonlocal stop_attempted, stop_confirmed, standing, settlement_failed
        stop_attempted = True
        result = console.command('stop', timeout_s=5, stop_policy=policy, address=address)
        record['stop'] = result
        retain_command('stop', dict(stop_policy=policy, address=address), result)
        if not stop_observed(result):
            raise BenchError('stop refused/failed: ' + str(result.get('result', result.get('outcome'))))
        stop_confirmed = True
        standing = None  # A report preceding this stop does not settle this command.
        settlement_failed = False
        return result

    def settled():
        nonlocal standing, settlement_failed
        def sample(result):
            retain_command('read-state', dict(address=address), result)
            state_blocks(result, False)
        try:
            result = observe_stopped(console, address=address, timeout_s=5, on_sample=sample,
                                     stable=comparison is not None)
            standing = state_blocks(result)
            return standing
        except BaseException:
            settlement_failed = True
            raise

    def fixture(action):
        return profile_snapshot(console, action, on_command=retain_command)

    if select:
        record['selection'] = _select(console, address, command, declare_unconnected)
    record['host'] = command('host')
    if record['host']['active'] != dict(baud=115200, format='8N1') or record['host']['blocked']:
        raise BenchError('unexpected host tuple; no automatic reconfiguration')
    record['config'] = command('config')
    record['stats_before'] = command('stats')
    load = command('load')
    if any(load[k] for k in ('workload_us', 'owner_delay_us', 'console_bytes')):
        raise BenchError('functional tests require explicitly unloaded bench')
    record['configuration_before'] = command('read-config', address=address)
    record['state_before'] = state()
    try:
        if phase == 'inspect':
            record['identity'] = command('read-identity', address=address)
            record['profile'] = fixture('read')
        elif phase == 'actions':
            if record['state_before'][0]['released']:
                raise BenchError('action experiment requires initially enabled stationary drive; no action write')
            stop('normal'); state()
            stop('fast'); state()
            command('motor-release', address=address)
            if not state()[0]['released']:
                raise BenchError('release transition was not reported')
            stop('fast')  # Reconcile uncertainty through a separate stopped report.
            command('enable', address=address)
            if state()[0]['released']:
                raise BenchError('enable transition was not reported')
            stop('fast'); state()
        elif phase in MOTION_PHASES:
            import bench_records
            # Reading the fixture refreshes current profile/provenance but keeps
            # the original saved words. It sends no setting write.
            record['profile'] = fixture('read')
            if bench_records.needs_activation(address, record['profile']['current'][0]):
                raise BenchError('direct phases lack drive 4 minimum rpm and activation evidence')
            # A fresh profile cannot qualify RPM or lift a revoked move guard.
            before_move = state()
            # The absolute experiments retain the example's recorded raw
            # fixture window. Raw feedback is not a calibrated command position;
            # finite relative displacement needs no host origin or baseline.
            if phase in ('absolute', 'return') and not 0 <= before_move[2]['raw_position'] <= 250:
                raise BenchError('absolute experiment requires recorded raw feedback fixture window 0..250')
            value = '0' if phase == 'return' else '100' if phase in ('forward', 'absolute') else '250'
            kind = 'move-absolute' if phase in ('return', 'absolute') else 'move-relative'
            if comparison:
                form, sign = comparison
                raw = record['configuration_before'].get('config', {}).get('raw', {})
                profile = record['profile']
                if (raw.get('word_order') != 0 or raw.get('subdivision') != 1000 or raw.get('algorithm') != 3
                        or profile['address'] != address or profile.get('restore_unsettled')
                        or profile.get('write_execution_unknown') or profile['original'] != profile['current']
                        or profile['current'] != [30, 100, 100, 60, 0, 5000]
                        or before_move[0]['released'] or signed_position(before_move) != signed_position(record['state_before'])):
                    raise BenchError('comparison needs the stopped baseline profile, scale and stable position')
                start = signed_position(before_move)
                delta = sign * int(value)
                if abs(start) + abs(delta) > 0x0fffffff:
                    raise BenchError('comparison outside reviewed position range')
                kind = 'move-' + form
                value = str(start + delta if form == 'absolute' else delta)
                pinned = list(profile['current'])
                record['comparison'] = dict(start=start, target=start + delta, command=kind, value=value,
                                            pinned=pinned)
                console.emit('comparison', **record['comparison'])
            stop_attempted = False
            move_request_id = getattr(console, 'next_id', None)
            move = console.begin(kind, move_args=(value, 'steps', 'native', '60', 'configured'), address=address, timeout_s=5)
            record['move_admission'] = dict(accepted=move.accepted, operation_id=move.operation_id)
            if not move.accepted:
                record['move'] = console.wait(move)
                raise BenchError('move refused before transmission')
            if phase.startswith('stop-'):
                activity = None
                for _ in range(32):
                    observed = state(False)
                    if observed[0]['running']:
                        activity = observed
                        break
                    if move.terminal is not None:
                        break
                record['activity_before_stop'] = activity
                if activity is None:
                    raise BenchError('no running report before finite move ended; dynamic stop NOT RUN')
                record['stop_host_started_s'] = time.monotonic()
                stop(phase[5:])
                record['move'] = console.wait(move, release=True)
                if record['move']['ok'] or not record['move']['interrupted_by_stop']:
                    raise BenchError('stop did not retain the interrupted operation')
                if comparison:
                    original = record['move']
                    if (original.get('execution') != 'acknowledged' or original.get('outcome') != 'cancelled'
                            or original.get('uncertain') is not True or original.get('operation_id') != move.operation_id
                            or record['stop'].get('operation_id') in (None, move.operation_id)):
                        raise BenchError('comparison lacks independent stop and cancelled move evidence')
            else:
                record['move'] = console.wait(move, release=True)
                if not record['move']['ok']:
                    raise BenchError('finite move did not obtain new activity/completion reports')
                record['state_after_move'] = settled()
                stop('fast')
            record['state_after'] = settled()
            if comparison:
                final = signed_position(record['state_after'])
                record['comparison'].update(final=final, error=final - (start + delta))
                if phase == 'forward':
                    arrival = signed_position(record['state_after_move'])
                    exact = arrival == final == start + delta
                    record['comparison'].update(arrival=arrival, endpoint_verdict='PASS' if exact else 'FAIL')
                    if not exact:
                        raise BenchError('settled endpoint differs from the requested target')
        elif phase == 'restore':
            stop('fast'); state()
            record['restore'] = restore_profile(console, on_command=retain_command)
            command('probe', address=address)
        else:
            record['profile'] = command('motion-profile', host_args=('inspect',))
            command('probe', address=address)
    except BaseException as phase_error:
        record['phase_error'] = str(phase_error)
        raise
    finally:
        cleanup_error = None
        if move is None and move_request_id is not None:
            move = console.pending.get(move_request_id)
        if phase in MOTION_PHASES and move is not None and (move.accepted or
                (move.terminal is None and not console.synchronized)):
            record['cleanup'] = 'unknown'
            try:
                if not console.synchronized:
                    raise BenchError('framing unavailable; no stop or restoration command sent')
                if not stop_attempted:
                    record['failure_cleanup_stop'] = stop('fast')
                if 'move' not in record and move.terminal is not None:
                    record['move'] = move.terminal
                if not stop_confirmed:
                    raise BenchError('stop outcome unknown; no restoration command sent')
                if settlement_failed:
                    raise BenchError('standstill observation failed; no restoration command sent')
                if standing is None:
                    standing = settled() if comparison else state()
                    record['failure_cleanup_state'] = standing
                record['cleanup'] = 'drive_reported_stopped'
                record['restoration'] = restore_profile(console, on_command=retain_command)
                restored = record['restoration']
                if comparison and (restored['address'] != address or restored['current'] != pinned
                                   or restored.get('restore_unsettled') or restored.get('write_execution_unknown')):
                    raise BenchError('restore does not confirm the pinned drive and profile')
                record['cleanup'] = 'stopped_and_restored'
            except BaseException as error:
                cleanup_error = error
                record['failure_cleanup_error'] = str(error) or 'cleanup interrupted'
                console.emit('phase_cleanup_failure', phase=phase, cleanup=record['cleanup'],
                             error=record['failure_cleanup_error'])
        if console.synchronized:
            for name in ('stats', 'load', 'drv', 'memory', 'host'):
                try:
                    record['ending_' + name] = command(name)
                except BaseException as error:
                    record['ending_error'] = str(error)
                    if 'phase_error' not in record and cleanup_error is None:
                        raise
                    break
        if cleanup_error is not None and 'phase_error' not in record:
            raise cleanup_error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', default='COM13')
    parser.add_argument('--debug', choices=('off', 'raw', 'decoded'), default=None)
    parser.add_argument('--phase', required=True, choices=PHASES)
    parser.add_argument('--address', type=int, default=1, help='ESS drive 1..247; another drive is selected with useaddr')
    parser.add_argument('--declare-unconnected', action='store_true',
                        help='state that no terminal of the selected drive is wired; declared after useaddr; '
                             'refused when the board table declares a terminal of that drive connected or is invalid')
    parser.add_argument('--out', required=True, type=Path, help='new evidence filename prefix; existing files are never overwritten')
    parser.add_argument('--comparison', choices=('relative-positive', 'relative-negative',
                                                'absolute-positive', 'absolute-negative'),
                        help='drive 1 only: forward endpoint or stop in flight from a fresh native position')
    parser.add_argument('--firmware', type=Path, help='record image digest')
    parser.add_argument('--plan-only', action='store_true')
    args = parser.parse_args()
    comparison = None
    if args.comparison:
        if args.declare_unconnected:
            parser.error('comparison requires the wired fixture')
        form, direction = args.comparison.split('-')
        comparison = (form, 1 if direction == 'positive' else -1)
    plan = phase_plan(args.phase, args.address, comparison)
    if args.debug is not None:
        plan[1:1] = ['debug', 'debug ' + args.debug]
        plan.extend(['debug', 'restore previous debug mode if changed and console synchronized'])
    record = dict(phase=args.phase, address=args.address, debug_mode=args.debug, plan=plan, physical_shaft_observation='unmeasured',
                  electrical_timing='unmeasured', automatic_write_replay=False, hours_soak='NOT RUN')
    print(json.dumps(record, indent=2), flush=True)
    if args.plan_only:
        return
    if comparison:
        if args.firmware is None:
            parser.error('live comparison requires --firmware for the deployment record')
        import bench_records
        bench_records.check_board(args.port)

    def run(console, summary):
        if comparison:
            summary['comparison_identities'] = check_fixture_identities(console, 5, summary['before']['identity'])
            gate = summary['comparison_gate'] = bench_records.before_flash_check(console)
            outputs = (gate['bench'] or {}).get('outputs', {})
            if (gate['verdict'] != 'PASS' or len(outputs) != 4 or any(o['active'] for o in outputs.values())
                    or any(row['io'] != [0, 1, 2, 3, 0, 0, 0, 0, 0] for row in gate['rows'])):
                raise BenchError('fixture not ready for comparison')
        # Shared session owns debug selection, connection and artifacts. The
        # same reusable phase receives no second debug-mode selection.
        details = dict(phase=args.phase, plan=plan)
        summary['motion'] = details
        run_phase(console, args.phase, details, args.address, args.declare_unconnected, comparison)
        summary['workload_verified'] = True
    run_recorded(port=args.port, out=args.out, scenario='motion-' + args.phase,
                 inputs=dict(phase=args.phase, address=args.address, debug=args.debug, plan=plan), run=run,
                 address=args.address, debug=args.debug, firmware=args.firmware)


if __name__ == '__main__':
    main()
