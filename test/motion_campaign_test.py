"""Bounded functional campaign orchestration; wire validation has separate tests."""
from collections import deque
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_motion as campaign
import bench_repeat as repeat


class FakeConsole:
    def __init__(self, *, states=(), move_ok=True, accepted=True,
                 interrupted=True, stop_ok=True, wait_error=None, synchronized=True,
                 raw_position=0, speeds=()):
        self.calls = []
        self.states = deque(states)
        self.raw_position = raw_position
        self.speeds = deque(speeds)
        self.move_ok = move_ok
        self.accepted = accepted
        self.interrupted = interrupted
        self.stop_ok = stop_ok
        self.wait_error = wait_error
        self.synchronized = synchronized
        self.released = False
        self.stop_sent = False
        self.handle = None
        self.debug_mode = "off"
        self.events = []

    def emit(self, event, **fields):
        self.events.append((event, fields))

    def identify(self):
        self.calls.append(("version", {}))
        return dict(ok=True)

    def clock(self):
        return campaign.time.monotonic()

    def sleep(self, duration):
        campaign.time.sleep(duration)

    def command(self, name, **kwargs):
        self.calls.append((name, kwargs))
        if name == "debug":
            args=kwargs.get("host_args",())
            if args: self.debug_mode=args[0]
            return dict(ok=True, mode=self.debug_mode)
        if name == "host":
            return dict(ok=True, active=dict(baud=115200, format="8N1"), blocked=False)
        if name == "load":
            return dict(ok=True, workload_us=0, owner_delay_us=0, console_bytes=0)
        if name == "motion-profile":
            return dict(ok=True, pending=False, session_ok=True, error="none",
                        restored=True, original=[30, 100, 100, 60, 0, 0],
                        current=[30, 100, 100, 60, 0, 0])
        if name == "read-state":
            running = self.states.popleft() if self.states else False
            speed = self.speeds.popleft() if self.speeds else (60 if running else 0)
            return dict(ok=True, state_blocks=[dict(block=0, raw_alarm=0, alarm_flag=False,
                        running=running, released=self.released), dict(block=2, raw_position=self.raw_position,
                        position_words=[self.raw_position >> 16, self.raw_position & 0xffff],
                        raw_speed=speed, position_source=0, position_source_resolution=10,
                        position_signed_resolution=7, position_scale_resolution=5)])
        if name == "stop":
            self.stop_sent = True
            return dict(ok=self.stop_ok, outcome="observed" if self.stop_ok else "unknown",
                        execution="acknowledged" if self.stop_ok else "unknown")
        if name == "motor-release":
            self.released = True
        if name == "enable":
            self.released = False
        return dict(ok=True)

    def begin(self, name, **kwargs):
        self.calls.append((name, kwargs))
        self.handle = SimpleNamespace(accepted=self.accepted, operation_id=1, terminal=None)
        return self.handle

    def wait(self, handle, **kwargs):
        self.calls.append(("wait", kwargs))
        if self.wait_error is not None:
            raise self.wait_error
        handle.terminal = dict(ok=self.move_ok, interrupted_by_stop=self.stop_sent and self.interrupted,
                               execution=3, outcome="observed" if self.move_ok else "uncertain")
        return handle.terminal

    def commands(self, name):
        return [kwargs for command, kwargs in self.calls if command == name]


class ComparisonConsole(FakeConsole):
    def command(self, name, **kwargs):
        reply = super().command(name, **kwargs)
        if name == 'read-config':
            reply['config'] = dict(raw=dict(word_order=0, subdivision=1000, algorithm=3))
        if name == 'motion-profile':
            reply['address'] = 1
            reply['current'][5] = reply['original'][5] = 5000
        if name == 'stop':
            reply['operation_id'] = 2
        return reply

    def wait(self, handle, **kwargs):
        reply = super().wait(handle, **kwargs)
        if reply['interrupted_by_stop']:
            reply.update(operation_id=handle.operation_id, execution='acknowledged', outcome='cancelled', uncertain=True)
        return reply


class FunctionalCampaignTest(unittest.TestCase):
    def test_comparison_rejects_unknown_neighbor(self):
        console = FakeConsole()
        def identity(name, address, **kwargs):
            self.assertEqual(name, 'read-identity')
            return dict(ok=True, identity=dict(raw_active_node=address, raw_version=41,
                                               raw_model=0x4eea if address != 4 else 0))
        with patch.object(console, 'command', side_effect=identity), self.assertRaises(campaign.BenchError):
            campaign.check_fixture_identities(console, 5)

    def test_comparison_keeps_unknown_execution_separate_from_stopped(self):
        class Lost(ComparisonConsole):
            def wait(self, handle, **kwargs):
                return dict(super().wait(handle, **kwargs), execution='unknown')
        console = Lost(states=(False, False, True), move_ok=False)
        record = {}
        with patch.object(console, 'sleep'), self.assertRaisesRegex(campaign.BenchError, 'independent stop'):
            campaign.run_phase(console, 'stop-normal', record, comparison=('relative', 1))
        self.assertEqual(len(console.commands('stop')), 1)
        self.assertEqual(record['stop']['outcome'], 'observed')
        self.assertEqual(record['move']['execution'], 'unknown')
        self.assertEqual(record['cleanup'], 'stopped_and_restored')

    def test_fast_negative_speed_rebounds_after_first_zero(self):
        console = FakeConsole(speeds=(0, 65526, 0, 0), raw_position=176489)
        samples = []
        with patch.object(console, 'sleep'):
            campaign.observe_stopped(console, address=1, timeout_s=5, stable=True,
                                     on_sample=samples.append)
        self.assertEqual(len(samples), 4)
        for args in (dict(speeds=[0, 65526] * 5), dict(states=[True] * 10)):
            stuck = FakeConsole(**args)
            with patch.object(stuck, 'sleep'), self.assertRaises(campaign.BenchError):
                campaign.observe_stopped(stuck, address=1, timeout_s=5, stable=True)
            self.assertEqual(len(stuck.commands('read-state')), 10)
            self.assertFalse(stuck.commands('stop'))

    def test_comparison_signed_baseline_and_restoration(self):
        for form in ('relative', 'absolute'):
            for sign in (-1, 1):
                for phase in ('stop-normal', 'stop-fast'):
                    console = ComparisonConsole(states=(False, False, True), raw_position=0xffffff9c, move_ok=False)
                    record = {}
                    campaign.run_phase(console, phase, record, comparison=(form, sign))
                    target = sign * 250 - (100 if form == 'absolute' else 0)
                    self.assertEqual(console.commands('move-' + form)[0]['move_args'][0], str(target))
                    self.assertEqual(record['comparison']['start'], -100)
                    self.assertEqual(record['cleanup'], 'stopped_and_restored')
                    self.assertEqual(len(console.commands('motion-profile')), 2)
                    self.assertGreaterEqual(len(console.commands('read-state')), 5)

    def test_abort_needs_stable_feedback_before_restore(self):
        for speeds, restored in (([0, 65526, 0, 0], True), ([0, 65526] * 5, False)):
            console = ComparisonConsole(move_ok=False, speeds=[0, 0] + speeds)
            record = {}
            with patch.object(console, 'sleep'), self.assertRaisesRegex(campaign.BenchError, 'finite move'):
                campaign.run_phase(console, 'forward', record, comparison=('relative', 1))
            self.assertEqual(len(console.commands('stop')), 1)
            self.assertEqual(len(console.commands('read-state')), 2 + len(speeds))
            self.assertEqual(len(console.commands('motion-profile')), 2 if restored else 1)
            self.assertEqual(record['cleanup'], 'stopped_and_restored' if restored else 'unknown')

    def test_unsettled_profile_cannot_start_a_comparison(self):
        class Unsettled(ComparisonConsole):
            def command(self, name, **kwargs):
                reply = super().command(name, **kwargs)
                if name == 'motion-profile':
                    reply['write_execution_unknown'] = True
                return reply
        console = Unsettled()
        with self.assertRaisesRegex(campaign.BenchError, 'baseline profile'):
            campaign.run_phase(console, 'forward', {}, comparison=('relative', 1))
        self.assertIsNone(console.handle)

    def test_comparison_restore_is_checked_against_pinned_words(self):
        class Replaced(ComparisonConsole):
            def command(self, name, **kwargs):
                reply = super().command(name, **kwargs)
                if name == 'motion-profile' and kwargs['host_args'] == ('restore',):
                    reply['original'][5] = reply['current'][5] = 250
                return reply

        console = Replaced(states=(False, False, True), move_ok=False)
        record = {}
        with patch.object(console, 'sleep'), self.assertRaisesRegex(campaign.BenchError, 'pinned'):
            campaign.run_phase(console, 'stop-fast', record, comparison=('relative', 1))
        self.assertEqual(len(console.commands('motion-profile')), 2)
        self.assertEqual(record['cleanup'], 'drive_reported_stopped')

    def test_arrival_and_exact_endpoint_are_independent(self):
        class Short(ComparisonConsole):
            def wait(self, *args, **kwargs):
                self.raw_position = 99
                return super().wait(*args, **kwargs)
        console = Short()
        record = {}
        with patch.object(console, 'sleep'), self.assertRaisesRegex(campaign.BenchError, 'endpoint'):
            campaign.run_phase(console, 'forward', record, comparison=('absolute', 1))
        self.assertTrue(record['move']['ok'])
        self.assertEqual(record['comparison']['error'], -1)
        self.assertEqual(record['comparison']['endpoint_verdict'], 'FAIL')
        self.assertEqual(record['cleanup'], 'stopped_and_restored')

    def test_comparison_rejects_unqualified_basis_and_unplanned_motion(self):
        for comparison in (('absolute', 0), ('relative', 2), ('unknown', 1)):
            with self.assertRaises(ValueError):
                campaign.phase_plan('stop-fast', 1, comparison)
        console = FakeConsole()
        with self.assertRaises(campaign.BenchError):
            campaign.run_phase(console, 'forward', {}, comparison=('absolute', 1))
        self.assertIsNone(console.handle)

    def test_unknown_phase_fails_before_any_io(self):
        console = FakeConsole()
        with self.assertRaisesRegex(ValueError, 'unknown finite experiment'):
            campaign.run_phase(console, 'typo', {})
        self.assertEqual(console.calls, [])

    def test_actions_refuse_initially_released_drive_without_state_changes(self):
        console = FakeConsole()
        console.released = True
        with self.assertRaisesRegex(campaign.BenchError, 'initially enabled stationary'):
            campaign.run_phase(console, 'actions', {})
        self.assertTrue(console.released)
        for command in ('stop', 'enable', 'motor-release'):
            self.assertEqual(console.commands(command), [])

    def test_modifying_phases_restore_in_same_connection_after_stop(self):
        for phase in campaign.MOTION_PHASES:
            with self.subTest(phase=phase):
                console = FakeConsole(states=(False, False, True) if phase.startswith('stop-') else (),
                                      move_ok=not phase.startswith('stop-'))
                record = {}
                campaign.run_phase(console, phase, record)
                self.assertEqual([args['host_args'] for args in console.commands('motion-profile')],
                                 [('read',), ('restore',)])
                self.assertEqual(record['cleanup'], 'stopped_and_restored')
                restored_at = next(i for i, (name, args) in enumerate(console.calls)
                                   if name == 'motion-profile' and args['host_args'] == ('restore',))
                self.assertTrue(any(name == 'stop' for name, _ in console.calls[:restored_at]))
                self.assertTrue(record['restoration']['restored'])

    def test_motion_phases_cannot_qualify_position_speed_from_the_word(self):
        class Profile(FakeConsole):
            word = 30
            def command(self, name, **kwargs):
                result = super().command(name, **kwargs)
                if name == 'motion-profile':
                    result['current'] = result['original'] = [self.word] + result['current'][1:]
                return result
        for phase in campaign.MOTION_PHASES:
            for word in (30, 0):
                with self.subTest(phase=phase, word=word):
                    console = Profile(states=(False, False, True) if phase.startswith('stop-') else (),
                                      move_ok=not phase.startswith('stop-'))
                    console.word = word
                    record = {}
                    campaign.run_phase(console, phase, record)
                    self.assertFalse(console.commands('motion-profile-start-speed-relation'))
                    names = [name for name, _ in console.calls]
                    self.assertLess(names.index('motion-profile'), next(i for i, name in enumerate(names) if name.startswith('move-')))
                    self.assertNotIn('start_speed_relation', record)
                    plan = campaign.phase_plan(phase)
                    self.assertNotIn('start-speed relation', str(plan))
        # A previous change can revoke readiness. Never retry a refused move
        # or install a guessed relation to make it work.
        console = Profile(accepted=False, move_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'move refused before transmission'):
            campaign.run_phase(console, 'forward', record)
        self.assertEqual([name for name, _ in console.calls if name.startswith('move')], ['move-relative'])
        self.assertFalse(console.commands('motion-profile-start-speed-relation'))
        self.assertEqual(console.commands('stop'), [])

    def test_uncertain_move_stays_failed_after_successful_restoration(self):
        console = FakeConsole(move_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'finite move did not'):
            campaign.run_phase(console, 'forward', record)
        self.assertEqual(record['cleanup'], 'stopped_and_restored')
        self.assertFalse(record['move']['ok'])
        self.assertEqual(len(console.commands('move-relative')), 1)

    def test_unknown_stop_never_restores_or_replays(self):
        console = FakeConsole(stop_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'stop refused/failed'):
            campaign.run_phase(console, 'forward', record)
        self.assertEqual([args['host_args'] for args in console.commands('motion-profile')], [('read',)])
        self.assertEqual(record['cleanup'], 'unknown')
        self.assertEqual(len(console.commands('stop')), 1)

    def test_lost_admission_retains_unknown_without_commands_after_framing_failure(self):
        class LostAdmission(FakeConsole):
            next_id = 42
            def begin(self, name, **kwargs):
                handle = super().begin(name, **kwargs)
                handle.accepted = False
                self.pending = {42: handle}
                self.synchronized = False
                raise campaign.BenchError('admission line lost')
        console = LostAdmission()
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'admission line lost'):
            campaign.run_phase(console, 'forward', record)
        self.assertEqual(record['cleanup'], 'unknown')
        self.assertEqual([args['host_args'] for args in console.commands('motion-profile')], [('read',)])
        self.assertEqual(console.commands('stop'), [])
        self.assertNotIn('ending_stats', record)

    def test_snapshot_pending_inspection_budget_cannot_replay_restore(self):
        class Pending(FakeConsole):
            def command(self, name, **kwargs):
                result = super().command(name, **kwargs)
                if name == 'motion-profile':
                    result['pending'] = True
                return result
        console = Pending()
        with patch.object(campaign.time, 'sleep'):
            with self.assertRaisesRegex(campaign.BenchError, 'observation bound exhausted'):
                campaign.restore_profile(console)
        self.assertEqual([args['host_args'] for args in console.commands('motion-profile')],
                         [('restore',)] + [('inspect',)] * 100)

    def test_snapshot_invalid_action_or_deadline_does_no_io(self):
        for action, timeout in [('forget', 5), ('restore', 0), ('read', float('nan')), ('read', 61)]:
            console = FakeConsole()
            with self.assertRaises(ValueError):
                campaign.profile_snapshot(console, action, timeout)
            self.assertEqual(console.calls, [])

    def test_uncertain_restore_is_failed_and_attempted_once(self):
        class UnknownRestore(FakeConsole):
            def command(self, name, **kwargs):
                result = super().command(name, **kwargs)
                if name == 'motion-profile' and kwargs.get('host_args') == ('restore',):
                    result.update(session_ok=False, restored=False, error='transaction',
                                  restore_unsettled=True)
                return result
        console = UnknownRestore()
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'restoration failed: transaction'):
            campaign.run_phase(console, 'forward', record)
        self.assertEqual([args['host_args'] for args in console.commands('motion-profile')],
                         [('read',), ('restore',)])
        self.assertEqual(record['cleanup'], 'drive_reported_stopped')
        self.assertIn('transaction', record['failure_cleanup_error'])
        self.assertEqual(len(console.commands('move-relative')), 1)

    def test_restore_mismatch_is_not_cleanup_success(self):
        class Mismatch(FakeConsole):
            def command(self, name, **kwargs):
                result = super().command(name, **kwargs)
                if name == 'motion-profile' and kwargs.get('host_args') == ('restore',):
                    result['current'] = [30, 100, 100, 60, 0, 250]
                return result
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'exact motion profile restoration'):
            campaign.run_phase(Mismatch(), 'forward', record)
        self.assertNotEqual(record['cleanup'], 'stopped_and_restored')

    def test_polled_events_stream_incrementally_with_bounded_tail(self):
        console = FakeConsole(move_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'dynamic stop NOT RUN'):
            campaign.run_phase(console, 'stop-normal', record)
        streamed = [fields for event, fields in console.events if event == 'phase_command']
        self.assertGreater(len(streamed), campaign.EVENT_TAIL)
        self.assertEqual(record['event_count'], len(streamed))
        self.assertEqual(len(record['events']), campaign.EVENT_TAIL)
        self.assertEqual(record['events'], [{k: v for k, v in event.items() if k != 'phase'}
                                          for event in streamed[-campaign.EVENT_TAIL:]])

    def test_selected_debug_observes_regular_phase_and_restores_mode(self):
        console=FakeConsole(); console.debug_mode="raw"
        record=dict(debug_mode="decoded")
        campaign.run_phase(console,"inspect",record)
        self.assertEqual(console.debug_mode,"raw")
        self.assertEqual([v["host_args"] for v in console.commands("debug")],[(),("decoded",),(),("raw",)])
        self.assertEqual(record["debug"]["cleanup"],"restored")
        self.assertEqual(len(console.commands("read-identity")),1)
        self.assertFalse(console.commands("stop"))
        ordinary=FakeConsole(); campaign.run_phase(ordinary,"inspect",{})
        self.assertFalse(ordinary.commands("debug"))
        self.assertEqual([name for name,_ in console.calls if name!="debug"],[name for name,_ in ordinary.calls])

    def test_debug_cleanup_failure_preserves_failed_motion(self):
        console=FakeConsole(move_ok=False)
        original=console.command
        def command(name,**kwargs):
            if name=="debug" and console.handle is not None:
                raise campaign.BenchError("display query failed")
            return original(name,**kwargs)
        console.command=command
        record=dict(debug_mode="decoded")
        with self.assertRaises(campaign.BenchError) as raised:
            campaign.run_phase(console,"forward",record)
        self.assertNotIn("display query",str(raised.exception))
        self.assertEqual(record["debug"]["cleanup"],"failed")
        self.assertEqual(record["debug"]["cleanup_error"],"display query failed")
        self.assertEqual(len(console.commands("move-relative")),1)

    def test_absolute_experiments_require_recorded_raw_fixture_window_before_motion_write(self):
        for phase in ("absolute", "return"):
            for position in (-1, 251, 298, 0xffffffff):
                with self.subTest(phase=phase, position=position):
                    console = FakeConsole(raw_position=position)
                    record = {}
                    with self.assertRaisesRegex(campaign.BenchError, "recorded raw feedback fixture window"):
                        campaign.run_phase(console, phase, record)
                    self.assertEqual(console.commands("move-relative"), [])
                    self.assertEqual(console.commands("move-absolute"), [])
                    self.assertEqual(console.commands("stop"), [])
                    self.assertNotIn("move_admission", record)
                    self.assertIn("recorded raw feedback fixture window", record["phase_error"])

    def test_positive_native_displacement_does_not_require_zero_origin(self):
        for position in (0, 99, 250, 298, 0xffffffff):
            with self.subTest(position=position):
                console = FakeConsole(raw_position=position)
                record = {}
                campaign.run_phase(console, "forward", record)
                self.assertEqual(len(console.commands("move-relative")), 1)
                self.assertEqual(record["state_before"][2]["raw_position"], position)

    def test_relative_dynamic_stops_need_no_raw_feedback_origin(self):
        for phase in ("stop-normal", "stop-fast"):
            for position in (298, 0xffffffff):
                with self.subTest(phase=phase, position=position):
                    console = FakeConsole(raw_position=position, states=(False, False, True), move_ok=False)
                    record = {}
                    campaign.run_phase(console, phase, record)
                    self.assertEqual(console.commands("move-relative")[0]["move_args"],
                                     ("250", "steps", "native", "60", "configured"))
                    self.assertEqual(len(console.commands("move-relative")), 1)
                    self.assertEqual([c["stop_policy"] for c in console.commands("stop")], [phase[5:]])
                    self.assertTrue(record["move"]["interrupted_by_stop"])
                    self.assertEqual(record["state_before"][2]["position_source"], 0)

    def test_delayed_zero_speed_is_read_only_and_all_reports_are_retained(self):
        console = FakeConsole(raw_position=99, speeds=(0, 0, 23, 10, 0, 0))
        record = {}
        with patch.object(campaign.time, "sleep") as sleep:
            campaign.run_phase(console, "forward", record)
        self.assertEqual(sleep.call_args_list, [unittest.mock.call(.05)] * 2)
        speeds = [event["result"]["state_blocks"][1]["raw_speed"] for event in record["events"]
                  if event["command"] == "read-state"]
        self.assertEqual(speeds, [0, 0, 23, 10, 0, 0])
        self.assertEqual(record["state_after_move"][2]["raw_position"], 99)
        self.assertEqual(record["state_after_move"][2]["raw_speed"], 0)
        self.assertEqual(record["move"]["execution"], 3)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(len(console.commands("stop")), 1)

    def test_never_zero_speed_fails_at_bound_and_sends_only_one_cleanup_stop(self):
        console = FakeConsole(raw_position=99, speeds=[0, 0] + [23] * 10 + [0])
        record = {}
        with patch.object(campaign.time, "sleep"):
            with self.assertRaisesRegex(campaign.BenchError, "zero-speed/non-running observation bound exhausted"):
                campaign.run_phase(console, "forward", record)
        self.assertEqual(len(console.commands("read-state")), 13)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual([c["stop_policy"] for c in console.commands("stop")], ["fast"])
        self.assertIn("failure_cleanup_state", record)
        self.assertNotIn("state_after_move", record)
        self.assertTrue(record["move"]["ok"])  # ARRIVED remains distinct from zero speed.
        self.assertIn("zero-speed/non-running observation bound exhausted", record["phase_error"])

    def test_nonzero_speed_after_dynamic_stop_never_repeats_the_stop(self):
        console = FakeConsole(states=(False, False, True), speeds=[0, 0, 60] + [23] * 10,
                              move_ok=False)
        record = {}
        with patch.object(campaign.time, "sleep"):
            with self.assertRaisesRegex(campaign.BenchError, "zero-speed/non-running observation bound exhausted"):
                campaign.run_phase(console, "stop-normal", record)
        self.assertEqual(len(console.commands("read-state")), 13)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual([c["stop_policy"] for c in console.commands("stop")], ["normal"])
        self.assertNotIn("failure_cleanup_stop", record)
        self.assertTrue(record["move"]["interrupted_by_stop"])

    def test_forward_is_one_finite_move_then_one_stop(self):
        console = FakeConsole()
        record = {}
        campaign.run_phase(console, "forward", record)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(console.commands("move-relative")[0]["move_args"],
                         ("100", "steps", "native", "60", "configured"))
        self.assertEqual([c["stop_policy"] for c in console.commands("stop")], ["fast"])
        self.assertEqual(record["move"]["execution"], 3)  # Never promote UNKNOWN to acknowledged.
        self.assertNotIn("failure_cleanup_stop", record)

    def test_nonzero_absolute_uses_regular_operation_once(self):
        console = FakeConsole()
        record = {}
        campaign.run_phase(console, "absolute", record)
        self.assertEqual(console.commands("move-absolute")[0]["move_args"],
                         ("100", "steps", "native", "60", "configured"))
        self.assertEqual(len(console.commands("move-absolute")), 1)
        self.assertEqual(len(console.commands("stop")), 1)

    def test_dynamic_stop_requires_running_before_stop(self):
        for phase in ("stop-normal", "stop-fast"):
            with self.subTest(phase=phase):
                console = FakeConsole(states=[False, False, True], move_ok=False)
                record = {}
                campaign.run_phase(console, phase, record)
                self.assertTrue(record["activity_before_stop"][0]["running"])
                self.assertTrue(record["move"]["interrupted_by_stop"])
                self.assertEqual([c["stop_policy"] for c in console.commands("stop")], [phase[5:]])
                self.assertEqual(console.commands("move-relative")[0]["move_args"][0], "250")

    def test_missed_running_is_failed_test_with_one_cleanup_stop(self):
        console = FakeConsole(move_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "dynamic stop NOT RUN"):
            campaign.run_phase(console, "stop-normal", record)
        self.assertIsNone(record["activity_before_stop"])
        self.assertEqual(len(console.commands("read-state")), 35)  # Admission + 32 polls + cleanup.
        self.assertEqual([c["stop_policy"] for c in console.commands("stop")], ["fast"])
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertIn("failure_cleanup_state", record)

    def test_failed_stop_is_never_repeated(self):
        console = FakeConsole(states=[False, False, True], stop_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "stop refused/failed"):
            campaign.run_phase(console, "stop-normal", record)
        self.assertEqual([c["stop_policy"] for c in console.commands("stop")], ["normal"])
        self.assertNotIn("failure_cleanup_stop", record)
        self.assertFalse(next(e for e in record["events"] if e["command"] == "stop")["result"]["ok"])

    def test_uncertain_move_failure_retained_and_never_replayed(self):
        console = FakeConsole(move_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "finite move did not"):
            campaign.run_phase(console, "forward", record)
        self.assertFalse(record["move"]["ok"])
        self.assertEqual(record["move"]["execution"], 3)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(len(console.commands("stop")), 1)

    def test_rejected_move_does_not_need_cleanup_write(self):
        console = FakeConsole(accepted=False, move_ok=False)
        with self.assertRaisesRegex(campaign.BenchError, "refused before transmission"):
            campaign.run_phase(console, "forward", {})
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(console.commands("stop"), [])

    def test_unsynchronized_frame_failure_sends_no_cleanup_or_diagnostics(self):
        console = FakeConsole(wait_error=campaign.BenchError("malformed terminal frame"), synchronized=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "malformed terminal frame"):
            campaign.run_phase(console, "forward", record)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(console.commands("stop"), [])
        self.assertNotIn("ending_stats", record)

    def test_synchronized_interrupt_gets_one_cleanup_stop_without_replaying_move(self):
        console = FakeConsole(wait_error=KeyboardInterrupt())
        record = {}
        with self.assertRaises(KeyboardInterrupt):
            campaign.run_phase(console, "forward", record)
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(len(console.commands("stop")), 1)
        self.assertIn("failure_cleanup_state", record)

    def test_failed_cleanup_is_retained_without_retry(self):
        console = FakeConsole(move_ok=False, stop_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "finite move did not"):
            campaign.run_phase(console, "forward", record)
        self.assertIn("stop refused/failed", record["failure_cleanup_error"])
        self.assertEqual(len(console.commands("stop")), 1)

    def test_naturally_completed_move_does_not_count_as_interrupted_stop(self):
        console = FakeConsole(states=[False, False, True], move_ok=True, interrupted=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "did not retain the interrupted operation"):
            campaign.run_phase(console, "stop-normal", record)
        self.assertEqual(len(console.commands("stop")), 1)
        self.assertFalse(record["move"]["interrupted_by_stop"])

    def test_ending_diagnostic_failure_cannot_report_success(self):
        class BrokenDiagnostics(FakeConsole):
            def command(self, name, **kwargs):
                if name == "memory":
                    raise campaign.BenchError("memory diagnostics missing")
                return super().command(name, **kwargs)
        console = BrokenDiagnostics()
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, "memory diagnostics missing"):
            campaign.run_phase(console, "forward", record)
        self.assertIn("memory diagnostics missing", record["ending_error"])
        self.assertTrue(record["move"]["ok"])
        self.assertEqual(len(console.commands("move-relative")), 1)
        self.assertEqual(len(console.commands("stop")), 1)

    def test_original_failure_survives_secondary_diagnostic_error_in_record(self):
        class BrokenDiagnostics(FakeConsole):
            def command(self, name, **kwargs):
                if name == "memory":
                    raise campaign.BenchError("memory diagnostics missing")
                return super().command(name, **kwargs)
        record = {}
        with self.assertRaises(campaign.BenchError):
            campaign.run_phase(BrokenDiagnostics(move_ok=False), "forward", record)
        self.assertIn("finite move did not", record["phase_error"])
        self.assertIn("memory diagnostics missing", record["ending_error"])


class RepeatConsole(FakeConsole):
    def __init__(self, *, fail_move=False, lose_framing=False, **kwargs):
        super().__init__(**kwargs)
        self.now = 0
        self.fail_move = fail_move
        self.lose_framing = lose_framing
        self.moves = 0
        self.sleeps = []

    def clock(self):
        return self.now

    def sleep(self, duration):
        self.sleeps.append(duration)
        self.now += duration

    def command(self, name, **kwargs):
        if name != 'move-relative':
            return super().command(name, **kwargs)
        self.calls.append((name, kwargs))
        self.moves += 1
        if self.lose_framing:
            self.synchronized = False
            raise campaign.BenchError('original admission lost')
        if self.fail_move:
            raise campaign.BenchError('original move uncertain')
        offset, count = ((0, 5), (0, 0), (0, 0), (2, 1), (3, 2), (0, 5))[self.moves - 1]
        return dict(ok=True, completion='observed', uncertain=False, started_us=100,
                    trigger_evidence=dict(delivered_us=600, latest_us=550),
                    setup_offset=offset, setup_count=count, operation_id=self.moves)


class RepeatCampaignTest(unittest.TestCase):
    def test_nonatomic_arrival_speed_requires_bounded_read_wait_before_next_move(self):
        # Reproduce the observed transition: ARRIVED/non-running with speed4,
        # then a later zero-speed sample. No extra motion/stop is sent to settle it.
        console = RepeatConsole(speeds=(0, 0, 4, 0, 0, 0, 0, 0))
        record = {}
        repeat.campaign(console, record, 1)
        self.assertEqual(console.moves, 6)
        calls = [name for name, _ in console.calls]
        move_indexes = [i for i, name in enumerate(calls) if name == 'move-relative']
        self.assertEqual(calls[move_indexes[1] + 1:move_indexes[2]], ['read-state', 'read-state'])
        self.assertEqual(console.sleeps, [.05])
        self.assertEqual(len(console.commands('stop')), 1)
        self.assertEqual([x['host_args'] for x in console.commands('motion-profile')], [('read',), ('restore',)])
        self.assertEqual(record['cleanup'], 'stopped_and_restored')
        self.assertEqual(len(console.commands('probe')), 10)
        self.assertTrue(record['workload_verified'])

    def test_standstill_budget_exhaustion_never_replays_motion(self):
        console = RepeatConsole(speeds=(0,) + (4,) * 10)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'observation bound exhausted'):
            repeat.campaign(console, record, 1)
        self.assertEqual(console.moves, 1)
        self.assertEqual(len(console.commands('read-state')), 12)  # Initial + ten bounded reads + cleanup.
        self.assertEqual(console.sleeps, [.05] * 9)
        self.assertEqual(len(console.commands('stop')), 1)
        self.assertEqual(record['cleanup'], 'stopped_and_restored')
        self.assertEqual(console.commands('probe'), [])
        self.assertIn('observation bound exhausted', record['failure'])

    def test_uncertain_motion_gets_one_cleanup_and_remains_failed(self):
        console = RepeatConsole(fail_move=True)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'original move uncertain'):
            repeat.campaign(console, record, 1)
        self.assertEqual(console.moves, 1)
        self.assertEqual(len(console.commands('stop')), 1)
        self.assertEqual(record['cleanup'], 'stopped_and_restored')
        self.assertNotIn('workload_verified', record)
        self.assertEqual(record['failure'], 'original move uncertain')

    def test_failed_cleanup_preserves_primary_failure_and_never_retries_stop(self):
        console = RepeatConsole(fail_move=True, stop_ok=False)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'stop refused/failed'):
            repeat.campaign(console, record, 1)
        self.assertEqual(record['failure'], 'original move uncertain')
        self.assertEqual(record['cleanup'], 'unknown')
        self.assertEqual(console.moves, 1)
        self.assertEqual(len(console.commands('stop')), 1)
        self.assertEqual([x['host_args'] for x in console.commands('motion-profile')], [('read',)])

    def test_lost_framing_retains_primary_error_and_sends_no_cleanup_writes(self):
        console = RepeatConsole(lose_framing=True)
        record = {}
        with self.assertRaisesRegex(campaign.BenchError, 'framing unavailable'):
            repeat.campaign(console, record, 1)
        self.assertEqual(record['failure'], 'original admission lost')
        self.assertEqual(record['cleanup'], 'unknown')
        self.assertEqual(console.moves, 1)
        self.assertEqual(console.commands('stop'), [])
        self.assertEqual([x['host_args'] for x in console.commands('motion-profile')], [('read',)])



class SelectingConsole(FakeConsole):
    """Selected target and profile snapshot for the explicit drive selection."""
    def __init__(self, *, selected=1, saved=True, restored=True, changed=False, boards=None, fixture="absent", **kwargs):
        super().__init__(**kwargs)
        self.selected = selected
        self.boards = boards or {}  # Board declaration per address; absent addresses are unlisted.
        self.fixture = fixture
        self.profile = dict(ok=True, pending=False, restore_unsettled=False, saved=saved, restored=restored,
                            session_ok=True, error="none", original=[30, 100, 100, 60, 0, 0],
                            current=[30, 300, 100, 60, 0, 0] if changed else [30, 100, 100, 60, 0, 0])

    def command(self, name, **kwargs):
        if name == "wiring":
            self.calls.append((name, kwargs))
            item = dict(ok=True, target=self.selected, address=self.selected,
                        board=self.boards.get(self.selected), fixture=self.fixture)
            if self.fixture == "invalid":
                item["fixture_error"] = "duplicate_address"
            return item
        if name == "useaddr":
            self.calls.append((name, kwargs))
            self.selected = kwargs["address"]
            return dict(ok=True, result="done", address=self.selected, operation_id=0)
        if name == "motion-profile" and kwargs.get("host_args") in (("inspect",), ("forget",)):
            self.calls.append((name, kwargs))
            if kwargs["host_args"] == ("forget",):
                self.profile.update(saved=False, restored=False)
            return dict(self.profile)
        return super().command(name, **kwargs)


class DriveSelectionTest(unittest.TestCase):
    def test_default_address_keeps_node_one_without_selection(self):
        console = SelectingConsole(selected=4)
        campaign.run_phase(console, "forward", {})
        self.assertEqual(console.commands("wiring"), [])
        self.assertEqual(console.commands("useaddr"), [])
        self.assertTrue(all(kw.get("address") == 1 for kw in console.commands("read-state")))

    def test_selects_another_drive_and_addresses_every_command(self):
        console = SelectingConsole(selected=1)
        record = {}
        campaign.run_phase(console, "forward", record, 2)
        self.assertEqual(console.commands("useaddr"), [dict(address=2, timeout_s=5)])
        self.assertTrue(record["selection"]["changed"])
        self.assertIn("forgotten", record["selection"])
        for name in ("read-config", "read-state", "stop"):
            self.assertTrue(console.commands(name))
            self.assertTrue(all(kw.get("address") == 2 for kw in console.commands(name)), name)
        moves = [kw for name, kw in console.calls if name == "move-relative"]
        self.assertEqual([kw["address"] for kw in moves], [2])

    def test_direct_phase_cannot_qualify_drive_four_word_30(self):
        for phase in campaign.MOTION_PHASES:
            with self.subTest(phase=phase):
                console = SelectingConsole(selected=1)
                with self.assertRaisesRegex(campaign.BenchError, "activation"):
                    campaign.run_phase(console, phase, {}, 4)
                self.assertEqual(console.commands("useaddr"), [dict(address=4, timeout_s=5)])
                self.assertFalse(console.commands("move-relative") or console.commands("move-absolute"))
                self.assertFalse(any(c["host_args"] == ("restore",) for c in console.commands("motion-profile")))

    def test_selection_reads_the_new_drive_and_declares_only_when_asked(self):
        console = SelectingConsole(selected=1)
        record = campaign.select_drive(console, 4)
        self.assertNotIn("wiring", record)
        names = [name for name, _ in console.calls]
        self.assertLess(names.index("useaddr"), names.index("read-identity"))
        self.assertEqual([kw.get("address") for kw in console.commands("read-identity")], [4])
        self.assertEqual([kw.get("address") for kw in console.commands("read-config")], [4])
        self.assertEqual([kw for kw in console.commands("wiring") if kw.get("host_args")], [])
        declared = SelectingConsole(selected=1)
        record = campaign.select_drive(declared, 2, declare_unconnected=True)
        calls = [(name, kw.get("host_args")) for name, kw in declared.calls if name == "wiring" and kw.get("host_args")]
        self.assertEqual(calls, [("wiring", (t, "unconnected")) for t in ("x0", "x1", "x2", "x3", "y0", "y1")])
        names = [name for name, _ in declared.calls]
        self.assertLess(names.index("useaddr"), max(i for i, n in enumerate(names) if n == "wiring"))
        same = SelectingConsole(selected=2)
        record = campaign.select_drive(same, 2, declare_unconnected=True)
        self.assertFalse(record["changed"])
        self.assertEqual(len([kw for kw in same.commands("wiring") if kw.get("host_args")]), 6)
        self.assertEqual(same.commands("useaddr"), [])

    BENCH_BOARDS = {1: dict(inputs=[2, 2, 2, 2], outputs=[1, 1]), 2: dict(inputs=[2, 2, 2, 2], outputs=[1, 1]),
                    4: dict(inputs=[2, 2, 2, 2], outputs=[2, 1])}

    def test_declare_unconnected_refused_over_board_connected_terminals(self):
        # Same drive: refused before any declaration.
        same = SelectingConsole(selected=1, boards=self.BENCH_BOARDS, fixture="applied")
        with self.assertRaisesRegex(campaign.BenchError, "board declares connected terminals on drive 1"):
            campaign.select_drive(same, 1, declare_unconnected=True)
        self.assertEqual([kw for kw in same.commands("wiring") if kw.get("host_args")], [])
        self.assertEqual(same.commands("read-identity"), [])
        # Another drive: refused after the local selection, before any declaration or read.
        other = SelectingConsole(selected=1, boards=self.BENCH_BOARDS, fixture="applied")
        with self.assertRaisesRegex(campaign.BenchError, "drive 4"):
            campaign.select_drive(other, 4, declare_unconnected=True)
        self.assertEqual([kw for kw in other.commands("wiring") if kw.get("host_args")], [])
        self.assertEqual(other.commands("read-identity"), [])
        self.assertEqual(other.commands("read-config"), [])
        # Without declare_unconnected the same selection proceeds and declares nothing.
        plain = SelectingConsole(selected=1, boards=self.BENCH_BOARDS, fixture="applied")
        self.assertTrue(campaign.select_drive(plain, 4)["changed"])
        self.assertEqual([kw for kw in plain.commands("wiring") if kw.get("host_args")], [])

    def test_declare_unconnected_checks_the_board_not_the_current_source(self):
        # A host override already made X3 unknown; the board still says connected.
        console = SelectingConsole(selected=2, boards=self.BENCH_BOARDS, fixture="applied")
        original = console.command
        def overridden(name, **kwargs):
            item = original(name, **kwargs)
            if name == "wiring" and not kwargs.get("host_args"):
                item.update(inputs=[2, 2, 2, 0], sources=["board", "board", "board", "host", "board", "board"])
            return item
        console.command = overridden
        with self.assertRaisesRegex(campaign.BenchError, "board declares connected"):
            campaign.select_drive(console, 2, declare_unconnected=True)
        self.assertEqual([kw for kw in console.commands("wiring") if kw.get("host_args")], [])

    def test_declare_unconnected_refused_with_invalid_table_and_old_images(self):
        invalid = SelectingConsole(selected=1, fixture="invalid")
        with self.assertRaisesRegex(campaign.BenchError, "invalid .duplicate_address."):
            campaign.select_drive(invalid, 1, declare_unconnected=True)
        self.assertEqual([kw for kw in invalid.commands("wiring") if kw.get("host_args")], [])
        old = SelectingConsole(selected=1)
        original = old.command
        def legacy(name, **kwargs):
            item = original(name, **kwargs)
            if name == "wiring":
                item.pop("board"); item.pop("fixture")
            return item
        old.command = legacy
        with self.assertRaisesRegex(campaign.BenchError, "lacks the board declaration"):
            campaign.select_drive(old, 1, declare_unconnected=True)

    def test_declare_unconnected_admitted_without_a_board_entry(self):
        for fixture, boards in (("absent", {}), ("applied", {1: dict(inputs=[2] * 4, outputs=[1, 1])})):
            console = SelectingConsole(selected=1, boards=boards, fixture=fixture)
            record = campaign.select_drive(console, 3, declare_unconnected=True)
            self.assertIsNone(record["board"])
            calls = [kw.get("host_args") for kw in console.commands("wiring") if kw.get("host_args")]
            self.assertEqual(calls, [(t, "unconnected") for t in ("x0", "x1", "x2", "x3", "y0", "y1")])

    def test_same_drive_needs_no_selection_change(self):
        console = SelectingConsole(selected=2)
        record = {}
        campaign.run_phase(console, "inspect", record, 2)
        self.assertFalse(record["selection"]["changed"])
        self.assertEqual(console.commands("useaddr"), [])

    def test_unrestored_snapshot_blocks_selection_before_any_motor_command(self):
        console = SelectingConsole(selected=1, restored=False, changed=True)
        with self.assertRaisesRegex(campaign.BenchError, "unrestored profile snapshot"):
            campaign.run_phase(console, "forward", {}, 2)
        self.assertEqual(console.commands("useaddr"), [])
        self.assertFalse([kw for kw in console.commands("motion-profile") if kw.get("host_args") == ("forget",)])
        self.assertEqual(console.commands("stop"), [])
        self.assertEqual([name for name, _ in console.calls if name.startswith("move")], [])

    def test_unchanged_snapshot_may_be_forgotten(self):
        console = SelectingConsole(selected=1, restored=False, changed=False)
        record = {}
        campaign.run_phase(console, "inspect", record, 2)
        self.assertIn("forgotten", record["selection"])
        self.assertEqual(console.selected, 2)

    def test_plan_names_the_selected_drive(self):
        plan = campaign.phase_plan("stop-normal", 4)
        self.assertIn("useaddr 4", plan[6])
        self.assertIn("stop normal 4", plan)
        self.assertFalse([item for item in plan if item.endswith(" 1") or " 1 " in item])
        self.assertEqual(campaign.phase_plan("forward"), campaign.phase_plan("forward", None))
        with self.assertRaises(ValueError):
            campaign.phase_plan("forward", 0)


if __name__ == "__main__":
    unittest.main()
