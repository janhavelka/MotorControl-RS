"""Finite named scenarios, exclusive evidence and cleanup failure boundaries."""
from contextlib import contextmanager, redirect_stdout, redirect_stderr
import copy
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import bench_probe as probe
import bench_scenarios as scenarios
import bench_session as session

SPEC = importlib.util.spec_from_file_location('scenario_serial_fakes', ROOT / 'test/bench_probe_test.py')
wire = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(wire)


class ScenarioConsole:
    instances = []

    def __init__(self, connection=None, on_event=None):
        self.connection = connection
        self.on_event = on_event or (lambda *a, **k: None)
        self.synchronized = True
        self.calls = []
        self.setting = 10
        self.selected = 1
        self.fail_setting = False
        self.fail_restore = False
        self.now = 0
        self.instances.append(self)

    def emit(self, event, **fields):
        self.on_event(event, **fields)

    def clock(self):
        return self.now

    def sleep(self, duration):
        self.now += duration

    def drain_startup(self, duration):
        pass

    def identify(self, **kwargs):
        return self.command('version', **kwargs)

    def command(self, name, **kwargs):
        self.calls.append((name, kwargs))
        result = dict(ok=True, command=name)
        if name == 'wiring':
            result.update(result='done', target=self.selected, address=self.selected)
        if name == 'motion-profile':
            result.update(pending=False, restore_unsettled=False, saved=False, restored=False)
        if name == 'useaddr':
            self.selected = kwargs['address']
            result.update(result='done', address=self.selected, operation_id=0)
        if name in ('tuning', 'control') and 'set' in kwargs.get('driver_args', ()) and \
                kwargs.get('address', 1) != self.selected:
            result.update(ok=False, result='unavailable', operation_id=0)
            self.emit('fake_command', name=name, arguments=kwargs, result=result)
            return result
        if name == 'read-config':
            result['config'] = dict(raw=[0, 1000, 0])
        if name == 'read-state':
            result['state_blocks'] = [dict(block=0, running=False, raw_alarm=0, alarm_flag=False),
                                      dict(block=2, raw_speed=0)]
        if name in ('tuning', 'control'):
            tokens = kwargs['driver_args']
            if 'set' in tokens:
                value = int(tokens[-1])
                if self.fail_setting or self.fail_restore and value == 10:
                    result.update(ok=False, outcome='uncertain', uncertain=True)
                else:
                    self.setting = value
            fields = probe.TUNING_FIELDS['filters'] if name == 'tuning' else probe.CONTROL_FIELDS
            values = [0] * len(fields)
            values[fields.index('input-filter' if name == 'tuning' else 'lock-delay')] = self.setting
            result['observation'] = dict(raw=values)
        self.emit('fake_command', name=name, arguments=kwargs, result=result)
        return result


class ScenarioArgumentsTest(unittest.TestCase):
    def parse(self, args):
        with redirect_stderr(io.StringIO()):
            return scenarios.arguments(['--plan-only'] + args)

    def test_default_quick_is_read_only_named_plan(self):
        args = self.parse([])
        self.assertEqual(args.scenario, 'quick')
        self.assertEqual(args.count, 10)
        console = ScenarioConsole()
        record = dict(before={'config': {'config': {'raw': [0, 1000, 0]}},
                              'load': dict(zip(probe.LOAD_FIELDS, (0, 0, 0)))})
        with patch.object(probe, 'campaign') as campaign:
            scenarios.run_scenario(console, args, record)
        self.assertEqual(campaign.call_args.args[1], 'stress')
        self.assertIsNone(campaign.call_args.kwargs['load'])
        self.assertEqual(console.calls, [('read-config', dict(address=1, timeout_s=5))])

    def test_crossed_or_unbounded_options_fail_before_open(self):
        examples = [
            ['--load', '1000', '0', '64'], ['--phase', 'forward'],
            ['--native', 'driver'], ['--setting', 'lock-delay', '--value', '10'],
            ['--persistence-kind', 'save'], ['--count', '101'], ['--interval', 'nan'],
            ['--stop-policy', 'fast'],
            ['--timeout', 'inf'], ['--address', '0'], ['--evidence-records', '1'],
            ['--scenario', 'native-read', '--native', 'io', '--native-args', 'set', 'x0-function', 'none'],
            ['--scenario', 'angle', '--address', '2', '--arguments', '90', 'deg', 'motor', 'positive', 'reject', '60', 'configured'],
            ['--scenario', 'position', '--address', '248'],
            ['--scenario', 'position', '--count', '1'],
            ['--scenario', 'homing-prerequisites', '--interval', '0'],
            ['--scenario', 'velocity'], ['--scenario', 'persistence'],
        ]
        for argv in examples:
            with self.subTest(argv=argv), patch.object(session, 'open_port') as port:
                with self.assertRaises((SystemExit, ValueError)):
                    self.parse(argv)
                port.assert_not_called()

    def test_each_explicit_native_read_reuses_checked_campaign(self):
        for native, tokens in [('driver', ['read']), ('io', ['read']), ('control', ['read']),
                               ('tuning', ['filters', 'read']), ('segment', ['position', '15', 'read'])]:
            args = self.parse(['--scenario', 'native-read', '--native', native, '--native-args'] + tokens)
            console = ScenarioConsole()
            record = dict(before={'config': {'config': {'raw': [0, 1000, 0]}}})
            with patch.object(probe, 'driver_read_campaign') as campaign:
                scenarios.run_scenario(console, args, record)
            self.assertEqual(campaign.call_args.kwargs['command'], native)
            self.assertEqual(campaign.call_args.kwargs['driver_args'], tuple(tokens))

    def test_plan_only_does_not_open_port_or_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            prefix = Path(directory) / 'plan'
            with patch.object(scenarios, 'run_recorded') as run, redirect_stdout(io.StringIO()):
                self.assertEqual(scenarios.main(['--out', str(prefix), '--plan-only']), 0)
            run.assert_not_called()
            self.assertEqual(list(Path(directory).iterdir()), [])

    def test_changed_configuration_is_failed_without_implicit_repair(self):
        console = ScenarioConsole()
        record = dict(before={'config': {'config': {'raw': [1, 1000, 0]}}})
        args = self.parse(['--scenario', 'native-read', '--native', 'driver'])
        with patch.object(probe, 'driver_read_campaign'):
            with self.assertRaisesRegex(probe.BenchError, 'configuration changed'):
                scenarios.run_scenario(console, args, record)
        self.assertNotIn('workload_verified', record)
        self.assertEqual(console.calls, [('read-config', dict(address=1, timeout_s=5))])

    def test_nonrepeating_scenario_records_one_attempt(self):
        args = self.parse(['--scenario', 'native-read', '--native', 'driver'])
        self.assertEqual(args.count, 1)

    def test_unknown_direct_scenario_never_runs_or_claims_workload(self):
        console = ScenarioConsole()
        args = self.parse([])
        args.scenario = 'typo'
        with self.assertRaises(ValueError):
            scenarios.run_scenario(console, args, {})
        self.assertEqual(console.calls, [])

    def test_angle_primary_failure_and_restore_failure_are_separate(self):
        console = ScenarioConsole()
        args = self.parse(['--scenario', 'angle', '--arguments', '36', 'deg', 'motor', 'positive', 'reject', '60', 'configured'])
        record = {'campaigns': [{'mode': 'move-angle', 'cleanup': 'drive_reported_standstill', 'ok': False}]}
        with patch.object(scenarios.motion, 'profile_snapshot', return_value={'original': [0]*6}), \
                patch.object(probe, 'move_campaign', side_effect=probe.BenchError('original move uncertain')), \
                patch.object(scenarios.motion, 'restore_profile', side_effect=probe.BenchError('restore unknown')):
            with self.assertRaisesRegex(probe.BenchError, 'original move uncertain'):
                scenarios._angle(console, args, record)
        self.assertIn('restore unknown', record['profile_restoration']['error'])

    def test_angle_framing_failure_never_restores(self):
        console = ScenarioConsole()
        console.synchronized = False
        args = self.parse(['--scenario', 'angle', '--arguments', '36', 'deg', 'motor', 'positive', 'reject', '60', 'configured'])
        record = {'campaigns': [{'mode': 'move-angle', 'cleanup': 'unknown', 'ok': False}]}
        with patch.object(scenarios.motion, 'profile_snapshot', return_value={'original': [0]*6}), \
                patch.object(probe, 'move_campaign', side_effect=probe.BenchError('framing failed')), \
                patch.object(scenarios.motion, 'restore_profile') as restore:
            with self.assertRaisesRegex(probe.BenchError, 'framing failed'):
                scenarios._angle(console, args, record)
        restore.assert_not_called()
        self.assertFalse(record['profile_restoration']['known'])

    def test_load_capture_precedes_host_workload_restoration(self):
        args = self.parse(['--scenario', 'load', '--load', '1000', '0', '64'])
        console = ScenarioConsole()
        record = dict(before={'config': {'config': {'raw': [0, 1000, 0]}},
                              'load': dict(zip(probe.LOAD_FIELDS, (0, 0, 0)))})
        with patch.object(probe, 'campaign'):
            scenarios.run_scenario(console, args, record)
        self.assertEqual(console.calls[:2], [('load', dict(timeout_s=5)),
                                            ('load', dict(load=(0, 0, 0), timeout_s=5))])
        self.assertTrue(record['load_cleanup']['restored'])
        self.assertIn('load_window', record)

    def test_interrupted_load_preserves_error_and_restores_only_host_fixture(self):
        args = self.parse(['--scenario', 'load', '--load', '1000', '0', '64'])
        console = ScenarioConsole()
        record = dict(before={'load': dict(zip(probe.LOAD_FIELDS, (0, 0, 0)))})
        with patch.object(probe, 'campaign', side_effect=KeyboardInterrupt()):
            with self.assertRaises(KeyboardInterrupt):
                scenarios.run_scenario(console, args, record)
        self.assertEqual([name for name, _ in console.calls], ['load', 'load'])
        self.assertTrue(record['load_cleanup']['restored'])
        self.assertNotIn('workload_verified', record)

    def test_homing_prerequisite_inventory_does_not_execute_home(self):
        args = self.parse(['--scenario', 'homing-prerequisites'])
        console = ScenarioConsole()
        record = dict(before={'config': {'config': {'raw': [0, 1000, 0]}}})
        scenarios.run_scenario(console, args, record)
        self.assertEqual([name for name, _ in console.calls], ['caps', 'wiring', 'io', 'read-config'])
        self.assertFalse(record['homing']['execution_attempted'])
        self.assertIn('method-specific', record['homing']['readiness'])

    def test_persistence_preview_never_executes_or_claims_durability(self):
        args = self.parse(['--scenario', 'persistence-plan', '--persistence-kind', 'save'])
        console = ScenarioConsole()
        record = dict(before={'config': {'config': {'raw': [0, 1000, 0]}}})
        with patch.object(probe, 'persistence_campaign') as campaign:
            scenarios.run_scenario(console, args, record)
        for key in ('execute', 'verify', 'finish'):
            self.assertIs(campaign.call_args.kwargs[key], False)
        self.assertFalse(record['durability_verified'])


class SettingsScenarioTest(unittest.TestCase):
    def args(self, value=11):
        return scenarios.arguments(['--plan-only', '--scenario', 'settings', '--setting', 'input-filter', '--value', str(value)])

    def test_checked_change_and_exact_original_restore_once(self):
        console = ScenarioConsole()
        record = {}
        scenarios._setting(console, self.args(), record)
        writes = [args['driver_args'] for name, args in console.calls
                  if name == 'tuning' and 'set' in args['driver_args']]
        self.assertEqual(writes, [('filters', 'set', 'input-filter', '11'), ('filters', 'set', 'input-filter', '10')])
        self.assertTrue(record['setting']['restored'])
        self.assertEqual(console.setting, 10)

    def test_filter_effects_and_changed_readback_require_rebuilt_io_evidence_before_restore(self):
        class InvalidatingConsole(ScenarioConsole):
            def __init__(self):
                super().__init__()
                self.io_fresh = False
                self.stationary_fresh = True
                self.observed_filter = 10
                self.invalidations = []
                self.write_preconditions = []

            def invalidate(self, reason):
                self.io_fresh = False
                self.stationary_fresh = False
                self.invalidations.append(reason)

            def command(self, name, **kwargs):
                tokens = kwargs.get('driver_args', ())
                if name == 'tuning' and 'set' in tokens:
                    flags = (self.io_fresh, self.stationary_fresh)
                    self.write_preconditions.append(flags)
                    if not all(flags):
                        self.calls.append((name, kwargs))
                        return dict(ok=False, result='invalid', tx_bytes=0)
                    result = super().command(name, **kwargs)
                    self.invalidate('accepted_filter_tx')
                    return result
                result = super().command(name, **kwargs)
                if name == 'tuning' and 'read' in tokens and self.observed_filter != self.setting:
                    self.observed_filter = self.setting
                    self.invalidate('changed_filter_observation')
                elif name == 'io': self.io_fresh = True
                elif name == 'read-state': self.stationary_fresh = True
                return result

        console = InvalidatingConsole()
        # The full session supplied identity/configuration; I/O still needs an
        # explicit refresh. A changed group read invalidates dependent evidence.
        record = {}
        scenarios._setting(console, self.args(), record)
        self.assertTrue(record['setting']['restored'])
        self.assertEqual(console.setting, 10)
        self.assertEqual(console.write_preconditions, [(True, True)] * 2)
        self.assertEqual(console.invalidations.count('accepted_filter_tx'), 2)
        self.assertEqual(console.invalidations.count('changed_filter_observation'), 2)
        commands = [name for name, _ in console.calls]
        write_indexes = [i for i, (name, args) in enumerate(console.calls)
                         if name == 'tuning' and 'set' in args['driver_args']]
        self.assertEqual(commands[write_indexes[0] + 1:write_indexes[1]],
                         ['tuning', 'read-identity', 'read-config', 'io', 'read-state'])

    def test_another_drive_is_selected_before_any_write(self):
        console = ScenarioConsole()
        args = scenarios.arguments(['--plan-only', '--scenario', 'settings', '--setting', 'input-filter',
                                    '--value', '11', '--address', '2'])
        record = {}
        scenarios._setting(console, args, record)
        names = [name for name, _ in console.calls]
        self.assertLess(names.index('useaddr'), names.index('tuning'))
        self.assertEqual(console.selected, 2)
        writes = [kw for name, kw in console.calls if name == 'tuning' and 'set' in kw['driver_args']]
        self.assertEqual([kw['address'] for kw in writes], [2, 2])
        self.assertTrue(record['setting']['restored'])
        self.assertTrue(record['selection']['changed'])

    def test_noop_or_large_setting_change_never_yields_write(self):
        for value in (10, 12, 0, 65535):
            console = ScenarioConsole()
            with self.assertRaisesRegex(probe.BenchError, 'one native-unit change'):
                scenarios._setting(console, self.args(value), {})
            self.assertFalse(any('set' in args.get('driver_args', ()) for _, args in console.calls))

    def test_uncertain_application_preserves_backup_and_never_restores_or_replays(self):
        console = ScenarioConsole()
        console.fail_setting = True
        record = {}
        with self.assertRaisesRegex(probe.BenchError, 'uncertain'):
            scenarios._setting(console, self.args(), record)
        self.assertFalse(record['setting']['restored'])
        self.assertEqual(len([args for _, args in console.calls if 'set' in args.get('driver_args', ())]), 1)
        self.assertEqual(record['setting']['before']['observation']['raw'][0], 10)

    def test_unknown_restore_remains_failure_and_never_retries(self):
        console = ScenarioConsole()
        console.fail_restore = True
        record = {}
        with self.assertRaisesRegex(probe.BenchError, 'uncertain'):
            scenarios._setting(console, self.args(), record)
        self.assertFalse(record['setting']['restored'])
        self.assertEqual(len([args for _, args in console.calls if 'set' in args.get('driver_args', ())]), 2)


class ConnectedConsole(ScenarioConsole):
    """Board-declared connected X0-X3 (wired bench 03); installs answer like the firmware."""
    def command(self, name, **kwargs):
        if name == 'io-qualification-install':
            self.calls.append((name, kwargs))
            return dict(ok=True, command=name, result='done')
        result = super().command(name, **kwargs)
        if name == 'wiring':
            result.update(board=dict(inputs=[2, 2, 2, 2], outputs=[1, 1]), fixture='applied')
        if name == 'read-config':
            result['config'] = dict(raw=dict(input_polarity=0), inputs=[
                dict(function=f, known=True, wiring=2) for f in (1, 2, 3, 0)])
        return result


class ConnectedSettingsScenarioTest(unittest.TestCase):
    def args(self, *extra):
        return scenarios.arguments(['--plan-only', '--scenario', 'settings', '--setting', 'input-filter', '--value', '11', *extra])

    def test_connected_board_needs_input_facts_before_any_write(self):
        console = ConnectedConsole()
        with self.assertRaisesRegex(probe.BenchError, 'needs --input-facts configure'):
            scenarios._setting(console, self.args(), {})
        self.assertFalse(any('set' in kw.get('driver_args', ()) for _, kw in console.calls))
        self.assertFalse(any(name == 'io-qualification-install' for name, _ in console.calls))

    def test_records_precede_each_write_and_carry_no_added_fact(self):
        console = ConnectedConsole()
        record = {}
        scenarios._setting(console, self.args('--input-facts', 'configure'), record)
        self.assertTrue(record['setting']['restored'])
        names = [name for name, _ in console.calls]
        writes = [i for i, (name, kw) in enumerate(console.calls) if name == 'tuning' and 'set' in kw['driver_args']]
        self.assertEqual(len(writes), 2)
        for start, end in ((0, writes[0]), (writes[0], writes[1])):
            window = names[start:end]
            self.assertEqual(window.count('io-qualification-install'), 4, window)
            self.assertLess(window.index('read-config'), window.index('io-qualification-install'))
        installs = [kw['host_args'] for name, kw in console.calls if name == 'io-qualification-install']
        self.assertEqual(installs[:4], [('1', 'x0', '1', '0', 'configure', 'unknown'), ('1', 'x1', '2', '0', 'configure', 'unknown'),
                                        ('1', 'x2', '3', '0', 'configure', 'unknown'), ('1', 'x3', '0', '0', 'configure', 'unknown')])
        self.assertEqual(installs[:4], installs[4:])

    def test_option_scope(self):
        for argv in (['--scenario', 'settings', '--setting', 'lock-delay', '--value', '11', '--input-facts', 'configure'],
                     ['--scenario', 'settings', '--setting', 'input-filter', '--value', '3', '--input-facts', 'configure',
                      '--declare-unconnected'],
                     ['--scenario', 'quick', '--input-facts', 'configure'],
                     ['--scenario', 'settings', '--setting', 'input-filter', '--value', '3', '--input-facts', 'segment']):
            with self.subTest(argv=argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(['--plan-only'] + argv)


class RecordedSessionTest(unittest.TestCase):
    def setUp(self):
        ScenarioConsole.instances.clear()
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.prefix = Path(self.tmp.name) / 'evidence'
        self.opens = 0
        self.closes = 0

    @contextmanager
    def opener(self, *args):
        self.opens += 1
        try:
            yield object()
        finally:
            self.closes += 1

    def recorded(self, run, **kwargs):
        def execute(console, record):
            run(console, record)
            record['workload_verified'] = True
        with patch.object(session, 'Console', ScenarioConsole):
            return session.run_recorded(port='fake', out=self.prefix, scenario='fake', inputs={},
                                        run=execute, port_opener=self.opener, **kwargs)

    def summary(self):
        return json.loads(self.prefix.with_suffix('.json').read_text())

    def test_one_owner_fixed_snapshots_and_streamed_bounded_campaign_tail(self):
        def run(console, record):
            for index in range(35):
                console.emit('summary', mode='probe', number=index, ok=True)
        result = self.recorded(run)
        self.assertTrue(result['ok'])
        self.assertEqual((self.opens, self.closes), (1, 1))
        self.assertEqual(result['campaigns_seen'], 35)
        self.assertEqual(len(result['campaigns']), 16)
        self.assertEqual(result['campaigns'][0]['number'], 19)
        lines = [json.loads(line) for line in self.prefix.with_suffix('.jsonl').read_text().splitlines()]
        self.assertEqual(len([line for line in lines if line['event'] == 'summary']), 35)

    def test_jsonl_file_bytes_match_evidence_capacity_on_windows(self):
        result = self.recorded(lambda console, record:
                               console.emit('summary', mode='probe', ok=True, text='motor \u00b0'))
        raw = self.prefix.with_suffix('.jsonl').read_bytes()
        self.assertNotIn(b'\r\n', raw)
        self.assertEqual(len(raw), result['evidence']['bytes'])
        self.assertEqual(len(raw.splitlines()), result['evidence']['records'])
        self.assertEqual(self.summary()['evidence'], result['evidence'])

    def test_existing_artifacts_are_not_replaced_and_port_never_opens(self):
        for suffix in ('.json', '.jsonl'):
            with self.subTest(suffix=suffix):
                prefix = Path(self.tmp.name) / suffix[1:]
                existing = prefix.with_suffix(suffix)
                existing.write_text('previous evidence')
                with patch.object(session, 'Console', ScenarioConsole):
                    with self.assertRaises(FileExistsError):
                        session.run_recorded(port='fake', out=prefix, scenario='fake', inputs={},
                            run=lambda *_: None, port_opener=self.opener)
                self.assertEqual(existing.read_text(), 'previous evidence')
        self.assertEqual(self.opens, 0)

    def test_failure_only_collects_cached_diagnostics_and_retains_original_error(self):
        def run(console, record):
            raise probe.BenchError('work failed')
        with self.assertRaisesRegex(probe.BenchError, 'work failed'):
            self.recorded(run)
        result = self.summary()
        self.assertFalse(result['ok'])
        self.assertEqual(result['error'], 'work failed')
        self.assertEqual(set(result['failure_diagnostics']), set(session.CACHED))
        calls = ScenarioConsole.instances[-1].calls
        self.assertEqual([name for name, _ in calls[-len(session.CACHED):]], list(session.CACHED))
        self.assertNotIn('after', result)

    def test_disconnect_skips_all_failure_diagnostics(self):
        def run(console, record):
            console.synchronized = False
            raise probe.BenchError('device disconnected')
        with self.assertRaisesRegex(probe.BenchError, 'device disconnected'):
            self.recorded(run)
        self.assertEqual(self.summary()['failure_diagnostics'], {})
        self.assertIn('framing unavailable', self.summary()['failure_diagnostics_error'])

    def test_port_close_failure_cannot_leave_a_passing_summary(self):
        @contextmanager
        def failing_close(*args):
            yield object()
            raise OSError('disconnect while closing')
        def run(console, record):
            record['workload_verified'] = True
        with patch.object(session, 'Console', ScenarioConsole):
            with self.assertRaisesRegex(OSError, 'disconnect while closing'):
                session.run_recorded(port='fake', out=self.prefix, scenario='quick', inputs={},
                                     run=run, port_opener=failing_close)
        result = self.summary()
        self.assertFalse(result['ok'])
        self.assertEqual(result['error'], 'disconnect while closing')
        self.assertIn('after', result)  # Successful work stays inspectable.

    def test_work_and_port_close_failures_are_both_retained(self):
        @contextmanager
        def failing_close(*args):
            try:
                yield object()
            finally:
                raise OSError('port close failed')
        def run(console, record):
            raise probe.BenchError('original uncertain movement')
        with patch.object(session, 'Console', ScenarioConsole):
            with self.assertRaisesRegex(probe.BenchError, 'original uncertain movement') as caught:
                session.run_recorded(port='fake', out=self.prefix, scenario='position', inputs={},
                                     run=run, port_opener=failing_close)
        result = self.summary()
        self.assertFalse(result['ok'])
        self.assertEqual(result['error'], 'original uncertain movement')
        self.assertEqual(result['owner_error'], 'port close failed')
        self.assertIsInstance(caught.exception.__cause__, OSError)
        self.assertNotIn('after', result)

    def test_startup_failure_survives_port_close_failure(self):
        @contextmanager
        def failing_close(*args):
            try:
                yield object()
            finally:
                raise OSError('port close failed')
        for stage in ('__init__', 'drain_startup', 'identify'):
            with self.subTest(stage=stage):
                prefix = Path(self.tmp.name) / stage
                with patch.object(session, 'Console', ScenarioConsole), \
                        patch.object(ScenarioConsole, stage, side_effect=probe.BenchError('startup failed')):
                    with self.assertRaisesRegex(probe.BenchError, 'startup failed'):
                        session.run_recorded(port='fake', out=prefix, scenario='quick', inputs={},
                                             run=lambda *_: self.fail('work must not run'), port_opener=failing_close)
                result = json.loads(prefix.with_suffix('.json').read_text())
                self.assertFalse(result['ok'])
                self.assertEqual(result['error'], 'startup failed')
                self.assertEqual(result['owner_error'], 'port close failed')
                self.assertNotIn('before', result)
                self.assertNotIn('after', result)

    def test_interrupted_startup_read_prevents_diagnostic_writes(self):
        port = wire.Serial()
        @contextmanager
        def opener(*args):
            yield port
        with patch.object(port, 'read', side_effect=[b'{"type":', KeyboardInterrupt()]):
            with self.assertRaises(KeyboardInterrupt):
                session.run_recorded(port='fake', out=self.prefix, scenario='quick', inputs={},
                                     run=lambda *_: self.fail('work must not run'), port_opener=opener)
        result = self.summary()
        self.assertFalse(result['ok'])
        self.assertEqual(result['error'], 'interrupted')
        self.assertEqual(result['failure_diagnostics'], {})
        self.assertIn('framing unavailable', result['failure_diagnostics_error'])
        self.assertEqual(port.writes, [])

    def test_failed_campaign_summary_forbids_new_motor_after_reads(self):
        def run(console, record):
            console.emit('summary', mode='probe', ok=False, error='workload did not run')
        with self.assertRaises(probe.BenchError):
            self.recorded(run)
        calls = ScenarioConsole.instances[-1].calls
        self.assertEqual(sum(name.startswith('read-') for name, _ in calls), 3)

    def test_early_failed_campaign_cannot_be_erased_by_summary_tail(self):
        def run(console, record):
            console.emit('summary', mode='probe', ok=False, error='first workload failed')
            for _ in range(16):
                console.emit('summary', mode='diagnostic', ok=True)
        with self.assertRaises(probe.BenchError):
            self.recorded(run)
        self.assertFalse(self.summary()['ok'])

    def test_evidence_exhaustion_is_failure_with_exclusive_summary(self):
        def run(console, record):
            console.emit('summary', ok=True)
        with self.assertRaises(probe.BenchError):
            self.recorded(run, max_records=2)
        result = self.summary()
        self.assertFalse(result['ok'])
        self.assertTrue(result['evidence']['exhausted'])
        self.assertEqual((self.opens, self.closes), (1, 1))

    def test_empty_callback_cannot_claim_requested_workload(self):
        with patch.object(session, 'Console', ScenarioConsole):
            with self.assertRaisesRegex(probe.BenchError, 'workload did not complete'):
                session.run_recorded(port='fake', out=self.prefix, scenario='quick', inputs={},
                    run=lambda *_: None, port_opener=self.opener)
        self.assertFalse(self.summary()['ok'])
        self.assertNotIn('after', self.summary())

    def test_snapshot_preserves_local_transport_configuration_separately(self):
        console = ScenarioConsole()
        result = session.snapshot(console, refresh=True)
        self.assertEqual(result['console_config']['command'], 'config')
        self.assertEqual(result['config']['command'], 'read-config')
        self.assertIn('drv', result)
        self.assertIn('memory', result)
        self.assertIn('load', result)

    def test_discovery_restoration_is_checked_against_actual_cached_host_and_selection(self):
        original_tuple = dict(baud=9600, format='8E1')
        before = dict(host=dict(ok=True, active=original_tuple, active_known=True, blocked=False, configuring=False),
                      wiring=dict(ok=True, target=7, address=7, generation=9))
        for index, mutation in enumerate((None, 'tuple', 'blocked', 'unknown', 'configuring', 'target', 'generation')):
            with self.subTest(mutation=mutation):
                self.prefix = Path(self.tmp.name) / ('restore_' + str(index))
                after = copy.deepcopy(before)
                if mutation == 'tuple': after['host']['active'] = dict(baud=115200, format='8N1')
                if mutation == 'blocked': after['host']['blocked'] = True
                if mutation == 'unknown': after['host']['active_known'] = False
                if mutation == 'configuring': after['host']['configuring'] = True
                if mutation == 'target': after['wiring'].update(target=1, address=1)
                if mutation == 'generation': after['wiring']['generation'] = 10
                def run(console, record):
                    record['scan'] = dict(restored=True, original_tuple=original_tuple,
                                          original_target=[7, 7, 9])
                with patch.object(session, 'snapshot', side_effect=[before, after]):
                    if mutation is None:
                        self.assertTrue(self.recorded(run, refresh=False)['ok'])
                    else:
                        with self.assertRaises(probe.BenchError):
                            self.recorded(run, refresh=False)
                        self.assertFalse(self.summary()['ok'])

    def test_fragmented_serial_records_run_through_real_console(self):
        connection = wire.Serial(fragment=3)
        clock = wire.Clock()
        @contextmanager
        def opener(*args):
            self.opens += 1
            try:
                yield connection
            finally:
                self.closes += 1
        def console(port, on_event):
            return probe.Console(port, on_event=on_event, clock=clock, sleeper=clock.sleep)
        def run(console, record):
            result = console.command('probe', address=1, timeout_s=1)
            self.assertTrue(result['ok'])
            record['workload_verified'] = True
            console.emit('summary', mode='probe', probes_attempted=1, probes_passed=1, ok=True)
        with patch.object(session, 'Console', console), patch.object(session, 'snapshot', return_value={}):
            result = session.run_recorded(port='fake', out=self.prefix, scenario='probe', inputs={},
                run=run, port_opener=opener)
        self.assertTrue(result['ok'])
        self.assertEqual((self.opens, self.closes), (1, 1))
        self.assertEqual([item.decode().split()[1] for item in connection.writes], ['version', 'probe', 'release'])
        lines = [json.loads(line) for line in self.prefix.with_suffix('.jsonl').read_text().splitlines()]
        self.assertTrue(any(item['event'] == 'summary' for item in lines))

    def test_stale_or_partial_serial_response_cannot_pass_or_send_recovery(self):
        for index, payload in enumerate((wire.encoded(wire.reply(999, 'probe', result='accepted', address=1)),
                                         b'{"type":"reply"', b'')):
            with self.subTest(payload=payload):
                prefix = Path(self.tmp.name) / ('bad_' + str(index))
                clock = wire.Clock()
                def handler(request_id, command, args):
                    return payload if command == 'probe' else wire.Serial.normal(request_id, command, args)
                connection = wire.Serial(handler=handler, fragment=7)
                @contextmanager
                def opener(*args):
                    yield connection
                def console(port, on_event):
                    return probe.Console(port, on_event=on_event, clock=clock, sleeper=clock.sleep)
                def run(console, record):
                    console.command('probe', address=1, timeout_s=.2)
                    record['workload_verified'] = True
                with patch.object(session, 'Console', console), patch.object(session, 'snapshot', return_value={}):
                    with self.assertRaises(probe.BenchError):
                        session.run_recorded(port='fake', out=prefix, scenario='probe', inputs={},
                            run=run, port_opener=opener)
                result = json.loads(prefix.with_suffix('.json').read_text())
                self.assertFalse(result['ok'])
                self.assertNotIn('after', result)
                self.assertEqual(result['failure_diagnostics'], {})
                self.assertEqual([item.decode().split()[1] for item in connection.writes], ['version', 'probe'])

    def test_firmware_hash_is_labelled_provenance_and_does_not_attest_board(self):
        image = Path(self.tmp.name) / 'image.bin'
        image.write_bytes(b'firmware')
        result = self.recorded(lambda *_: None, firmware=image)
        self.assertEqual(result['firmware_artifact']['bytes'], 8)
        self.assertIn('does not attest', result['firmware_artifact']['provenance'])
        self.assertEqual(len(result['firmware_artifact']['sha256']), 64)


RECORDS_SPEC = importlib.util.spec_from_file_location('records_fakes', ROOT / 'test/bench_records_test.py')
fakes = importlib.util.module_from_spec(RECORDS_SPEC)
RECORDS_SPEC.loader.exec_module(fakes)
records = scenarios.records


class FakePort:
    def __init__(self):
        self.closed = False

    def close(self):
        self.closed = True


class FolderBase(unittest.TestCase):
    """Run one wired-bench folder scenario against a bench fake."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.image = Path(self.tmp.name) / 'firmware.bin'
        self.image.write_bytes(b'image')
        self.benches = []
        self.opened = 0
        self.number = 0

    def run_scenario(self, argv, bench_factory=None):
        self.number += 1
        folder = Path(self.tmp.name) / ('2026-11-19_wb04_run%d' % self.number)
        args = scenarios.arguments(['--run-dir', str(folder), '--firmware', str(self.image), '--commit', 'abc'] + argv)
        factory = bench_factory or fakes.FakeBench

        def console(connection, on_event):
            bench = factory(on_event)
            self.benches.append(bench)
            return bench

        def opener(*_):
            self.opened += 1
            return FakePort()
        with patch.object(session, 'Console', console), patch.object(scenarios.time, 'sleep'), \
                redirect_stdout(io.StringIO()):
            code = scenarios.run_folder(args, port_opener=opener, check_board=lambda port: None)
        result = json.loads((folder / 'result.json').read_text(encoding='utf-8'))
        return code, folder, result, self.benches[-1]

    @staticmethod
    def verdicts(result):
        return {case['id']: case['verdicts'] for case in result['cases']}

    @staticmethod
    def sets(bench):
        return [(name, kw) for name, kw in bench.calls if kw.get('driver_args') and 'set' in kw['driver_args']]


class FolderScenarioTest(FolderBase):
    """The five wired-bench scenarios end to end against the bench fake."""

    def test_input_map_passes_both_checks(self):
        code, folder, result, bench = self.run_scenario(['--scenario', 'input-map', '--case', 'H01'])
        self.assertEqual(code, 0, result)
        self.assertEqual(self.verdicts(result), {'H01.declarations': {'local': 'PASS'},
                                                 'H01.map': {'drive-reported': 'PASS', 'controller-timestamped': 'PASS'}})
        detail = json.loads((folder / 'input_map.json').read_text())
        self.assertEqual([row['output'] for row in detail['outputs']], ['mosfet1', 'relay2', 'relay1', 'mosfet2'])
        self.assertEqual(self.sets(bench), [])
        self.assertTrue((folder / 'console.log').read_text())
        for name in records.RUN_FILES:
            self.assertTrue((folder / name).is_file(), name)

    def test_swapped_relays_fail_the_map_but_not_the_declarations(self):
        swapped = dict(fakes.MAPPING, relay1=1, relay2=2)
        code, folder, result, _ = self.run_scenario(['--scenario', 'input-map', '--case', 'H01'],
                                                    lambda on_event: fakes.FakeBench(on_event, mapping=swapped))
        self.assertEqual(code, 2)
        verdicts = self.verdicts(result)
        self.assertEqual(verdicts['H01.declarations'], {'local': 'PASS'})
        self.assertEqual(verdicts['H01.map']['drive-reported'], 'FAIL')

    def test_alarm_during_the_map_aborts_without_writes(self):
        class AlarmBench(fakes.FakeBench):
            def _bench(self, tokens):
                if tokens[:1] == ('on',):
                    self.state[2]['raw_alarm'] = 9
                return super()._bench(tokens)
        code, folder, result, bench = self.run_scenario(['--scenario', 'input-map'], AlarmBench)
        self.assertNotEqual(code, 0)
        self.assertEqual(self.sets(bench), [])
        ons = [kw['host_args'] for name, kw in bench.calls if name == 'bench' and (kw['host_args'] or ())[:1] == ('on',)]
        self.assertEqual(len(ons), 1)
        self.assertFalse(any(o['active'] for o in bench.outputs.values()))
        self.assertTrue(any('alarm or RUNNING' in d for d in result['deviations']))

    def test_expected_refusal_after_a_trigger_assignment_sends_no_on_and_restores(self):
        code, folder, result, bench = self.run_scenario(
            ['--scenario', 'input-map', '--case', 'H08', '--outputs', 'mosfet2', '--expect-refusal', 'mosfet2',
             '--change', '2', 'io.x3', '7', '--assign-facts', 'x3', 'triggers-inhibited', '--image-level', '03'])
        self.assertEqual(code, 0, result)
        self.assertEqual(self.verdicts(result), {'H08.declarations': {'local': 'PASS'}, 'H08.refusal': {'local': 'PASS'},
                                                 'H08.change': {'acknowledged': 'PASS', 'read back': 'PASS'}})
        self.assertFalse(any(name == 'bench' and (kw['host_args'] or ())[:1] == ('on',) for name, kw in bench.calls))
        self.assertEqual([kw['driver_args'] for _, kw in self.sets(bench)], [('set', 'x3', '7'), ('set', 'x3', '0')])
        installs = [kw['host_args'] for name, kw in bench.calls if name == 'io-qualification-install']
        self.assertEqual(installs, [('2', 'x3', '7', '0', 'assign', 'unknown', 'triggers-inhibited'),
                                    ('2', 'x3', '0', '0', 'assign', 'unknown', 'triggers-inhibited')])
        detail = json.loads((folder / 'input_map.json').read_text())
        self.assertEqual(detail['outputs'][0]['row'], 'L5')
        self.assertEqual(bench.io(2), fakes.POWER_UP)

    def test_change_without_stated_facts_is_not_run_before_any_write(self):
        code, folder, result, bench = self.run_scenario(
            ['--scenario', 'restore', '--address', '1', '--case', 'H04', '--change', '1', 'io.input-polarity', '1',
             '--assign-facts', 'x0', 'triggers-inhibited', '--image-level', '03'])
        self.assertEqual(self.verdicts(result)['H04'], {'acknowledged': 'NOT RUN', 'read back': 'NOT RUN'})
        self.assertEqual(self.sets(bench), [])
        self.assertEqual(code, 2)

    def test_restore_after_a_case_write(self):
        code, folder, result, bench = self.run_scenario(
            ['--scenario', 'restore', '--address', '1', '--case', 'H04', '--change', '1', 'filters.input-filter', '3',
             '--input-facts', 'configure', '--image-level', '03'])
        self.assertEqual(code, 0, result)
        detail = json.loads((folder / 'restore.json').read_text())
        self.assertEqual([(d['key'], d['current']) for d in detail['differing']], [('filters.input-filter', 3)])
        self.assertEqual([kw['driver_args'] for _, kw in self.sets(bench)],
                         [('filters', 'set', 'input-filter', '3'), ('filters', 'set', 'input-filter', '2')])
        self.assertEqual(result['restoration']['fields'][0]['ending'], 2)

    def test_y0_map_writes_its_plan_first_and_counts_inverted_edges(self):
        seen = {}

        class Bench(fakes.FakeBench):
            def _group_write(self, address, read, index, value, register):
                if 'plan' not in seen:
                    folder = Path(self_test.tmp.name) / ('2026-11-19_wb04_run%d' % self_test.number)
                    seen['plan'] = json.loads((folder / 'scenario.json').read_text())['restoration_plan']
                return super()._group_write(address, read, index, value, register)
        self_test = self
        code, folder, result, bench = self.run_scenario(['--scenario', 'y0-map', '--address', '4', '--case', 'H02',
                                                         '--cycles', '2', '--phase-s', '0.5', '--image-level', '03'], Bench)
        self.assertEqual(code, 0, result)
        self.assertEqual([s['key'] for s in seen['plan']['steps']], ['io.custom', 'io.y0'])
        detail = json.loads((folder / 'y0_map.json').read_text())
        self.assertEqual([r['write'] for r in detail['rows']], ['io.y0 9', 'io.custom 1', 'io.custom 0', 'io.custom 1', 'io.custom 0'])
        edges = detail['correlation']['aux1']['edges']
        self.assertEqual([e['active'] for e in edges], [False, True, False, True])
        self.assertEqual({e['status'] for e in edges}, {'measured'})
        self.assertEqual(bench.io(4), fakes.POWER_UP)
        self.assertEqual(bench.debug_mode, 'off')

    def test_baseline_compare_and_capture(self):
        code, folder, result, _ = self.run_scenario(['--scenario', 'baseline-compare', '--case', 'H06'])
        self.assertEqual(code, 0, result)
        diff = json.loads((folder / 'baseline_diff.json').read_text())
        self.assertEqual((diff['compared'], diff['differs'], diff['unknown']), (573, [], []))
        code, folder, result, _ = self.run_scenario(['--scenario', 'baseline-capture', '--case', 'H09',
                                                     '--reason', 'check', '--prompt', '04'])
        self.assertEqual(code, 0, result)
        rebased = json.loads((folder / 'rebaselined.json').read_text())
        self.assertEqual(rebased['history'][-1]['reason'], 'check')
        self.assertEqual(records.compare_baselines(fakes.BASELINE, json.loads((folder / 'baseline_capture.json').read_text())), [])

    def test_capture_refuses_a_running_drive(self):
        class Running(fakes.FakeBench):
            def __init__(self, on_event):
                super().__init__(on_event)
                self.state[2]['running'] = True
        code, folder, result, _ = self.run_scenario(['--scenario', 'baseline-capture', '--reason', 'r', '--prompt', '04'],
                                                    Running)
        self.assertEqual(code, 2)
        self.assertTrue(any('baseline-capture refused' in d for d in result['deviations']))
        self.assertFalse((folder / 'baseline_capture.json').exists())

    def test_persistence_requires_s0_before_board_checks(self):
        argv = ['--scenario', 'comm-persistence', '--image-level', '17', '--firmware', str(self.image),
                '--run-dir', str(Path(self.tmp.name) / '2026-11-19_wb17_test'), '--cases', 'S1', 'P4a']
        errors = io.StringIO()
        with redirect_stderr(errors), self.assertRaises(SystemExit):
            scenarios.arguments(argv)
        self.assertIn('only S0', errors.getvalue())
        planned = scenarios.arguments(argv + ['--plan-only'])
        self.assertEqual(planned.cases, ['S1', 'P4a'])
        self.assertEqual(scenarios.arguments(argv + ['S0']).cases, ['S1', 'P4a', 'S0'])

    def test_existing_run_folder_fails_before_the_port_opens(self):
        folder = Path(self.tmp.name) / '2026-11-19_wb04_taken'
        folder.mkdir()
        args = scenarios.arguments(['--scenario', 'input-map', '--run-dir', str(folder), '--firmware', str(self.image),
                                    '--commit', 'abc'])
        with redirect_stdout(io.StringIO()), self.assertRaises(FileExistsError):
            scenarios.run_folder(args, port_opener=lambda *_: self.fail('port opened'), check_board=lambda port: None)
        self.assertEqual(list(folder.iterdir()), [])

    def test_folder_scenario_arguments(self):
        bad = [['--scenario', 'input-map', '--out', 'x'],
               ['--scenario', 'input-map', '--run-dir', 'build/bench/2026-11-19_wb04_a'],
               ['--scenario', 'quick', '--run-dir', 'build/bench/2026-11-19_wb04_a', '--out', 'x'],
               ['--scenario', 'input-map', '--run-dir', 'build/bench/bad_name', '--firmware', 'f'],
               ['--scenario', 'restore', '--run-dir', 'build/bench/2026-11-19_wb04_a', '--firmware', 'f'],
               ['--scenario', 'y0-map', '--address', '1', '--run-dir', 'build/bench/2026-11-19_wb04_a', '--firmware', 'f',
                '--image-level', '03'],
               ['--scenario', 'input-map', '--expect-refusal', 'relay1', '--outputs', 'mosfet2',
                '--run-dir', 'build/bench/2026-11-19_wb04_a', '--firmware', 'f'],
               ['--scenario', 'baseline-capture', '--run-dir', 'build/bench/2026-11-19_wb04_a', '--firmware', 'f'],
               ['--scenario', 'restore', '--input-facts', 'configure', '--image-level', '03',
                '--run-dir', 'build/bench/2026-11-19_wb04_a', '--firmware', 'f']]
        for argv in bad:
            with self.subTest(argv=argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(argv)


class MappingBench(fakes.FakeBench):
    """Status bits after (default) or before the 0x0040 inversion, per drive."""

    classes = {}

    def __init__(self, on_event, **kwargs):
        super().__init__(on_event, **kwargs)
        self.installs = []

    def _inputs(self, address):
        physical = super()._inputs(address)
        mapping = self.classes.get(address, 'after')
        return physical ^ (self.io(address)[0] & 0xF) if mapping == 'after' else physical

    def _command(self, name, address, host, driver, kwargs):
        if name == 'io-qualification-install':
            self.installs.append(host)
        return super()._command(name, address, host, driver, kwargs)


def mapping_bench(classes=None, **attributes):
    def factory(on_event):
        bench = MappingBench(on_event)
        bench.classes = dict(classes or {})
        for key, value in attributes.items():
            setattr(bench, key, value)
        return bench
    return factory


class StatusMappingScenarioTest(FolderBase):
    """Prompt 05 status-mapping scenario against the bench fake."""

    ARGS = ['--scenario', 'status-mapping', '--image-level', '05']

    def polarity_writes(self, bench, address):
        return [kw['driver_args'][2] for name, kw in bench.calls
                if name == 'io' and kw.get('address') == address and kw['driver_args'][:2] == ('set', 'input-polarity')]

    def test_after_class_on_every_terminal_and_drive(self):
        code, folder, result, bench = self.run_scenario(self.ARGS, mapping_bench())
        self.assertEqual(code, 0, result)
        self.assertEqual(self.verdicts(result), {'M01': {'drive-reported': 'PASS', 'controller-timestamped': 'PASS'},
                                                 'M02': {'drive-reported': 'PASS'}, 'M03': {'drive-reported': 'PASS'},
                                                 'M04': {'read back': 'PASS'}})
        detail = json.loads((folder / 'status_mapping.json').read_text())
        self.assertEqual(set(detail['classes'].values()), {'after'})
        self.assertEqual(len(detail['classes']), 12)
        for a in (1, 2, 4):
            self.assertEqual(bench.io(a), fakes.POWER_UP)
            self.assertEqual(self.polarity_writes(bench, a), ['1', '0', '1', '0', '2', '0', '2', '0', '4', '0', '4', '0',
                                                              '8', '0', '8', '0'])
        # Function 0 inversions state mapping unknown and no fact; PIN inversions the measured class.
        x1 = [h for h in bench.installs if h[1] == 'x1' and h[0] == '2']
        self.assertEqual(x1, [('2', 'x1', '0', '0', 'assign', 'unknown', 'protection-removal'),
                              ('2', 'x1', '0', '1', 'assign', 'unknown'), ('2', 'x1', '0', '0', 'assign', 'unknown'),
                              ('2', 'x1', '15', '0', 'assign', 'unknown', 'triggers-inhibited'),
                              ('2', 'x1', '15', '1', 'assign', 'after', 'triggers-inhibited'),
                              ('2', 'x1', '15', '0', 'assign', 'after', 'triggers-inhibited'),
                              ('2', 'x1', '2', '0', 'assign', 'unknown', 'triggers-inhibited')])
        ons = [kw['host_args'] for name, kw in bench.calls if name == 'bench' and (kw['host_args'] or ())[:1] == ('on',)]
        self.assertEqual(len(ons), 12)
        self.assertTrue(all(h[2] == '2000' for h in ons))

    def test_before_class_is_recorded_as_before(self):
        code, folder, result, _ = self.run_scenario(self.ARGS + ['--terminals', 'x3'],
                                                    mapping_bench({1: 'before', 2: 'before', 4: 'before'}))
        self.assertEqual(code, 0, result)
        detail = json.loads((folder / 'status_mapping.json').read_text())
        self.assertEqual(detail['classes'], {'x3/1': 'before', 'x3/2': 'before', 'x3/4': 'before'})

    def test_contradiction_keeps_no_record_and_restores(self):
        code, folder, result, bench = self.run_scenario(self.ARGS + ['--terminals', 'x3', 'x0'],
                                                        mapping_bench({2: 'before'}))
        self.assertEqual(code, 2)
        verdicts = self.verdicts(result)
        self.assertEqual(verdicts['M02']['drive-reported'], 'FAIL')
        self.assertEqual(verdicts['M04']['read back'], 'PASS')
        for a in (1, 2, 4):
            self.assertEqual(bench.io(a), fakes.POWER_UP)

    def test_uncertain_polarity_write_ends_without_further_writes(self):
        code, folder, result, bench = self.run_scenario(self.ARGS + ['--terminals', 'x3'],
                                                        mapping_bench(fail_write=('io', 0, 8)))
        self.assertEqual(code, 2)
        self.assertEqual([kw['driver_args'] for _, kw in self.sets(bench)], [('set', 'input-polarity', '8')])
        self.assertTrue(any('ambiguous' in d for d in result['deviations']), result['deviations'])
        field = next(f for f in result['restoration']['fields'] if f['key'] == 'io.input-polarity' and f['drive'] == 1)
        self.assertTrue(field['uncertain'])
        self.assertFalse(any(o['active'] for o in bench.outputs.values()))

    def test_an_active_other_input_aborts_before_the_write(self):
        class Stuck(MappingBench):
            def _inputs(self, address):
                return super()._inputs(address) | (2 if address == 4 else 0)
        code, folder, result, bench = self.run_scenario(self.ARGS + ['--terminals', 'x3'], Stuck)
        self.assertEqual(code, 2)
        self.assertEqual(self.sets(bench), [])

    def test_status_mapping_arguments(self):
        for argv in (['--scenario', 'status-mapping', '--run-dir', 'build/bench/2026-11-19_wb05_a', '--firmware', 'f'],
                     ['--scenario', 'status-mapping', '--image-level', '04', '--run-dir', 'build/bench/2026-11-19_wb05_a',
                      '--firmware', 'f'],
                     ['--scenario', 'input-map', '--terminals', 'x3', '--run-dir', 'build/bench/2026-11-19_wb05_a',
                      '--firmware', 'f']):
            with self.subTest(argv=argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(argv)


class MappingHelpersTest(unittest.TestCase):
    def test_status_bit_and_class(self):
        self.assertEqual([records.status_bit(m, p, on) for m in ('after', 'before') for p in (0, 1) for on in (False, True)],
                         [0, 1, 1, 0, 0, 1, 0, 1])
        self.assertEqual([records.classify_mapping(o, n) for o, n in ((1, 0), (0, 1), (0, 0), (1, 1), (None, 1))],
                         ['after', 'before', 'contradiction', 'contradiction', 'contradiction'])
        with self.assertRaises(ValueError):
            records.status_bit('unknown', 1, True)

class TimingBench(MappingBench):
    """Outputs end by their hold timer; the drive reports each input ``delay_ms`` late."""

    delay_ms = 3

    def __init__(self, on_event, **kwargs):
        super().__init__(on_event, **kwargs)
        self.history = []  # (output, on_us, off_us)

    def _tick(self):
        super()._tick()
        for name, o in self.outputs.items():
            if o['active'] and o['due_us'] and self.now_us >= o['due_us']:
                o.update(active=False, off_us=o['due_us'], due_us=0, off_reason='hold_elapsed')

    def _inputs(self, address):
        bits, at = 0, self.now_us - 7000 - self.delay_ms * 1000  # The fake samples 0x0008 7 ms before the reply.
        for name, o in self.outputs.items():
            started = o['on_us'] if o['ons'] else None
            ended = o['off_us'] if not o['active'] else None
            if started is not None and started <= at and (ended is None or ended > at or ended < started):
                bits |= 1 << self.mapping[name]
        return bits ^ (self.io(address)[0] & 0xF)

    def begin(self, name, **kwargs):
        return {'reply': self.command(name, **kwargs)}

    def wait(self, handle, release=False):
        return handle['reply']


class InputTimingScenarioTest(FolderBase):
    ARGS = ['--scenario', 'input-timing', '--image-level', '05', '--address', '1']

    def test_filter_value_run_writes_measures_and_restores(self):
        code, folder, result, bench = self.run_scenario(
            self.ARGS + ['--filter-value', '3', '--delay-trials', '3', '--width-trials', '2', '--widths', '5', '50'],
            TimingBench)
        self.assertEqual(code, 0, result)
        self.assertEqual(self.verdicts(result), {'F01': {'read back': 'PASS'},
                                                 'F02': {'controller-timestamped': 'PASS', 'drive-reported': 'PASS'},
                                                 'F03': {'controller-timestamped': 'PASS', 'drive-reported': 'PASS'}})
        self.assertEqual([kw['driver_args'] for _, kw in self.sets(bench)],
                         [('filters', 'set', 'input-filter', '3'), ('filters', 'set', 'input-filter', '2')])
        self.assertEqual(bench.settings[1]['tuning.filters'][0], 2)
        detail = json.loads((folder / 'input_timing.json').read_text())
        self.assertEqual(detail['delay_summary']['on']['measured'], 3)
        self.assertEqual(set(detail['widths']), {'5', '50'})
        self.assertEqual(detail['widths']['50']['counts']['observed'], 2)
        # The observed drive is read last by every interlock.
        for entry in detail['interlock_rows']:
            self.assertEqual(entry['decision'], 'admit')
        self.assertEqual(bench.debug_mode, 'off')
        ons = [kw['host_args'] for name, kw in bench.calls if name == 'bench' and (kw['host_args'] or ())[:1] == ('on',)]
        self.assertEqual([h[2] for h in ons], ['200'] * 3 + ['5', '5', '50', '50'])

    def test_relay_compare_at_filter_2_writes_nothing(self):
        code, folder, result, bench = self.run_scenario(
            self.ARGS + ['--filter-value', '2', '--delay-trials', '2', '--width-trials', '0', '--compare-relay'],
            TimingBench)
        self.assertEqual(code, 0, result)
        self.assertEqual(self.sets(bench), [])
        detail = json.loads((folder / 'input_timing.json').read_text())
        self.assertEqual(set(detail['relay']), {'relay2', 'mosfet1'})
        self.assertEqual(detail['relay']['relay2']['summary']['observed'], 2)
        self.assertEqual(self.verdicts(result)['F04'], {'controller-timestamped': 'PASS'})

    def test_timing_arguments(self):
        base = ['--scenario', 'input-timing', '--run-dir', 'build/bench/2026-11-19_wb05_a', '--firmware', 'f',
                '--image-level', '05']
        for extra in (['--filter-value', '4'], ['--filter-value', '1000'], ['--filter-value', '3', '--compare-relay'],
                      ['--filter-value', '2', '--poll-depth', '4'], ['--filter-value', '2', '--widths', '0'],
                      ['--filter-value', '2', '--address', '3']):
            with self.subTest(extra=extra), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(base + extra)


class TimingAnalysisTest(unittest.TestCase):
    @staticmethod
    def sample(start, raw):
        return {'address': 1, 'operation_id': start, 'request_start_us': start, 'reply_end_us': start + 8000,
                'uncertainty_us': 0, 'raw_inputs': raw}

    def test_observed_missed_and_indeterminate(self):
        pre = self.sample(0, 0)
        polls = [self.sample(t, 0) for t in range(100500, 200000, 6000)]
        missed = records.timing_trial([pre] + polls, on_us=100000, off_us=130000, bit=8, window_end_us=150000)
        self.assertEqual(missed['class'], 'missed')
        self.assertLess(missed['max_instant_gap_us'], 30000)
        short = records.timing_trial([pre] + polls, on_us=100000, off_us=110000, bit=8, window_end_us=150000)
        self.assertEqual(short['class'], 'indeterminate')  # 14 ms instant gaps are not below a 10 ms pulse.
        polls[1] = self.sample(polls[1]["request_start_us"], 8)
        seen = records.timing_trial([pre] + polls, on_us=100000, off_us=110000, bit=8, window_end_us=150000)
        self.assertEqual(seen['class'], 'observed')
        self.assertEqual(seen['on']['status'], 'measured')
        self.assertEqual(seen['off']['status'], 'measured')
        unknown = records.timing_trial([pre, self.sample(100500, 0), self.sample(106500, 0)], on_us=100000, off_us=130000, bit=8, window_end_us=150000)
        self.assertEqual(unknown['class'], 'indeterminate')

class RecordBench(MappingBench):
    """Record image fake: installs follow the record rules, refusals send no frame."""

    BUS = ('read-state', 'read-identity', 'read-config', 'io', 'tuning', 'segment', 'driver', 'control')

    def __init__(self, on_event, **kwargs):
        super().__init__(on_event, **kwargs)
        self.frames, self.identity_fresh, self.valid = 0, False, {}
        self.debug_mode = 'off'

    def _command(self, name, address, host, driver, kwargs):
        if name == 'useaddr' and address != self.selected:
            self.identity_fresh = False
        if name == 'debug':
            reply = super()._command(name, address, host, driver, kwargs)
            reply['observed'] = self.frames
            return reply
        if name == 'read-identity':
            self.identity_fresh = True
        if name == 'io-qualification-install':
            self.installs.append(host)
            terminal, function, polarity, mapping = host[1], int(host[2]), int(host[3]), host[5]
            index = records.TERMINALS.index(terminal) if terminal in records.TERMINALS else None
            current = (self.io(self.selected)[0] >> index) & 1 if index is not None else 0
            if mapping == 'recorded' and not self.identity_fresh:
                return dict(ok=False, result='mapping_not_recorded', read_first='read identity')
            if mapping in ('before',) and self.identity_fresh:
                return dict(ok=False, result='mapping_contradicts_record')
            if mapping == 'unknown' and function and polarity != current:
                return dict(ok=False, result='qualification_required')
            self.valid[terminal] = (function, polarity)
            return dict(ok=True, result='done')
        if name == 'io' and driver[:2] == ('set', 'input-polarity'):
            value = int(driver[2])
            changed = [t for i, t in enumerate(records.TERMINALS) if ((self.io(address)[0] ^ value) >> i) & 1]
            if any(self.valid.get(t) != (self.io(address)[1 + records.TERMINALS.index(t)],
                                          (value >> records.TERMINALS.index(t)) & 1) for t in changed):
                return dict(ok=False, result='qualification_required', operation_id=0)
        if name == 'tuning' and driver[:3] == ('filters', 'set', 'input-filter') and int(driver[3]) not in \
                (0, 1, 2, 3, 5, 10, 20, 50):  # The committed MEASURED_INPUT_FILTERS.
            return dict(ok=False, result='invalid', operation_id=0)
        if name in self.BUS:
            self.frames += 1
        reply = super()._command(name, address, host, driver, kwargs)
        if name == 'io' and driver[:1] == ('set',):
            self.valid = {}
        return reply


class RecordCasesScenarioTest(FolderBase):
    ARGS = ['--scenario', 'status-mapping', '--image-level', '05', '--mapping-cases', 'record']

    def test_m05_and_n01_against_the_record(self):
        code, folder, result, bench = self.run_scenario(self.ARGS, RecordBench)
        self.assertEqual(code, 0, result)
        self.assertEqual(self.verdicts(result), {'M05': {'sent': 'PASS', 'read back': 'PASS'}, 'N01': {'sent': 'PASS'}})
        detail = json.loads((folder / 'status_record.json').read_text())
        self.assertEqual([r['result'] for r in detail['n01']], ['invalid', 'invalid', 'mapping_not_recorded',
                                                                 'mapping_contradicts_record'])
        self.assertEqual([kw['driver_args'] for _, kw in self.sets(bench)],
                         [('set', 'x3', '17'), ('set', 'input-polarity', '8'), ('set', 'input-polarity', '8'),
                          ('set', 'input-polarity', '0'), ('set', 'x3', '0'), ('filters', 'set', 'input-filter', '4'),
                          ('filters', 'set', 'input-filter', '100')])
        self.assertEqual(bench.io(1), fakes.POWER_UP)
        self.assertIn(('1', 'x3', '17', '1', 'assign', 'recorded', 'triggers-inhibited'), bench.installs)
        self.assertEqual(bench.debug_mode, 'off')


import bench_stop_inputs as stop_inputs  # noqa: E402


def _sample(t_us, motion, inputs=0, speed=0, position=0, address=4):
    """One read-state sample in bench_outputs.state_sample form; request start t_us, reply 25 ms later."""
    words = [(position >> 16) & 0xFFFF, position & 0xFFFF]
    return {'operation_id': t_us, 'address': address, 'motion': motion, 'alarm': 0, 'outputs': 0, 'inputs': inputs,
            'speed': speed, 'position_words': words,
            'windows': {'motion': [t_us, t_us + 25000], 'outputs': [t_us, t_us + 25000], 'feedback': [t_us, t_us + 25000]}}


def _trial(samples, **extra):
    trial = {'on_us': 1_000_000, 'off_us': 1_200_000, 'samples': samples, 'start_us': 0, 'steps': 3000,
             'start_position': 0, 'terminal': {'ok': False}, 'edges': [{'at_us': 1_110_000, 'active': True}],
             'y0': 2, 'function': 5}
    trial.update(extra)
    return trial


class StopInputClassificationTest(unittest.TestCase):
    """Implement 3: every witness, or indeterminate with the missing one named."""

    def recorded(self):
        # Shape of wb07_pilot_s1_f5c: running, X3 seen, stopped short, no further start.
        return [_sample(200_000, 6, speed=60, position=100), _sample(600_000, 6, speed=60, position=500),
                _sample(1_018_000, 6, 8, speed=59, position=900), _sample(1_100_000, 2, 8, speed=49, position=930),
                _sample(1_190_000, 2, 8, speed=4, position=933), _sample(1_300_000, 2, 0, position=933),
                _sample(3_100_000, 2, 0, position=933)]

    def test_recorded_stop_is_input_stopped(self):
        result = stop_inputs.classify(_trial(self.recorded()))
        self.assertEqual(result['class'], 'input-stopped', result['missing'])
        w = result['witnesses']
        self.assertEqual(w['y0_edge_us'], 110_000)
        self.assertEqual(w['stop_bracket_us'], [18_000, 125_000])
        self.assertTrue(w['stopped_short'] and not w['further_start'] and w['input_seen'])

    def test_completion_or_restart_is_never_input_stopped(self):
        done = stop_inputs.classify(_trial(self.recorded(), terminal={'ok': True}))
        self.assertEqual(done['class'], 'indeterminate')
        self.assertIn('the operation reported completion', done['missing'])
        samples = self.recorded() + [_sample(3_200_000, 6, speed=60, position=1000)]
        again = stop_inputs.classify(_trial(samples))
        self.assertTrue(again['witnesses']['further_start'])
        self.assertEqual(stop_inputs.move_verdict([dict(_trial(samples), analysis=again)])[0], 'FAIL')

    def test_velocity_stop_after_its_own_timed_stop_is_indeterminate(self):
        # The input is seen while running; the first stopped sample follows the
        # route's own timed stop (competing end at 1000 ms after the start).
        samples = [_sample(200_000, 4, speed=30), _sample(1_018_000, 4, 8, speed=30), _sample(1_150_000, 4, 8, speed=30),
                   _sample(1_400_000, 0, 0)]
        result = stop_inputs.classify(_trial(samples, steps=None, start_position=None, competing_end_us=1_300_000,
                                             edges=[]))
        self.assertEqual(result['class'], 'indeterminate')
        self.assertIn('the stop is not separated from the competing end condition', result['missing'])
        early = stop_inputs.classify(_trial(samples[:2] + [_sample(1_100_000, 0, 8)], steps=None, start_position=None,
                                            competing_end_us=1_300_000, edges=[]))
        self.assertEqual(early['class'], 'input-stopped', early['missing'])

    def test_stop_first_seen_after_the_safety_stop_is_indeterminate(self):
        result = stop_inputs.classify(_trial(self.recorded(), safety_stop_us=1_050_000))
        self.assertEqual(result['class'], 'indeterminate')
        self.assertIn('first stopped sample after the prepared safety stop', result['missing'])

    def test_missing_witnesses_are_named(self):
        no_motion = stop_inputs.classify(_trial([_sample(1_100_000, 2, 8, position=0), _sample(1_300_000, 2)]))
        self.assertIn('no motion witnessed after the start and before the stimulus', no_motion['missing'])
        unseen = [dict(s, inputs=0) for s in self.recorded()]
        blind = stop_inputs.classify(_trial(unseen, edges=[]))
        self.assertIn('neither the input bit nor a Y0 edge witnessed the stimulus', blind['missing'])
        self.assertEqual(stop_inputs.classify({'samples': []})['missing'], ['source not commanded'])

    def test_short_pulse_that_did_not_stop_the_move(self):
        samples = [_sample(200_000, 6, speed=60, position=100), _sample(1_050_000, 6, speed=60, position=1000),
                   _sample(2_900_000, 6, speed=60, position=2900), _sample(3_200_000, 3, position=3000)]
        result = stop_inputs.classify(_trial(samples, terminal={'ok': True}))
        self.assertEqual(result['class'], 'not stopped')

    def test_group_verdict(self):
        member = lambda **w: {'class': 'input-stopped', 'witnesses': dict({'stopped_short': True, 'further_start': False,
                                                                           'reported_complete': False, 'travel': 1300}, **w),
                              'missing': []}
        trial = {'index': 1, 'on_us': 1, 'starts_after_on': 0, 'members': [{'address': a, 'state': 'failed'} for a in (1, 2, 4)],
                 'per_member': {a: member() for a in (1, 2, 4)}}
        self.assertEqual(stop_inputs.group_verdict([trial]), ('PASS', None))
        self.assertEqual(stop_inputs.group_verdict([dict(trial, starts_after_on=1)])[0], 'FAIL')
        restart = dict(trial, per_member={1: member(further_start=True), 2: member(), 4: member()})
        self.assertEqual(stop_inputs.group_verdict([restart])[0], 'FAIL')
        refused = {'index': 1, 'interlock_refused': 'read operation IDs are not consecutive'}
        self.assertEqual(stop_inputs.group_verdict([refused])[0], 'indeterminate')


class StopInputsPlanTest(unittest.TestCase):
    def test_o8_summary_requires_both_verdicts_and_cleanup(self):
        run = scenarios._Run({'cases': [dict(id='O8', required=True,
                              required_levels=['controller-timestamped', 'drive-reported'])]}, Mock())
        run.verdict('O8', 'controller-timestamped', 'PASS')
        self.assertFalse(run.workload_verified())
        run.verdict('O8', 'drive-reported', 'indeterminate')
        self.assertFalse(run.workload_verified())
        run.verdict('O8', 'drive-reported', 'PASS')
        self.assertTrue(run.workload_verified())
        run.hold_selection = True
        self.assertFalse(run.workload_verified())

    def test_trial_stop_failure_prevents_cleanup_replay(self):
        for module, case in ((scenarios.bench_out, 'O8'), (scenarios.bench_stop, 'R2d')):
            for failed in (probe.BenchError('lost reply'), dict(ok=True, execution='unknown', outcome='observed'),
                           dict(ok=True, execution='acknowledged', outcome='observation_limit')):
                console = Mock()
                console.command.side_effect = [failed]
                live = module.Live(console, Mock(), {}, Mock(case=case), {}, 5)
                with self.assertRaises(probe.BenchError):
                    live.call('stop', stop_policy='fast', address=4)
                self.assertTrue(live.stop_unconfirmed)
                with self.assertRaises(probe.BenchError):
                    live.call('stop', stop_policy='fast', address=4)
                console.command.assert_called_once()

    def test_output_cleanup_waits_for_stable_position_without_another_stop(self):
        stop = dict(ok=True, execution='acknowledged', outcome='observed')
        def state(speed, position, released=False):
            return dict(ok=True, state_blocks=[
                dict(block=0, running=False, raw_alarm=0, alarm_flag=False, released=released, enabled=not released),
                dict(block=2, raw_speed=speed, pair_known=False, raw_position=0, position_words=[0, position])])
        for released in (True, False):
            console, run = Mock(clock=lambda: 0), Mock(hold_selection=False)
            live = scenarios.bench_out.Live(console, run, {}, Mock(case='O8'), {}, 5)
            reads = [state(10, 30), state(0, 31, released), state(0, 32, released), state(0, 32, released)]
            console.command.side_effect = [stop, *reads] + ([stop, state(0, 34), state(0, 34)] if released else [])
            with patch.object(scenarios.time, 'sleep'):
                scenarios._outputs_restore(console, live, run, {'steps': []}, 5)
            self.assertFalse(run.hold_selection)
            self.assertEqual([c.args[0] for c in console.command.call_args_list],
                             ['stop'] + ['read-state'] * 4 + (['enable', 'read-state', 'read-state'] if released else []))

    def test_output_cleanup_cannot_replay_lost_enable_or_clear(self):
        for name in ('enable', 'alarm-clear'):
            console, run = Mock(), Mock(hold_selection=False)
            live = scenarios.bench_out.Live(console, run, {}, Mock(case='O8'), {}, 5)
            console.command.side_effect = [dict(ok=False, execution='unknown'),
                                           dict(ok=True, execution='acknowledged', outcome='observed')]
            with self.assertRaises(probe.BenchError):
                live.checked(name, address=4)
            with self.assertRaises(probe.BenchError):
                scenarios._outputs_restore(console, live, run, {'steps': []}, 5)
            self.assertTrue(run.hold_selection)
            self.assertEqual([c.args[0] for c in console.command.call_args_list], [name, 'stop'])

    def test_standstill_compares_both_feedback_words_even_without_word_order(self):
        def state(words):
            return dict(ok=True, state_blocks=[
                dict(block=0, running=False, raw_alarm=0, alarm_flag=False),
                dict(block=2, raw_speed=0, pair_known=False, raw_position=0, position_words=words)])
        for words in ([1, 0], [0, 1], None, [0], [0, False], [0, 65536]):
            console = Mock(clock=lambda: 0)
            console.command.side_effect = [state([0, 0]), state(words)]
            with self.assertRaises(probe.BenchError, msg=words):
                probe.observe_stopped(console, address=4, timeout_s=5, stable=True, attempts=2)

    def args(self, *extra):
        return scenarios.arguments(['--scenario', 'stop-inputs', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--address', '4', '--image-level', '07', *extra])

    def test_plan_restores_x3_y0_and_profile_per_drive(self):
        baseline = scenarios.records.load_baseline(scenarios.records.DEFAULT_BASELINE)
        args = self.args('--case', 'S1', '--function', '5')
        plan = scenarios.folder_plan(args, baseline)
        steps = [(s['drive'], s['key'], s['write']['text']) for s in plan['restoration_plan']['steps']]
        self.assertEqual(steps, [(4, 'io.x3', 'io set x3 0 4'), (4, 'io.y0', 'io set y0 0 4'),
                                 (4, 'profile.acceleration', 'motion-profile stage 100 100 60 0 5000 0 4')])
        self.assertEqual(plan['restoration_plan']['steps'][0]['facts'], {'x3': ['triggers-inhibited', 'protection-removal']})
        group = scenarios.folder_plan(self.args('--case', 'G1', '--function', '6', '--leave-profile'), baseline)
        self.assertEqual(sorted({s['drive'] for s in group['restoration_plan']['steps'] if s['key'] == 'io.x3'}), [1, 2, 4])
        self.assertFalse(any(s['key'].startswith('profile.') for s in group['restoration_plan']['steps']))
        self.assertEqual(len(group['left_changed']), 12)
        self.assertTrue(all(e['storage'] == 'RAM' and e['reason'] for e in group['left_changed']))
        velocity = scenarios.folder_plan(self.args('--case', 'S3', '--function', '6'), baseline)
        self.assertIn('snapshot', [s['route'] for s in velocity['restoration_plan']['steps']])

    def test_snapshot_window_maps_per_field(self):
        # A restored window is split into its fields, so a scalar baseline
        # (jog.speed 120) is compared with its own word, not the whole window.
        self.assertEqual(scenarios.window_values('velocity', [120, 100, 100]),
                         {'jog.speed': 120, 'jog.acceleration': 100, 'jog.deceleration': 100})
        self.assertEqual(scenarios.window_values('home', [35, 60, 30, 100, 0, 0]),
                         {'homing.method': 35, 'homing.search-speed': 60, 'homing.return-speed': 30,
                          'homing.ramp': 100, 'homing.offset': [0, 0]})
        self.assertEqual(scenarios.window_values('home', None), {})

    def test_output_cleanup_requires_observed_stop(self):
        console, run = Mock(), Mock()
        console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observation_limit')
        with self.assertRaises(probe.BenchError):
            scenarios._outputs_restore(console, Mock(stop_unconfirmed=False), run, {}, 5)
        self.assertTrue(run.hold_selection)
        self.assertEqual(console.command.call_count, 1)

    def test_input_reconciliation_latches_failed_stop(self):
        live = Mock()
        live.call.return_value = dict(ok=False, execution='unknown')
        with self.assertRaises(probe.BenchError):
            scenarios.bench_stop.reconcile(live, [4])
        self.assertTrue(live.stop_unconfirmed)
        live.call.assert_called_once_with('stop', stop_policy='fast', address=4)

    def test_switch_h13_abort_plan_disables_before_pair_restores(self):
        args = Mock(scenario='switch', address=4, cases=['H13'], auxiliary=9, search=16, return_speed=12,
                    budget_gap_ms=180, budget_decision_ms=700, image_level='21')
        _, plan, _, _, _, _ = scenarios._switch_plan(args, scenarios.records.load_baseline(), scenarios._facts(args))
        self.assertTrue(plan['admissible'], plan['refused'])
        steps = scenarios.snapshot_steps_first(plan)['steps']
        self.assertEqual(steps[0]['snapshot'], 'home')
        keys = [step['key'] for step in steps]
        for key in ('drive.positive-limit', 'drive.negative-limit'):
            self.assertLess(keys.index('drive.soft-limit'), keys.index(key))

    def test_h13_must_run_last_and_start_with_baseline_limits(self):
        argv = ['--scenario', 'switch', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                '--address', '4', '--image-level', '21', '--search', '16', '--return-speed', '12',
                '--budget-gap-ms', '180', '--budget-decision-ms', '700', '--cases']
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            scenarios.arguments(argv + ['H13', 'H7'])
        args = scenarios.arguments(argv + ['H7', 'H13'])
        baseline = scenarios.records.load_baseline()
        run = scenarios._Run(scenarios.folder_plan(args, baseline), Mock())
        with patch.object(scenarios, '_preflight'), patch.object(scenarios.records, 'read_drive', return_value={}), \
                patch.object(scenarios.records, 'check_declarations', return_value=dict(verdict='PASS')), \
                patch.object(scenarios.records, 'diff_fields', return_value=[]), \
                patch.object(scenarios, '_pin_action_profile') as pin, \
                patch.object(scenarios.records, 'readback', side_effect=[(0, {}), ([0, 1], {})]), \
                patch.object(scenarios.bench_sw, 'run_cases') as start, patch.object(scenarios, '_stop_restore') as restore:
            with self.assertRaisesRegex(probe.BenchError, 'baseline limits'):
                scenarios._switch(Mock(), args, {}, run, baseline)
        pin.assert_called_once()
        start.assert_not_called()
        restore.assert_not_called()

    def test_switch_lost_auxiliary_zero_is_not_replayed_as_restore(self):
        args = Mock(scenario='switch', address=1, cases=['H9'], auxiliary=9, choices=[11, 0],
                    search=16, return_speed=12, budget_gap_ms=180, budget_decision_ms=700, image_level='21')
        baseline = scenarios.records.load_baseline()
        facts = scenarios._facts(args)
        _, plan, *_ = scenarios._switch_plan(args, baseline, facts)
        plan['steps'] = [s for s in plan['steps'] if s['key'] == 'homing.auxiliary']
        live = scenarios.bench_sw.Live(Mock(), Mock(), baseline, args, facts, 5, 1)
        live.console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed',
                                                 homing_parameters=dict(raw_auxiliary=11))
        with patch.object(scenarios.records, 'use_drive'), patch.object(scenarios.records, 'enabled_idle'), \
                patch.object(scenarios.records, 'readback', return_value=(11, {})), \
                patch.object(scenarios.records, 'apply_write', return_value=dict(
                    written=False, uncertain=True, reply={}, result={})) as write:
            with self.assertRaises(probe.BenchError):
                scenarios.bench_sw.ensure_auxiliary(live, 0)
            results = scenarios._stop_restore(live.console, live, live.run, plan, 5, owner=1)
        write.assert_called_once()
        self.assertTrue(live.run.hold_selection and results[0]['uncertain'])
        self.assertFalse(results[0]['restored'])

    def test_h13_requires_confirmed_disable_before_restoring_pairs(self):
        args = Mock(scenario='switch', address=4, cases=['H13'], auxiliary=9, search=16, return_speed=12,
                    budget_gap_ms=180, budget_decision_ms=700, image_level='21')
        _, plan, *_ = scenarios._switch_plan(args, scenarios.records.load_baseline(), scenarios._facts(args))
        plan['steps'] = [s for s in plan['steps'] if s['key'].startswith('drive.')]
        for before, outcome, expected in (
                (None, dict(written=True, uncertain=False), []),
                (1, probe.BenchError('refused'), ['drive.soft-limit']),
                (1, dict(written=False, uncertain=False), ['drive.soft-limit']),
                (1, dict(written=False, uncertain=True), ['drive.soft-limit']),
                (0, dict(written=True, uncertain=False), ['drive.positive-limit', 'drive.negative-limit'])):
            def readback(console, step, **kwargs):
                if step['key'] == 'drive.soft-limit':
                    return before, {}
                return ([0, 0] if step['key'] in written else [0, 500]), {}
            written = []
            def apply(console, step, **kwargs):
                written.append(step['key'])
                if isinstance(outcome, Exception):
                    raise outcome
                return outcome
            with patch.object(scenarios.records, 'use_drive'), patch.object(scenarios.records, 'readback', readback), \
                    patch.object(scenarios.records, 'apply_write', apply):
                results = scenarios.records.restore(Mock(), plan)
            self.assertEqual(written, expected)
            self.assertEqual(all(r['restored'] for r in results), before == 0)

    def test_switch_drift_does_not_run_restoration(self):
        baseline = scenarios.records.load_baseline()
        args = Mock(address=1, timeout=5, cases=['H8', 'H9'], choices=[6, 9], auxiliary=9, search=16,
                    return_speed=12, budget_gap_ms=180, budget_decision_ms=700, image_level='21')
        _, _, cases, _, bounds, _ = scenarios._switch_plan(args, baseline, {})
        self.assertEqual(bounds['auxiliary_trials']['H9'], dict(choices=[6, 9], offsets=[2000, -2000]))
        run = scenarios._Run(dict(cases=cases, facts={}, restoration_plan=dict(admissible=True), case_writes=[]), Mock())
        console = Mock(synchronized=True)
        home = dict(raw_method=24, raw_search_speed=120, raw_return_speed=60, raw_ramp_time=100,
                    raw_offset_words=[0, 0], raw_auxiliary=7)
        console.command.return_value = dict(ok=True, operation_id=7, homing_parameters=home)
        with patch.object(scenarios, '_preflight'), patch.object(scenarios.records, 'read_drive', return_value={}), \
                patch.object(scenarios.records, 'check_declarations', return_value=dict(verdict='PASS')), \
                patch.object(scenarios.records, 'diff_fields', side_effect=[[], scenarios.records.diff_fields(
                    baseline, {1: {'home': home}}, ('home',))]), patch.object(scenarios.records, 'use_drive'), \
                patch.object(scenarios.records, 'check_input_agreement', return_value=dict(verdict='PASS')), \
                patch.object(scenarios, '_stop_restore') as restore:
            scenarios._switch(console, args, {}, run, baseline)
        restore.assert_not_called()
        self.assertEqual(run.fields[1, 'homing.auxiliary', None]['ending'], 7)
        self.assertFalse(run.fields[1, 'homing.auxiliary', None]['restored'])
        self.assertEqual(run.cases['H8']['verdicts']['drive-reported'], 'NOT RUN')

    def test_switch_stop_loss_blocks_cleanup_writes(self):
        live = scenarios.bench_sw.Live(Mock(), Mock(), {}, Mock(), {}, 5, 1)
        live.console.command.return_value = dict(ok=False, execution='unknown')
        with self.assertRaises(probe.BenchError):
            live.call('stop', stop_policy='fast', address=1)
        self.assertTrue(live.stop_unconfirmed)
        with self.assertRaises(probe.BenchError):
            scenarios._stop_restore(live.console, live, live.run, {}, 5, owner=1)
        self.assertTrue(live.run.hold_selection)
        self.assertEqual(live.console.command.call_count, 1)

    def test_switch_abort_restores_pinned_home_before_selection_change(self):
        live = scenarios.bench_sw.Live(Mock(), Mock(), {}, Mock(), {}, 5, 1)
        snap = dict(operation_id=7, address=1, words=[35, 60, 30, 100, 0, 0])
        live.snapshots['home'] = snap
        live.console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        live.call('stop', stop_policy='fast', address=1)
        idle = dict(state_blocks=[dict(block=0, released=False, enabled=True)])
        with patch.object(probe, 'observe_stopped', return_value=idle) as read, \
                patch.object(scenarios.records, 'restore', side_effect=probe.BenchError('lost ACK')) as restore:
            with self.assertRaisesRegex(probe.BenchError, 'lost ACK'):
                scenarios._stop_restore(live.console, live, live.run, dict(steps=[
                    dict(route='setter'), dict(route='snapshot', snapshot='home')]), 5, owner=1)
            self.assertEqual([call.kwargs['address'] for call in read.call_args_list], [1, 2, 4])
            self.assertTrue(all(call.kwargs['stable'] for call in read.call_args_list))
            self.assertIs(restore.call_args.kwargs['snapshots']['home'], snap)
            self.assertEqual(restore.call_args.args[1]['steps'][0]['snapshot'], 'home')
            self.assertTrue(live.run.hold_selection)
            self.assertFalse(any(c.args[0] == 'useaddr' for c in live.console.command.call_args_list))

    def test_action_restore_keeps_first_read_on_abort(self):
        live = scenarios.bench_stop.Live(Mock(), Mock(), {}, Mock(case='R2d'), {}, 5)
        original = [30, 100, 100, 60, 0, 5000]
        changed = original[:-1] + [1000]
        profile = dict(original=original, current=original, address=4)
        stage = dict(command='motion-profile-stage', kwargs=dict(host_args=['100', '100', '60', '0', '5000', '0', '4']))
        plan = dict(steps=[dict(write=stage, drive=4)])
        run = Mock()
        live.console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        idle = dict(state_blocks=[dict(block=0, released=False, enabled=True)])
        with patch.object(scenarios.records, 'use_drive'), patch.object(probe, 'observe_stopped', return_value=idle), \
                patch.object(scenarios.motion, 'profile_snapshot', return_value=profile) as read, \
                patch.object(scenarios.records, 'restore', return_value=[]) as restore:
            scenarios._pin_action_profile(live, plan)
            live.snapshots['profile'] = dict(original=changed, current=changed)
            read.return_value = dict(original=changed, current=changed, address=4)
            with self.assertRaises(probe.BenchError):
                scenarios._stop_restore(live.console, live, run, plan, 5)
            self.assertTrue(run.hold_selection)
            restore.assert_called_once()
            self.assertEqual(live.snapshots['action_profile']['original'], original)
            with self.assertRaises(probe.BenchError):
                scenarios._pin_action_profile(live, plan)

    def test_output_refresh_cannot_replace_the_original_or_fall_back(self):
        import bench_motion
        words = [29, 100, 100, 60, 0, 0]
        pin = dict(id=1, address=4, binding_generation=2, serial_generation=3, original=words,
                   current=words, saved=True, configuration_generation=5, closure_qualified=True, session_ok=True)
        for result in (probe.BenchError('lost read'), dict(pin, binding_generation=3),
                       dict(pin, original=words[:-1] + [10]), dict(pin, serial_generation=4)):
            with self.subTest(result=result):
                console, run = Mock(), Mock(hold_selection=False)
                console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
                live = scenarios.bench_out.Live(console, run, {}, Mock(case='O7'), {}, 5)
                live.snapshots['profile'] = pin
                with patch.object(bench_motion, 'profile_snapshot', side_effect=[result, pin]) as read:
                    with self.assertRaises(probe.BenchError):
                        scenarios.bench_out.profile_refresh(live)
                    read.assert_called_once()
                console.command.assert_not_called()
                with patch.object(scenarios.records, 'enabled_idle') as enable, \
                        patch.object(scenarios.records, 'restore') as restore, self.assertRaises(probe.BenchError):
                    scenarios._outputs_restore(console, live, run, {'steps': [{'key': 'profile.target'}]}, 5)
                self.assertTrue(run.hold_selection)
                self.assertEqual(console.command.call_args.args[0], 'stop')
                enable.assert_not_called()
                restore.assert_not_called()

    def test_output_cleanup_rechecks_the_pin_before_one_inverse(self):
        import bench_motion
        words = [29, 100, 100, 60, 0, 0]
        pin = dict(id=1, address=4, binding_generation=2, serial_generation=3, original=words,
                   current=words, saved=True, configuration_generation=5, closure_qualified=True, session_ok=True)
        plan = dict(steps=[dict(key='profile.target', write=dict(command='motion-profile-stage'))])
        for changed in (True, False):
            console, run = Mock(), Mock(hold_selection=False)
            console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
            live = scenarios.bench_out.Live(console, run, scenarios.records.load_baseline(), Mock(case='O7'), {}, 5)
            live.baseline['drives']['4']['reads']['motion-profile']['raw'] = words
            refresh = dict(pin, id=2, binding_generation=9 if changed else 2, current=words[:-1] + [200])
            with patch.object(bench_motion, 'profile_snapshot', side_effect=[pin, refresh]), \
                    patch.object(bench_motion, 'restore_profile', return_value=dict(pin, id=3, restored=True)) as inverse, \
                    patch.object(scenarios.records, 'enabled_idle'), \
                    patch.object(scenarios.records, 'restore', return_value=[]) as fields:
                live.snapshots['profile'] = scenarios.bench_out._profile(live, 'read')
                if changed:
                    with self.assertRaises(probe.BenchError):
                        scenarios._outputs_restore(console, live, run, plan, 5)
                    inverse.assert_not_called()
                    fields.assert_not_called()
                    self.assertTrue(run.hold_selection)
                else:
                    scenarios._outputs_restore(console, live, run, plan, 5)
                    inverse.assert_called_once()
                    self.assertTrue(fields.call_args.args[1]['steps'][0]['verify_only'])
                    self.assertEqual(fields.call_args.kwargs['binding'], (4, 2, 3))

    def test_output_setup_abort_cannot_stage_a_profile_without_a_pin(self):
        console, run = Mock(), Mock(hold_selection=False)
        console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        live = scenarios.bench_out.Live(console, run, {}, Mock(case='O4'), {}, 5)
        plan = dict(steps=[dict(key='profile.target', write=dict(command='motion-profile-stage'))])
        with patch.object(scenarios.records, 'enabled_idle'), patch.object(scenarios.records, 'restore', return_value=[]) as fields:
            scenarios._outputs_restore(console, live, run, plan, 5)
        self.assertTrue(fields.call_args.args[1]['steps'][0].get('verify_only'))

    def test_failed_output_profile_restore_does_not_fall_through_to_another_write(self):
        console, run = Mock(), Mock(hold_selection=False)
        live = scenarios.bench_out.Live(console, run, {}, Mock(case='O4'), {}, 5)
        pin = dict(binding_generation=2, serial_generation=3, original=[29, 100, 100, 60, 0, 0])
        live.snapshots['profile'] = pin
        refresh = dict(pin, current=[29, 100, 100, 60, 0, 200])
        console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        with patch.object(scenarios.records, 'enabled_idle'), patch.object(scenarios.records, 'restore') as restore, \
                patch.object(scenarios.bench_out, '_profile', side_effect=[refresh, probe.BenchError('lost reply')]) as profile, \
                self.assertRaises(probe.BenchError):
            scenarios._outputs_restore(console, live, run, {'steps': [{'key': 'profile.target'}]}, 5)
        self.assertEqual([call.args[1] for call in profile.call_args_list], ['read', 'restore'])
        self.assertTrue(run.hold_selection)
        restore.assert_not_called()

    def test_outputs_restore_splits_the_home_window(self):
        # 15 December O7h: each homing field took the whole window as its ending,
        # so homing.method (baseline 24) read as [24, 120, ...] and failed the session check.
        words = [24, 120, 60, 100, 0, 0]
        base = scenarios.window_values('home', words)
        fields = {}

        class Run:
            deviations = []

            def field(self, entry, **kw):
                fields[entry['key']] = kw
        console = Mock()
        live = scenarios.bench_out.Live(console, Run(), {}, Mock(case='O7'), {}, 1)
        live.snapshots['home'] = {'operation_id': 3, 'address': 4}
        console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        result = {'key': 'home.window', 'drive': 4, 'index': None, 'baseline': words, 'ending': words,
                  'restored': True, 'uncertain': False, 'reason': None}
        with patch.object(probe, 'observe_stopped', return_value=dict(state_blocks=[
                dict(block=0, released=False, enabled=True)])), \
                patch.object(scenarios.records, 'restore', return_value=[result]), \
                patch.object(scenarios.records, 'baseline_field', side_effect=lambda b, a, key: {'value': base[key]}):
            scenarios._outputs_restore(console, live, Run(), {'steps': [{'key': 'homing.method'}]}, 1.0)
        self.assertEqual({k: v['ending'] for k, v in fields.items()}, base)
        self.assertTrue(all(v['ending'] == v['baseline'] for v in fields.values()))

    def test_arguments_are_bounded_per_case(self):
        for bad in (['--case', 'S1', '--function', '4'], ['--case', 'S8', '--function', '5'],
                    ['--case', 'S1', '--function', '5', '--leave-profile'], ['--case', 'S7', '--function', '5'],
                    ['--case', 'S1', '--function', '5', '--sub', 'a'], ['--case', 'X9', '--function', '5']):
            with self.subTest(bad=bad), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(*bad)
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            scenarios.arguments(['--scenario', 'stop-inputs', '--firmware', 'x', '--plan-only', '--case', 'S1',
                                 '--function', '5', '--image-level', '06'])
        self.assertEqual(self.args('--case', 'S8', '--function', '5', '--deceleration', '1000',
                                   '--stimulus', 'stop fast').repetitions, 5)


class InputStartPlanTest(unittest.TestCase):
    """Wired bench 08: the input-start scenario's plan and bounds (no port)."""

    def args(self, *extra):
        return scenarios.arguments(['--scenario', 'input-start', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--address', '4', *extra])

    def test_plan_names_the_route_write_and_restoration(self):
        args = self.args('--change', '4', 'io.x3', '7', '--assign-facts', 'x3', 'triggers-inhibited', '--image-level', '08')
        plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))
        self.assertEqual([c['id'] for c in plan['cases']], ['input-start'])
        self.assertEqual(plan['cases'][0]['required_levels'], ['local', 'controller-timestamped', 'drive-reported'])
        self.assertEqual(plan['write_list'], [{'drive': 4, 'key': 'io.x3', 'index': None, 'candidate': 7}])
        self.assertTrue(plan['restoration_plan']['admissible'])
        self.assertEqual([s['key'] for s in plan['restoration_plan']['steps']], ['io.x3'])
        self.assertEqual(plan['terminals'], ['x3'])
        self.assertIn('arm trigger ID mosfet2 200', plan['commands'])
        self.assertEqual(plan['bounds']['window_ms'], 10000)

    def test_bounds_and_mismatches_refuse_before_the_port(self):
        for bad in (('--width-ms', '19'), ('--width-ms', '5001'), ('--poll-ms', '501'), ('--window-ms', '99'),
                    ('--trigger-output', 'mosfet1'), ('--rpm', '0'),
                    ('--change', '2', 'io.x3', '7', '--assign-facts', 'x3', 'triggers-inhibited', '--image-level', '08'),
                    ('--change', '4', 'io.x2', '7', '--assign-facts', 'x2', 'triggers-inhibited', '--image-level', '08'),
                    ('--change', '4', 'io.x3', '7', '--assign-facts', 'x3', 'triggers-inhibited')):
            with self.subTest(bad=bad), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(*bad)
        self.assertEqual(self.args('--start-terminal', 'x0', '--trigger-output', 'mosfet1').start_terminal, 'x0')


# --------------------------------------------------------------------------
# Wired bench 09: input-started and serially interrupted moves

import bench_input_starts as starts  # noqa: E402


class ProfileConsole:
    """Records commands; a motion-profile read answers settled, as the firmware does."""

    def __init__(self):
        self.calls = []

    def clock(self):
        return 0.0

    def sleep(self, _):
        pass

    def command(self, name, **kwargs):
        self.calls.append((name, kwargs.get('host_args') or kwargs.get('driver_args')))
        reply = {'ok': True, 'operation_id': len(self.calls)}
        if name == 'wiring':
            reply.update(address=4, target=4, result='done')
        if name == 'driver':
            reply['observation'] = {'raw': [0, 1000, 0, 0, 0, 0, 1]}
        if name == 'motion-profile':
            reply.update(pending=False, session_ok=True, original=[30, 100, 100, 60, 0, 5000],
                         current=[30, 100, 100, 60, 0, 5000], error='none')
        return reply


class ReferenceReadsTest(unittest.TestCase):
    """Wired bench 09 deviation 1: the fresh sequence keeps the profile session open."""

    def test_documented_order_without_a_forget_after_the_profile_read(self):
        console = ProfileConsole()
        out = starts.reference_reads(console, 4, 5.0)
        names = [(n, a[0] if a else None) for n, a in console.calls if n != 'wiring']
        self.assertEqual(names, [('read-config', None), ('driver', 'read'), ('motion-profile', 'forget'),
                                 ('motion-profile', 'read'), ('read-state', None)])
        self.assertNotIn('relation', out)
        read = names.index(('motion-profile', 'read'))
        self.assertNotIn(('motion-profile', 'forget'), names[read:])
        self.assertEqual(out['motion-profile'], [30, 100, 100, 60, 0, 5000])
        self.assertEqual(out['driver']['raw'][6], 1)

    def test_the_baseline_read_helper_forgets_its_session(self):
        # The cause: records.read_group reads and then forgets the profile session.
        console = ProfileConsole()
        scenarios.records.read_group(console, 4, 'motion-profile')
        self.assertEqual([a[0] for n, a in console.calls if n == 'motion-profile'], ['read', 'forget'])


def _result(change, expected, outcome='attributed', further='not_excluded', start=-10000, end=50000, on=1_000_000):
    return {'known': True, 'outcome': outcome, 'missing': [] if outcome == 'attributed' else ['spacing'],
            'further': further, 'completion': 'finite_stopped', 'running_observed': True, 'change_observed': True,
            'change_start_us': on + start, 'change_end_us': on + end, 'position_change': change,
            'expected_known': True, 'expected_change': expected, 'position_matches': change == expected,
            'samples': 40, 'lost_samples': 0, 'late_samples': 0,
            'spacing_us': {'min': 50000, 'median': 51000, 'max': 52000, 'count': 38}, 'stop_id': 0,
            'stopped_after_stop': False}


def _session(results, on=1_000_000, off=1_050_000, rows=None):
    return {'operation_id': 300, 'phase': 'done', 'error': 'none',
            'source': {'state': 'hold_elapsed', 'on_us': on, 'off_us': off},
            'isolation': {'admitted': True, 'rows': rows or [{'address': a, 'row': 'M'} for a in results]},
            'capacity': {'debug_overwrites': 0, 'aux1_overwrites': 0, 'stop_service_delay_max_us': 0},
            'members': [{'address': a, 'result': r} for a, r in results.items()]}


class InputStartAnalysisTest(unittest.TestCase):
    def test_start_delay_brackets_and_endpoint_error(self):
        edges = [{'at_us': 1_013_381, 'active': False}, {'at_us': 3_100_000, 'active': True}]
        a = starts.start_trial(_session({4: _result(1999, 2000), 1: _result(2000, 2000)}), edges)
        self.assertEqual(a['d_us'], 13381)
        self.assertEqual(a['members'][4]['bracket_us'], [-10000, 50000])
        self.assertEqual(a['members'][4]['endpoint_error'], -1)
        self.assertEqual(a['members'][1]['endpoint_error'], 0)
        self.assertEqual((a['y0_on_during_hold'], a['y0_on_after_release']), (1, 0))

    def test_no_edge_within_a_second_leaves_d_unknown(self):
        a = starts.start_trial(_session({4: _result(500, 500)}), [{'at_us': 2_100_000, 'active': False}])
        self.assertIsNone(a['d_us'])

    def test_verdicts_split_attribution_and_exact_endpoint(self):
        edges = [{'at_us': 1_014_000, 'active': False}]
        exact = [{'index': 1, 'analysis': starts.start_trial(_session({4: _result(500, 500)}), edges)}]
        self.assertEqual(starts.start_verdicts(exact, [4]),
                         {'controller-timestamped': ('PASS', None), 'drive-reported': ('PASS', None)})
        off = [{'index': 1, 'analysis': starts.start_trial(_session({4: _result(499, 500)}), edges)}]
        v = starts.start_verdicts(off, [4])
        self.assertEqual(v['controller-timestamped'][0], 'PASS')
        self.assertEqual(v['drive-reported'][0], 'FAIL')
        self.assertIn('no tolerance', v['drive-reported'][1])

    def test_second_start_fails_and_a_missing_witness_is_indeterminate(self):
        edges = [{'at_us': 1_014_000, 'active': False}]
        second = [{'index': 1, 'analysis': starts.start_trial(_session({4: _result(1000, 500, 'second_start', 'seen')}),
                                                              edges)}]
        self.assertEqual(starts.start_verdicts(second, [4])['drive-reported'][0], 'FAIL')
        open_ = [{'index': 1, 'analysis': starts.start_trial(_session({4: _result(500, 500, 'indeterminate')}), edges)}]
        self.assertEqual(starts.start_verdicts(open_, [4])['controller-timestamped'][0], 'indeterminate')
        self.assertEqual(starts.start_verdicts([], [4])['drive-reported'][0], 'NOT RUN')

    def test_shared_spread_bounds_from_member_brackets(self):
        a = starts.start_trial(_session({1: _result(2000, 2000, start=1442, end=63104),
                                         2: _result(2000, 2000, start=-30711, end=30243),
                                         4: _result(2000, 2000, start=-10728, end=48517)}), [])
        self.assertEqual(starts.spread(a), {'lower_us': 0, 'upper_us': 63104 + 30711})
        summary = starts.summarize_starts([{'analysis': a}])
        self.assertEqual(summary['members']['1']['endpoint_errors'], {'0': 1})
        self.assertAlmostEqual(summary['spread_upper_ms']['max'], 93.815)

    def test_width_table_and_floor(self):
        trials = []
        for width, starts_seen in ((5, (0, 0, 0)), (10, (1, 0, 1)), (12, (1, 1, 1)), (15, (1, 1, 1)), (20, (1, 1, 1))):
            for n in starts_seen:
                trials.append({'width_ms': width, 'count': {'starts': n, 'position_change': 200 * n}})
        table = starts.width_table(trials)
        self.assertEqual(table['reliable_floor_ms'], 12)
        self.assertEqual({k: v for k, v in table['widths']['10'].items() if k != 'changes'},
                         {'trials': 3, 'single': 2, 'none': 1, 'multiple': 0, 'unclear': 0})
        trials.append({'width_ms': 30, 'count': {'starts': 2}})
        self.assertIsNone(starts.width_table(trials)['reliable_floor_ms'])

    def test_count_starts_from_running_episodes_and_y0_edges(self):
        samples = [_sample(0, 0, position=100), _sample(50_000, 4, position=150), _sample(100_000, 4, position=250),
                   _sample(150_000, 1, position=301)]
        # Recorded A3 shape: one episode, one Y0 edge, feedback +201 for a +200 start.
        self.assertEqual(starts.count_starts(samples, 100, 301, 200, 1),
                         {'running_episodes': 1, 'y0_edges': 1, 'position_change': 201, 'starts': 1})
        self.assertIsNone(starts.count_starts(samples, 100, 301, 200, 2)['starts'])  # Edge and samples disagree.
        quiet = [_sample(0, 1, position=100), _sample(50_000, 1, position=300)]
        self.assertIsNone(starts.count_starts(quiet, 100, 300, 200, 0)['starts'])  # Moved with no witness.
        self.assertEqual(starts.count_starts(quiet[:1], 100, 100, 200, 0)['starts'], 0)

    def test_stop_classification_needs_every_witness(self):
        base = {'analysis': starts.start_trial(_session({4: _result(1450, 3000)}), [{'at_us': 1_014_000, 'active': False}]),
                'moving_witness': {4: 'running_sample'}, 'edges': [{'at_us': 1_014_000, 'active': False}]}
        self.assertEqual(starts.stop_classification(base, 3000, 2_000_000)[4]['class'], 'stopped')
        unwitnessed = dict(base, moving_witness={})
        self.assertEqual(starts.stop_classification(unwitnessed, 3000, 2_000_000)[4]['class'], 'indeterminate')
        restarted = dict(base, edges=base['edges'] + [{'at_us': 2_500_000, 'active': False}])
        self.assertEqual(starts.stop_classification(restarted, 3000, 2_000_000)[4]['class'], 'fail')
        full = dict(base, analysis=starts.start_trial(_session({4: _result(3000, 3000)}), []))
        self.assertEqual(starts.stop_classification(full, 3000, 2_000_000)[4]['class'], 'fail')
        late = dict(full, moving_witness={})
        self.assertEqual(starts.stop_classification(late, 3000, 2_000_000)[4]['class'], 'indeterminate')

    def test_armed_stop_needs_stopped_session_refused_trigger_and_no_motion(self):
        good = {'phase': 'done', 'outcome': 'stopped', 'start': 'not_evaluated', 'trigger': {'ok': False},
                'bus_traffic': False, 'ons_before': 3, 'ons_after': 3, 'position_before': 100, 'position_after': 100}
        self.assertEqual(starts.case_verdicts('A12', good, None)['sent'][0], 'PASS')
        self.assertEqual(starts.case_verdicts('A12', good, None)['drive-reported'][0], 'PASS')
        for change in ({'phase': 'armed'}, {'outcome': 'deadline'}, {'start': 'unconfirmed'}, {'trigger': {'ok': True}},
                       {'bus_traffic': True}, {'ons_after': 4}):
            with self.subTest(change=change):
                self.assertEqual(starts.case_verdicts('A12', dict(good, **change), None)['sent'][0], 'FAIL')
        for change in ({'position_after': 101}, {'position_after': None}, {'continued_motion': {4: True}}):
            with self.subTest(change=change):
                self.assertEqual(starts.case_verdicts('A12', dict(good, **change), None)['drive-reported'][0], 'FAIL')

    def test_armed_stop_race_needs_l4_refusal_without_on(self):
        good = {'race': True, 'phase': 'done', 'outcome': 'stopped', 'start': 'not_evaluated',
                'trigger': {'ok': True}, 'bus_traffic': False, 'ons_before': 3, 'ons_after': 3,
                'phase_after_trigger': 'armed', 'source_triggered': False,
                'isolation': {'decided': True, 'admitted': False, 'row': 'L4', 'address': 4,
                              'reason': 'member stopped since arming'},
                'position_before': 100, 'position_after': 100}
        self.assertEqual(starts.case_verdicts('A13', good, None)['sent'][0], 'PASS')
        self.assertEqual(starts.case_verdicts('A13', good, None)['drive-reported'][0], 'PASS')
        refused_late = dict(good['isolation'], reason='member context concluded before the ON')
        for change in ({'phase_after_trigger': 'done'}, {'source_triggered': True}, {'ons_after': 4},
                       {'isolation': refused_late}, {'isolation': dict(good['isolation'], admitted=True)},
                       {'isolation': {}}, {'outcome': 'deadline'}, {'start': 'observed'}):
            with self.subTest(change=change):
                self.assertEqual(starts.case_verdicts('A13', dict(good, **change), None)['sent'][0], 'FAIL')

    def test_interrupt_analysis_compares_both_meanings(self):
        samples = [_sample(0, 4, position=0), _sample(1_000_000, 4, position=900), _sample(2_000_000, 4, position=2500),
                   _sample(3_000_000, 1, position=3900), _sample(4_000_000, 1, position=3900)]
        a = starts.interrupt_analysis({'form': 'relative', 'steps': 3000, 'start_position': 0, 'interrupt_position': 900,
                                       'samples': samples, 'interrupt_tx_us': 1_050_000})
        self.assertEqual((a['minus_start'], a['minus_interrupt']), (3900, 3000))
        self.assertTrue(a['ends_at_interrupt_plus_steps'])
        self.assertFalse(a['ends_at_start_plus_steps'])
        self.assertEqual(a['arrived_transitions'][0]['to'], 1)
        b = starts.interrupt_analysis({'form': 'absolute', 'steps': 3000, 'target': 3900, 'samples': samples})
        self.assertTrue(b['ends_at_target'])


class InterruptRefusalTest(unittest.TestCase):
    """Queue prompt 4 and stage (c): refused interrupts, frame evidence and verdict levels."""

    @staticmethod
    def tx(seq, at, raw, **changes):
        record = dict(type="traffic", profile="ess_rs", mode="raw", sequence=seq, transaction=1,
                      kind="TX", at_us=at, start_us=at, end_us=at, uncertainty_us=0,
                      length=len(raw) // 2, code=0, complete=True, raw_hex=raw)
        record.update(changes)
        return '< ' + json.dumps(record, separators=(',', ':'))

    def test_start_frames_lower_bound_and_completeness(self):
        tx = self.tx
        lines = [tx(1, 5, '040300060002245F'), tx(2, 10, '040600270009F992'), tx(3, 20, '0406002701003804'),
                 tx(4, 30, '010600270001F801'), tx(5, 40, '040300060002245F'), tx(6, 90, '040600270001F854'),
                 tx(7, 200, '040300060002245F')]
        self.assertEqual(starts.start_frames(lines, 4, 8, 50), {'observed': 1, 'complete': True})
        self.assertEqual(starts.start_frames(lines, 4, 8, 100), {'observed': 2, 'complete': True})
        self.assertEqual(starts.start_frames(lines, 4, 41, 89), {'observed': 0, 'complete': False})
        self.assertEqual(starts.start_frames(lines, 4, 0, 100), {'observed': 2, 'complete': False})
        gap = [l for l in lines if '"sequence":3,' not in l]
        self.assertEqual(starts.start_frames(gap, 4, 8, 50), {'observed': 1, 'complete': False})
        self.assertEqual(starts.start_frames(gap, 4, 35, 100), {'observed': 1, 'complete': True})
        bad = lines[:4] + ['< {"type":"traffic","mode":"raw","sequence":5,"kind":"TX","at_us":40,"raw_hex":"04Z3"}'] + lines[5:]
        self.assertEqual(starts.start_frames(bad, 4, 8, 50)['complete'], False)

    def test_refusal_needs_complete_decodable_tx(self):
        probe_frame = '010300000001840A'
        before, after = self.tx(1, 1, probe_frame), self.tx(3, 60, probe_frame)

        def check(middle, complete, verdict):
            frames = starts.start_frames([before, middle, after], 4, 8, 50)
            self.assertEqual(frames, {'observed': 0, 'complete': complete})
            self.assertEqual(starts.sent_class(self.refused([], start_frames=frames)), verdict)

        for raw in (probe_frame, '040300060002245F', '0410002400020400000064E063',
                    '0406002701003804', '010600270001F801'):
            with self.subTest(valid=raw):
                check(self.tx(2, 10, raw), True, 'ok')
        # Metadata and RX are sequence evidence only. Neither confirms a TX.
        check(self.tx(2, 10, '', kind='TX_END', complete=False), True, 'ok')
        check(self.tx(2, 10, '040600270009F992', kind='RX'), True, 'ok')
        for raw, changes in (
                ('040600270009', dict(complete=False)), ('040600270009', {}),
                ('040600270009F992', dict(complete=False)), ('040600270009F992', dict(length=6)),
                ('040600270009F992', dict(complete=1)), ('0406002700090000', {}),
                ('040600270009F99Z', {}), ('040600270009F99', {}),
                ('040300060000A59E', {}), ('040300060002005F1B', {}),
                ('04100024000202000000646863', {}), ('040700270001C594', {})):
            with self.subTest(raw=raw, changes=changes):
                check(self.tx(2, 10, raw, **changes), False, 'indeterminate')
        line = self.tx(2, 10, '040600270009F992')
        for field in ('type', 'profile', 'mode', 'sequence', 'kind', 'at_us', 'length', 'complete', 'raw_hex'):
            with self.subTest(missing=field):
                partial = json.loads(line[2:])
                del partial[field]
                check('< ' + json.dumps(partial, separators=(',', ':')), False, 'indeterminate')
        check(line[:-1], False, 'indeterminate')
        compact = dict(type='traffic', sequence=2, kind='TX', at_us=10, length=8, complete=True, raw_hex=probe_frame)
        check(json.dumps(compact), True, 'ok')
        check(json.dumps(dict(compact, complete=False)), False, 'indeterminate')
        check(line.replace('"complete":true', '"complete":false,"complete":true'), False, 'indeterminate')
        for change in (dict(sequence=True), dict(at_us=-1), dict(kind='?'), dict(profile='unknown'),
                       dict(mode='off'), dict(length=8.0)):
            with self.subTest(malformed=change):
                check(self.tx(2, 10, '040600270009F992', **change), False, 'indeterminate')

    def test_invalid_start_count_cannot_certify_a_refusal(self):
        for frames in [{'complete': True}] + [
                {'complete': True, 'observed': n} for n in (False, 0.0, -1, None, '0')]:
            with self.subTest(frames=frames):
                self.assertEqual(starts.sent_class(self.refused([], start_frames=frames)), 'indeterminate')

    def test_sent_starts_survive_incomplete_coverage(self):
        before = self.tx(1, 1, '010300000001840A')
        start = self.tx(2, 10, '040600270009F992')
        after = self.tx(3, 60, '010300000001840A')
        for lines, complete in (([before, start, after], True), ([before, start], False),
                                ([before, start, start, after], False),
                                ([start, after], False), ([before, start, self.tx(4, 60, '010300000001840A')], False),
                                ([before, start, self.tx(3, 20, '040600270009', complete=False),
                                  self.tx(4, 60, '010300000001840A')], False)):
            frames = starts.start_frames(lines, 4, 8, 50)
            self.assertEqual(frames, {'observed': 1, 'complete': complete})
            trial = self.refused(self.samples([1000] * 9), start_frames=frames)
            self.assertEqual(starts.sent_class(trial), 'fail')
            self.assertEqual(starts.interrupt_execution(trial), 'refused')
            self.assertEqual(starts.interrupt_class(trial), 'refused')
        frames = starts.start_frames([before, start, self.tx(4, 50, '040600270001F854'),
                                      self.tx(5, 60, '010300000001840A')], 4, 8, 50)
        self.assertEqual(frames, {'observed': 2, 'complete': False})
        self.assertEqual(starts.sent_class(self.accepted(1900, frames=frames)), 'fail')

    @staticmethod
    def samples(positions, tx=1_000_000, step=250_000, motion=1, before=True):
        out = [_sample(tx - 100_000, motion, position=positions[0])] if before else []
        return out + [_sample(tx + step * (i + 1), motion, position=p) for i, p in enumerate(positions)]

    def refused(self, samples, **extra):
        t = {'index': 2, 'at_s': 1.15, 'form': 'relative', 'steps': 1000, 'interrupt_accepted': False,
             'interrupt_refusal': {'ok': False, 'result': 'original_stopped', 'reason': None},
             'interrupt_position': 1000, 'start_position': 0, 'interrupt_tx_us': 1_000_000, 'samples': samples,
             'start_frames': {'observed': 0, 'complete': True}}
        t.update(extra)
        t['analysis'] = starts.interrupt_analysis(t)
        return t

    def test_post_request_evidence_is_unknown_without_covering_reads(self):
        covered = self.refused(self.samples([1000] * 9))
        self.assertEqual((covered['analysis']['running_after_tx'], covered['analysis']['moved_after_tx']), (False, False))
        self.assertEqual(starts.interrupt_class(covered), 'refused')
        empty = self.refused([])
        self.assertEqual((empty['analysis'].get('running_after_tx'), empty['analysis'].get('moved_after_tx')), (None, None))
        self.assertEqual(starts.interrupt_class(empty), 'indeterminate')
        before_only = self.refused([_sample(900_000, 1, position=1000)])
        self.assertEqual(starts.interrupt_class(before_only), 'indeterminate')
        short = self.refused(self.samples([1000] * 3))
        self.assertIsNone(short['analysis']['running_after_tx'])
        missing = self.samples([1000] * 9)
        for s in missing[1:]:
            s['position_words'] = None
        no_position = self.refused(missing)
        self.assertEqual((no_position['analysis']['running_after_tx'], no_position['analysis']['moved_after_tx']),
                         (False, None))
        self.assertEqual(starts.interrupt_class(no_position), 'indeterminate')
        returned = self.refused(self.samples([1000, 1000, 1040, 1000, 1000, 1000, 1000, 1000, 1000]))
        self.assertTrue(returned['analysis']['moved_after_tx'])
        self.assertEqual(starts.interrupt_class(returned), 'fail')

    def accepted(self, minus_start, execution='acknowledged', tx_accepted=8, newest_age=120_000, newest_motion=4,
                 frames=None, read_before=True, steps=1000, index=1):
        tx = 1_000_000
        samples = [_sample(tx - newest_age, newest_motion, position=900)] + \
            [_sample(tx + 250_000 * (i + 1), 4 if i < 3 else 1, position=minus_start) for i in range(9)]
        t = {'index': index, 'at_s': 1.05, 'form': 'relative', 'steps': steps, 'interrupt_accepted': True,
             'interrupt': {'execution': execution, 'outcome': 'acknowledged' if tx_accepted else 'cancelled',
                           'trigger_evidence': {'tx_accepted': tx_accepted, 'tx_complete': tx_accepted == 8,
                                                'qualified': True, 'response_confirmed': True, 'execution_unknown': False}},
             'interrupt_position': 900, 'start_position': 0, 'interrupt_tx_us': tx, 'samples': samples,
             'read_before': read_before, 'start_frames': frames or {'observed': 1, 'complete': True}}
        t['analysis'] = starts.interrupt_analysis(t)
        return t

    def test_physical_interpretation_and_execution(self):
        self.assertEqual(starts.interrupt_class(self.accepted(1900)), 'retrigger')
        self.assertEqual(starts.interrupt_class(self.accepted(2000)), 'open_race')
        self.assertEqual(starts.interrupt_class(self.accepted(1000)), 'indeterminate')
        unsent = self.accepted(1000, execution='not_transmitted', tx_accepted=0, frames={'observed': 0, 'complete': True})
        self.assertEqual((starts.interrupt_execution(unsent), starts.interrupt_class(unsent), starts.sent_class(unsent)),
                         ('not_transmitted', 'unsent', 'ok'))
        lost = self.accepted(1900, execution='unknown')
        self.assertEqual((starts.interrupt_class(lost), starts.sent_class(lost)), ('indeterminate', 'indeterminate'))

    def test_partial_or_unconfirmed_retrigger_is_unknown(self):
        for change in (dict(tx_accepted=4), dict(tx_complete=False), dict(qualified=False),
                       dict(response_confirmed=False), dict(execution_unknown=True)):
            trial = self.accepted(1900)
            trial['interrupt']['trigger_evidence'].update(change)
            self.assertEqual(starts.interrupt_execution(trial), 'unknown')
            self.assertEqual(starts.interrupt_class(trial), 'indeterminate')
            self.assertEqual(starts.sent_class(trial), 'indeterminate')

    def test_interrupt_needs_fresh_stationary_endpoint(self):
        for fault in ('old', 'running', 'speed', 'alarm', 'address', 'position', 'late', 'gap', 'missing'):
            trial = self.accepted(1900)
            last = trial['samples'][-1]
            trial['window_end_us'] = 3_300_000
            if fault == 'old':
                trial['samples'] = trial['samples'][:1]
                trial['samples'][0].update(motion=1, position_words=[0, 1900])
            elif fault == 'missing':
                del last['windows']['feedback']
            elif fault == 'gap':
                del trial['samples'][-3:-1]
            elif fault == 'late':
                trial['window_end_us'] += starts.POST_GAP_US
            else:
                last.update({'running': dict(motion=5), 'speed': dict(speed=-10), 'alarm': dict(alarm=5),
                             'address': dict(address=1), 'position': dict(position_words=[0, 1901])}[fault])
            for cid in ('I1R', 'I2'):
                if cid == 'I2':
                    trial.update(form='absolute', target=starts.stops.position(trial['samples'][-1]))
                trial['analysis'] = starts.interrupt_analysis(trial)
                verdict = starts.case_verdicts(cid, {'trials': [trial], 'runs': 1}, None)
                self.assertNotEqual(verdict['drive-reported'][0], 'PASS', (cid, fault))

    def test_i4_requires_both_forms_and_arrival_edges(self):
        relative = self.accepted(3900, steps=3000)
        absolute = dict(self.accepted(3000, steps=3000), form='absolute', target=3000)
        for t in (relative, absolute):
            t['edges'] = [{'at_us': 2_000_000, 'active': False}]
            t['analysis'] = starts.interrupt_analysis(t)
        def verdicts(a, b):
            return starts.case_verdicts('I4', {'runs': 1, 'trials': [a, b]}, None)
        self.assertEqual({v[0] for v in verdicts(relative, absolute).values()}, {'PASS'})
        self.assertNotIn('PASS', {v[0] for v in verdicts(relative, relative).values()})
        absolute['edges'][0]['active'] = True
        absolute['analysis'] = starts.interrupt_analysis(absolute)
        outcome = verdicts(relative, absolute)
        self.assertEqual(outcome['drive-reported'][0], 'PASS')
        self.assertNotEqual(outcome['controller-timestamped'][0], 'PASS')

    def test_open_race_cannot_pass_on_a_refusal(self):
        refused = self.refused(self.samples([1000] * 9), read_before=False)
        verdicts = starts.case_verdicts('I3N', {'trials': [refused]}, None)
        self.assertNotEqual(verdicts['drive-reported'][0], 'PASS')
        self.assertEqual(verdicts['sent'][0], 'PASS')

    def test_sent_level_is_separate_and_lossy_counts_never_prove_zero(self):
        covered = self.refused(self.samples([1000] * 9))
        self.assertEqual(starts.sent_class(covered), 'ok')
        lossy = dict(covered, start_frames={'observed': 0, 'complete': False})
        self.assertEqual(starts.sent_class(lossy), 'indeterminate')
        self.assertEqual(starts.sent_class(dict(covered, start_frames={'observed': 1, 'complete': False})), 'fail')
        self.assertEqual(starts.sent_class(dict(covered, start_frames=None)), 'indeterminate')
        double = self.accepted(1900, frames={'observed': 2, 'complete': False})
        self.assertEqual(starts.sent_class(double), 'fail')
        self.assertEqual(starts.sent_class(self.accepted(1900, frames={'observed': 1, 'complete': False})), 'indeterminate')
        detail = {'trials': [self.accepted(1900, frames={'observed': 1, 'complete': False}),
                             dict(lossy, index=2)], 'runs': 2}
        verdicts = starts.case_verdicts('I3K', detail, None)
        self.assertEqual((verdicts['sent'][0], verdicts['drive-reported'][0]), ('indeterminate', 'PASS'))

    def test_refuse_after_end_needs_count_qualifying_refusal_and_no_admission_after_clear(self):
        refused = self.refused(self.samples([1000] * 9))
        refused['analysis']['newest_before'] = {'motion': 1, 'speed': 52, 'running': False, 'age_at_marker_us': 100_000}
        retrigger = self.accepted(1900)
        two_of_six = starts.case_verdicts('I3K', {'trials': [retrigger, refused]}, None)
        self.assertEqual(two_of_six['drive-reported'][0], 'indeterminate')
        self.assertIn('2 of 6 trials', two_of_six['drive-reported'][1])
        full = starts.case_verdicts('I3K', {'trials': [retrigger, refused], 'runs': 2}, None)
        self.assertEqual({v for v, _ in full.values()}, {'PASS'})
        self.assertIn('residual-speed shape exercised', full['sent'][1])
        none = starts.case_verdicts('I3K', {'trials': [retrigger, self.accepted(2000, index=2)], 'runs': 2}, None)
        self.assertEqual(none['drive-reported'][0], 'indeterminate')
        self.assertIn('qualifying refusals none', none['drive-reported'][1])
        image_k = self.accepted(2000, newest_motion=1, newest_age=90_000, index=2)
        self.assertEqual(starts.case_verdicts('I3K', {'trials': [refused, image_k], 'runs': 2}, None)['drive-reported'][0],
                         'FAIL')
        early = starts.case_verdicts('I3K', {'trials': [retrigger, refused], 'runs': 2}, probe.BenchError('lost'))
        self.assertEqual(early['drive-reported'][0], 'indeterminate')
        self.assertIn('stopped early: lost', early['drive-reported'][1])

    def test_open_race_and_retrigger_expectations(self):
        stale = self.accepted(2000, newest_motion=1, newest_age=1_100_000, read_before=False)
        self.assertEqual(starts.interrupt_class(stale), 'open_race')
        self.assertEqual(starts.case_verdicts('I3N', {'trials': [stale]}, None)['sent'][0], 'PASS')
        i1r = self.accepted(4147, steps=3000, newest_age=80_000)
        self.assertEqual(starts.case_verdicts('I1R', {'trials': [i1r]}, None)['drive-reported'][0], 'PASS')
        late = self.accepted(6000, steps=3000)
        self.assertEqual(starts.case_verdicts('I1R', {'trials': [late]}, None)['drive-reported'][0], 'FAIL')


class FakeDebugLive:
    """run_interrupt's console surface: scripted debug replies and run deviations."""

    def __init__(self, replies):
        self.replies, self.calls = list(replies), []
        self.console = type('C', (), {'synchronized': True})()
        self.run = type('R', (), {'deviations': []})()

    def call(self, name, **kwargs):
        self.calls.append((name, kwargs.get('host_args')))
        reply = self.replies.pop(0)
        if isinstance(reply, Exception):
            raise reply
        return reply

    def checked(self, name, **kwargs):
        reply = self.call(name, **kwargs)
        if not reply.get('ok'):
            raise probe.BenchError('%s refused' % name)
        return reply


class InterruptDebugCleanupTest(unittest.TestCase):
    CASE = dict(form='relative', steps=1000, at_s=1.15, runs=1, expect='refuse_after_end')

    def test_unknown_interrupt_ack_ends_series_without_replay(self):
        live = FakeDebugLive([{'ok': True, 'mode': 'off'}, {'ok': True, 'mode': 'raw'},
                              {'ok': True}, {'ok': True, 'mode': 'off'}])
        trial = {'interrupt_accepted': True, 'interrupt': {'execution': 'unknown'}}
        with patch.object(starts, 'interrupt_trial', return_value=trial) as attempt:
            with self.assertRaisesRegex(probe.BenchError, 'uncertain'):
                starts.run_interrupt(live, dict(self.CASE, runs=2))
        attempt.assert_called_once()
        self.assertEqual(live.run.deviations, [])

    def test_refused_restore_is_a_recorded_deviation(self):
        live = FakeDebugLive([{'ok': True, 'mode': 'off'}, {'ok': True, 'mode': 'raw'},
                              {'ok': False, 'result': 'busy'}, {'ok': True, 'mode': 'raw'}])
        with patch.object(starts, 'interrupt_trial', return_value={'index': 1}):
            out = starts.run_interrupt(live, self.CASE)
        self.assertEqual(out['debug_after'], 'raw')
        self.assertIn('mode raw after the restore, expected off', out['debug_cleanup'])
        self.assertEqual(live.run.deviations, [out['debug_cleanup']])

    def test_lost_restore_reply_keeps_the_trial_error(self):
        live = FakeDebugLive([{'ok': True, 'mode': 'off'}, {'ok': True, 'mode': 'raw'}, probe.BenchError('no reply')])
        with patch.object(starts, 'interrupt_trial', side_effect=probe.BenchError('trial failed')):
            with self.assertRaisesRegex(probe.BenchError, 'trial failed'):
                starts.run_interrupt(live, self.CASE)
        self.assertEqual(len(live.run.deviations), 1)
        self.assertIn('no reply', live.run.deviations[0])

    def test_lost_switch_reply_still_restores_and_verifies(self):
        live = FakeDebugLive([{'ok': True, 'mode': 'off'}, probe.BenchError('switch lost'),
                              {'ok': True, 'mode': 'off'}, {'ok': True, 'mode': 'off'}])
        with patch.object(starts, 'interrupt_trial', return_value={'index': 1}):
            with self.assertRaisesRegex(probe.BenchError, 'switch lost'):
                starts.run_interrupt(live, self.CASE)
        self.assertIn(('debug', ('off',)), live.calls)
        self.assertEqual(live.run.deviations, [])


class InputStartsPlanTest(unittest.TestCase):
    """The 09 families: cases, named states, write list and restoration before the port."""

    def args(self, scenario, *extra):
        return scenarios.arguments(['--scenario', scenario, '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--image-level', '08', *extra])

    def test_leave_profile_cannot_skip_cleanup_in_a_live_run(self):
        for scenario, extra in [('stop-inputs', ['--case', 'G1', '--address', '4', '--function', '5']),
                                ('input-start-single', ['--cases', 'A1']),
                                ('input-start-shared', ['--cases', 'B1']),
                                ('position-interrupt', ['--cases', 'E1'])]:
            error = io.StringIO()
            with self.subTest(scenario=scenario), redirect_stderr(error), self.assertRaises(SystemExit):
                scenarios.arguments(['--scenario', scenario, '--firmware', str(ROOT / 'README.md'),
                                     '--run-dir', 'build/bench/2026-12-27_wb09_test', '--image-level', '08',
                                     '--leave-profile', *extra])
            self.assertIn('profile restoration', error.getvalue())

    def test_shared_plan_writes_x0_mode_and_y0_and_restores_them(self):
        args = self.args('input-start-shared', '--cases', 'B1', 'B3', '--leave-profile')
        plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))
        keys = {(e['drive'], e['key']): e['candidate'] for e in plan['write_list']}
        for address in (1, 2, 4):
            self.assertEqual(keys[(address, 'io.x0')], 7)
            self.assertEqual(keys[(address, 'drive.position-mode')], 1)
            self.assertEqual(keys[(address, 'io.x3')], 5)
        self.assertEqual(keys[(4, 'io.y0')], 2)
        self.assertTrue(plan['restoration_plan']['admissible'])
        steps = [(s['drive'], s['key']) for s in plan['restoration_plan']['steps']]
        self.assertLess(steps.index((4, 'io.x0')), steps.index((4, 'drive.position-mode')))
        self.assertTrue(all(e['key'].startswith('profile.') for e in plan['left_changed']))
        self.assertEqual([c['id'] for c in plan['cases']], ['B1', 'B3'])
        self.assertEqual(plan['terminals'], ['x0', 'x3', 'y0'])

    def test_single_plan_with_a11_restores_the_velocity_words_by_snapshot(self):
        args = self.args('input-start-single', '--cases', 'A2', 'A11')
        plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))
        routes = {s['key']: s['route'] for s in plan['restoration_plan']['steps']}
        self.assertEqual(routes['jog.speed'], 'snapshot')
        self.assertEqual(routes['io.x0'], 'ordinary')
        self.assertEqual(routes['profile.acceleration'], 'ordinary')  # One 0x0021/5 stage step.

    def test_snapshot_restores_run_before_other_drives_are_selected(self):
        # Wired bench 09 A11: drive 1 and 2 steps first selected those drives and
        # made drive 4's velocity snapshot stale (`velocity restore` refused).
        args = self.args('input-start-single', '--cases', 'A11')
        plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))['restoration_plan']
        ordered = scenarios.snapshot_steps_first(plan)['steps']
        self.assertEqual(ordered[0]['route'], 'snapshot')
        self.assertEqual(ordered[0]['drive'], 4)
        self.assertEqual(sorted(map(json.dumps, ordered)), sorted(map(json.dumps, plan['steps'])))
        rest = [s for s in plan['steps'] if s['route'] != 'snapshot']
        self.assertEqual(ordered[1:], rest)

    def test_cases_belong_to_their_family_and_bounds_refuse(self):
        for bad in (('input-start-single', '--cases', 'B1'), ('input-start-shared',),
                    ('position-interrupt', '--cases', 'I1', 'I1'), ('input-start-single', '--cases', 'A1', '--case', 'A1'),
                    ('input-start-single', '--cases', 'A1', '--repetitions', '51')):
            with self.subTest(bad=bad), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(*bad)
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            scenarios.arguments(['--scenario', 'position-interrupt', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                 '--image-level', '07', '--cases', 'I1'])

    def test_named_states_hold_function_7_only_on_members(self):
        for name, state in starts.STATES.items():
            for address in starts.DRIVES:
                words = starts.expected_io(state, address)
                if address not in state['members']:
                    self.assertFalse(7 <= words[1] <= 13 or 7 <= words[4] <= 13, (name, address))
        self.assertEqual(starts.expected_io(starts.STATES['NC-Y4'], 4)[6], 4)


import bench_limits as limits  # noqa: E402


INSTALL = 'motion-profile-start-speed-relation'
POSITION_RELATION = dict(fakes.START_RELATION, address=4, measured_at='synthetic T0',
                         activation_evidence='synthetic activation witness')


class PositionBench(fakes.FakeBench):
    """Local qualification clock and a pinned six-word profile on the fake fixture."""
    def __init__(self, address=4):
        super().__init__()
        self.selected = address
        self.binding, self.configuration, self.serial = 9, 14, 3
        self.required = True
        self.qualified = 0
        self.config_id = 0
        self.state_faults = {}
        self.original = list(self.settings[address]['motion-profile'])
        self.faults = {}

    def _command(self, name, address, host, driver, kwargs):
        binding = dict(address=self.selected, binding_generation=self.binding,
                       configuration_generation=self.configuration, serial_generation=self.serial)
        if name == INSTALL:
            self.qualified = self.now_us
            row = dict(binding, ok=True, result='done', bus_traffic=False, qualified_us=self.qualified,
                       maximum_age_us=0, raw_word=int(host[0]), minimum_rpm=int(host[1]))
        else:
            row = super()._command(name, address, host, driver, kwargs)
        if name == 'io' and driver[0] == 'set':
            self.configuration += 1
        if name == 'stop':
            row.update(execution='acknowledged', outcome='observed')
        if name == 'motion-profile':
            row.update(binding, original=list(self.original), id=len(self.calls), closure_qualified=True,
                       closure_earliest_us=self.now_us - 1500, closure_latest_us=self.now_us - 1000,
                       deadline_us=self.now_us + 100000, delivered_us=self.now_us, write_execution_unknown=False,
                       execution_unknown=False, start_speed_relation_required=self.required,
                       start_speed_relation_valid=bool(self.qualified), relation_qualified_us=self.qualified)
        if name == 'wiring':
            row.update(generation=self.binding, configuration_generation=self.configuration)
        if name in ('read-config', 'read-state', 'read-identity', 'io', 'driver', 'home-read', 'velocity-read', 'stop'):
            row.update(address=address, target=address, generation=self.binding,
                       host_serial=dict(known=True, generation=self.serial), serviced_us=self.now_us)
            if name == 'read-config':
                self.config_id = row['operation_id']
            if name == 'read-state':
                for block in row['state_blocks']:
                    block['config_operation_id'] = self.config_id
                    block.update(self.state_faults.get(block['block'], {}))
            if name == 'io':
                row.update(configuration_generation=self.configuration)
        row.update(self.faults.get(name, {}))
        return row

    def begin(self, name, **kwargs):
        self.calls.append((name, kwargs))
        handle = fakes.Pending(123, self.selected)
        handle.accepted = bool(self.qualified)
        return handle

    def wait(self, handle):
        return dict(ok=False, operation_id=0, address=handle.address,
                    result='unavailable', reason='start_speed_relation')


class GroupLayoutBench(PositionBench):
    """Synthetic selected reads and inverses on three independent drives."""
    def _command(self, name, address, host, driver, kwargs):
        if name == 'motion-profile':
            self.original = list(self.settings[self.selected]['motion-profile'])
            self.required = self.selected == 4
        if name == 'motion-profile-stage':
            current = self.settings[self.selected]['motion-profile']
            before = list(current)
            current[1:] = list(map(int, host[:5]))
            return dict(ok=True, address=self.selected, before=before, readback=current[1:],
                        serial_generation=self.serial, target_generation=self.binding)
        row = super()._command(name, address, host, driver, kwargs)
        if name == 'useaddr':
            self.binding += 1
        return row


class GroupLayoutTest(unittest.TestCase):
    def test_group_terminal_survives_failed_reconciliation(self):
        stop = scenarios.bench_stop
        live = stop.Live(Mock(), Mock(), fakes.BASELINE, Mock(case='G1'), {}, 5)
        live.checked = Mock(side_effect=[{}, *[dict(operation_id=i, observation=dict(raw=[])) for i in (1, 2, 3)]])
        live.state = Mock(return_value=None)
        live.console.begin.return_value = Mock(accepted=True, operation_id=7, address=4)
        terminal = dict(members=[dict(address=1, operation_id=8, execution="unknown")])
        live.console.wait.return_value = terminal
        with patch.object(stop.bench_group, "check"), patch.object(stop, "pulse", return_value=(100, 200)), \
                patch.object(stop, "observe"), patch.object(stop, "off_us", return_value=200), \
                patch.object(stop, "reconcile", side_effect=probe.BenchError("lost stop")), \
                self.assertRaisesRegex(probe.BenchError, "lost stop"):
            stop.group_trial(live, 5, 3000, 200, 0, "staged")
        trial, = live.trials
        self.assertEqual(trial["index"], 1)
        self.assertEqual(trial["terminal"], terminal)
        stop.case_verdicts(live.run, 'G1', live.case, dict(trials=live.trials), "lost stop")
        self.assertEqual([c.args[2] for c in live.run.verdict.call_args_list], ["indeterminate"] * 2)

    def test_group_reconciliation_retains_each_stop_and_never_replays(self):
        for failure in ("unknown", "exception", "desync", None):
            console = Mock(synchronized=True)
            live = scenarios.bench_stop.Live(console, Mock(), fakes.BASELINE, Mock(case='G1'), {}, 5)

            def stop(name, *, address, **kwargs):
                self.assertEqual(name, "stop")
                if address == 1 and failure:
                    if failure == "unknown":
                        return dict(ok=False, address=1, execution="unknown")
                    console.synchronized = failure != "desync"
                    raise probe.BenchError("lost reply")
                return dict(ok=True, address=address, execution="acknowledged", outcome="observed")

            console.command.side_effect = stop
            with self.subTest(failure=failure), patch.object(probe, "observe_stopped") as observe, \
                    patch.object(probe, "drive_reported_stopped", return_value=True):
                if failure:
                    for _ in range(2):
                        with self.assertRaises(probe.BenchError):
                            scenarios.bench_stop.reconcile(live, [1, 2, 4])
                    self.assertTrue(live.stop_unconfirmed)
                    with self.assertRaisesRegex(probe.BenchError, "no replay"):
                        scenarios._stop_restore(console, live, live.run, {}, 5)
                    observe.assert_not_called()
                else:
                    result = scenarios.bench_stop.reconcile(live, [1, 2, 4])
                    self.assertEqual(list(result), [1, 2, 4])
                    self.assertFalse(live.stop_unconfirmed)
                    self.assertEqual(observe.call_count, 3)
                expected = [1] if failure == "desync" else [1, 2, 4]
                self.assertEqual([c.kwargs["address"] for c in console.command.call_args_list], expected)
                replies, = live.snapshots["reconcile_stops"]
                self.assertEqual(list(replies), expected)
                if failure == "unknown":
                    self.assertEqual(replies[1]["execution"], "unknown")
                    self.assertEqual(replies[4]["execution"], "acknowledged")

    def test_stop_input_partial_group_stop_retains_the_trial_latch(self):
        console = Mock(synchronized=True)
        live = scenarios.bench_stop.Live(console, None, fakes.BASELINE, Mock(case='G1'), {}, 5)
        reply = dict(ok=False, count=3, members=[
            dict(address=1, execution="unknown", uncertain=True),
            dict(address=2, execution="not_transmitted", uncertain=False),
            dict(address=4, execution="acknowledged", outcome="observed", completion="observed", uncertain=False)])
        console.command.side_effect = [reply, dict(ok=True, address=2)]
        with self.assertRaisesRegex(probe.BenchError, "group stop unconfirmed"):
            scenarios.bench_group.fast_stop(live)
        self.assertTrue(live.stop_unconfirmed)
        with self.assertRaisesRegex(probe.BenchError, "no replay"):
            scenarios.bench_group.fast_stop(live)
        self.assertEqual([(c.args[0], c.kwargs.get("address")) for c in console.command.call_args_list],
                         [("group-stop", None), ("stop", 2)])
        self.assertEqual(live.detail["last_trial"]["addressed_stops"][2]["address"], 2)

    def test_cleanup_stop_exception_preserves_the_other_members(self):
        for synchronized in (True, False):
            live = self.fixture()
            live.snapshots["original_profiles"] = {a: {} for a in (1, 2, 4)}
            live.console.synchronized = True

            def stop(name, **kwargs):
                self.assertEqual(name, "stop")
                if kwargs["address"] == 1:
                    live.console.synchronized = synchronized
                    raise probe.BenchError("lost")
                return dict(ok=True, address=kwargs["address"])

            live.console.command = Mock(side_effect=stop)
            for _ in range(2):
                with self.assertRaisesRegex(probe.BenchError, "no replay"):
                    scenarios._stop_restore(live.console, live, live.run, live.run.scenario["restoration_plan"], 5)
            self.assertTrue(live.run.hold_selection)
            self.assertEqual([c.kwargs["address"] for c in live.console.command.call_args_list],
                             [1, 2, 4] if synchronized else [1])
            self.assertIsNone(live.snapshots["cleanup_stops"][1])
            if synchronized:
                self.assertEqual(live.snapshots["cleanup_stops"][4]["address"], 4)

    def test_partial_group_stop_only_dispatches_explicitly_unsent_drive(self):
        for synchronized in (True, False):
            live = self.fixture()
            live.console.synchronized = synchronized
            live.snapshots["original_profiles"] = {2: {}}
            live.console.command = Mock(return_value=dict(ok=True, address=2))
            scenarios.bench_group.begin_stop(live)
            reply = dict(ok=False, count=3, members=[
                dict(address=1, execution="unknown", uncertain=True),
                dict(address=2, execution="not_transmitted", uncertain=False),
                dict(address=4, execution="acknowledged", outcome="observed", completion="observed", uncertain=False)])
            with self.assertRaisesRegex(probe.BenchError, "group stop unconfirmed"):
                scenarios.bench_group.end_stop(live, reply)
            with self.assertRaisesRegex(probe.BenchError, "no replay"):
                scenarios._stop_restore(live.console, live, live.run, live.run.scenario["restoration_plan"], 5)
            self.assertTrue(live.stop_unconfirmed and live.run.hold_selection)
            self.assertIs(live.snapshots["group_stops"][-1]["stop"], reply)
            if synchronized:
                live.console.command.assert_called_once_with("stop", stop_policy="fast", address=2, timeout_s=5)
            else:
                live.console.command.assert_not_called()

    def fixture(self, sources=None):
        extra = []
        if sources is not None:
            folder = tempfile.TemporaryDirectory()
            self.addCleanup(folder.cleanup)
            path = Path(folder.name) / 'members.json'
            path.write_text(json.dumps(sources), encoding='utf-8')
            extra = ['--group-relations', str(path)]
        args = scenarios.arguments(['--scenario', 'input-start-shared', '--cases', 'B1', '--image-level', '20',
                                    '--plan-only', '--firmware', __file__, *extra])
        run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), None)
        return starts.Live(GroupLayoutBench(), run, fakes.BASELINE, args, 5)

    def test_group_source_matches_the_planned_layout_before_setup(self):
        relation = dict(POSITION_RELATION, input_functions=[7, 2, 3, 0])
        for sources in ([relation, relation], [dict(relation, address=3)], [], relation):
            with self.subTest(sources=sources), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.fixture(sources)
        for functions in ([1, 2, 3, 0], [7, 2, 3, 5]):
            with self.assertRaisesRegex(probe.BenchError, 'drive 4.*start_speed_relation'):
                self.fixture([dict(relation, input_functions=functions)])
        live = self.fixture()
        with self.assertRaisesRegex(probe.BenchError, 'drive 4.*start_speed_relation'):
            scenarios.bench_group.pin_setup(live, [1, 2, 4])
        self.assertFalse(any(name in ('group-start-speed-install', 'arm-position', 'stop', 'motion-profile-stage')
                             or 'set' in (kw.get('driver_args') or ()) for name, kw in live.console.calls))

    def test_shared_inverse_and_uncertain_stop(self):
        for fail in (False, True):
            live = self.fixture([dict(POSITION_RELATION, input_functions=[7, 2, 3, 0])])
            scenarios.bench_group.pin_setup(live, [1, 2, 4])
            live.console.settings[2]['motion-profile'][5] = 1234
            pins = live.snapshots['original_profiles']
            self.assertEqual(pins[2]['words'][5], 5000)
            self.assertEqual(len({p['source_id'] for p in pins.values()}), 3)
            plan = live.run.scenario['restoration_plan']
            if fail:
                scenarios.bench_group.begin_stop(live)
                with self.assertRaisesRegex(probe.BenchError, 'drive 1'):
                    scenarios.bench_group.end_stop(live, dict(ok=False, members=[dict(address=1, execution='unknown')]))
                with self.assertRaisesRegex(probe.BenchError, 'no replay'):
                    scenarios._stop_restore(live.console, live, live.run, plan, 5)
                self.assertTrue(live.run.hold_selection)
                self.assertFalse(any(n in ('stop', 'motion-profile-stage') for n, _ in live.console.calls))
                continue
            with patch.object(probe, 'install_input_facts', return_value=[]):
                scenarios._stop_restore(live.console, live, live.run, plan, 5)
            self.assertFalse(live.run.hold_selection)
            self.assertEqual([kw['host_args'][-1] for n, kw in live.console.calls if n == 'motion-profile-stage'], ['2'])
            for address in (1, 2, 4):
                self.assertTrue(pins[address]['verified'])
                self.assertEqual(pins[address]['words'], pins[address]['readback'])
                self.assertTrue(live.run.fields[(address, 'profile.target', None)]['restored'])

    def test_r1_selected_axis_requires_a_separate_install_with_the_pinned_binding(self):
        import bench_multi
        live = self.fixture()
        live.run.scenario['facts']['4']['group_relation'] = POSITION_RELATION
        live.detail['profiles'] = {4: dict(binding=live.console.binding, serial=live.console.serial,
                                            words=list(live.console.original))}
        live.console.settings[4]['motion-profile'][5] = 500
        bench_multi.selected_ready(live, 4, moving=True)
        bench_multi.selected_ready(live, 4, moving=True)
        self.assertEqual([kw['host_args'] for n, kw in live.console.calls if n == INSTALL],
                         [('30', '47', '4', '9', '14', '3')])
        self.assertEqual(live.detail['profiles'][4]['selected'][5], 500)
        live.console.qualified = 0
        with self.assertRaisesRegex(probe.BenchError, 'installed evidence lost'):
            bench_multi.selected_ready(live, 4, moving=True)
        self.assertEqual(sum(n == INSTALL for n, _ in live.console.calls), 1)


class PositionEvidenceTest(unittest.TestCase):
    def test_planned_inverse_cannot_supply_a_missing_drive_four_measurement(self):
        for name, options in (('outputs', ['--case', 'O4']), ('alarms-failures', ['--cases', 'A1']),
                              ('pt-segments', ['--cases', 'P1']), ('input-start-single', ['--cases', 'A1']),
                              ('input-start-shared', ['--cases', 'B1']), ('position-interrupt', ['--cases', 'E1'])):
            with self.subTest(scenario=name):
                args = scenarios.arguments(['--scenario', name, '--plan-only', '--address', '4',
                                            '--image-level', '21', '--firmware', __file__, '--evidence-mib', '64',
                                            '--evidence-records', '200000', *options])
                plan = scenarios.folder_plan(args, fakes.BASELINE)
                self.assertIn('activation', plan['bounds']['position_hold'])
        for args in (self.args(case='L3'), self.args(case='S1', stop=True)):
            self.assertIn('position_hold', scenarios.folder_plan(args, fakes.BASELINE)['bounds'])
        for args in (self.args(POSITION_RELATION), self.args(case='S4'), self.args(case='L1', address=2)):
            self.assertNotIn('position_hold', scenarios.folder_plan(args, fakes.BASELINE)['bounds'])

    def test_drive_four_word_30_requires_activation_evidence(self):
        relation = dict(POSITION_RELATION)
        relation.pop("activation_evidence", None)
        self.assertFalse(scenarios.position.matches(relation, 4, 30, relation["config"], relation["input_functions"]))
        args = scenarios.arguments(['--scenario', 'velocity-jog-pv', '--firmware', __file__, '--plan-only',
                                    '--image-level', '21', '--address', '4', '--cases', 'V1'])
        for source in (relation, POSITION_RELATION):
            args.v1_restore_relation = source
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertEqual(plan['restoration_plan']['admissible'], source == POSITION_RELATION)

    def test_tuning_evidence_through_argument_parser(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'source.json'
            path.write_text(json.dumps(POSITION_RELATION), encoding='utf-8')
            argv = ['--scenario', 'control-tuning', '--firmware', __file__, '--plan-only', '--image-level', '21',
                    '--address', '4', '--position-relation', str(path), '--cases']
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(argv + ['T11'])
            for case in ('B', 'T1', 'T3', 'T5', 'T9'):
                with self.subTest(case=case):
                    args = scenarios.arguments(argv + [case])
                    plan = scenarios.folder_plan(args, fakes.BASELINE)
                    self.assertTrue(plan['restoration_plan']['admissible'])
                    self.assertEqual(plan['facts']['4']['position_relation'], POSITION_RELATION)

    def test_startup_policy_cannot_supply_drive_four_evidence(self):
        args = self.args(case='L3')
        plan = scenarios.folder_plan(args, fakes.BASELINE)
        console = PositionBench()
        console.required = False
        live = Mock(console=console, baseline=fakes.BASELINE, facts=plan['facts'], snapshots={}, timeout=5)
        with self.assertRaisesRegex(probe.BenchError, 'independent evidence'):
            scenarios.position.preflight(live, 4, dict(start_speed_relation_required=False, current=console.original))
        live.checked.assert_not_called()

    def test_tuning_motion_plan_needs_minimum_and_activation(self):
        args = scenarios.arguments(['--scenario', 'control-tuning', '--firmware', str(ROOT / 'README.md'),
                                    '--plan-only', '--image-level', '21', '--address', '4', '--cases', 'T3'])
        for relation in (None, dict(POSITION_RELATION, minimum_rpm=None),
                         dict(POSITION_RELATION, activation_evidence=' '),
                         dict(POSITION_RELATION, minimum_rpm=121), POSITION_RELATION):
            with self.subTest(relation=relation):
                args.position_relation = relation
                plan = scenarios.folder_plan(args, fakes.BASELINE)
                self.assertEqual(plan['restoration_plan']['admissible'], relation == POSITION_RELATION)
                self.assertEqual(plan['facts']['4']['position_relation'], relation)
        args.cases = ['T11']
        with self.assertRaisesRegex(probe.BenchError, 'tuning case with serial returns'):
            scenarios.folder_plan(args, fakes.BASELINE)

    def args(self, relation=None, address=4, *, case='L1', stop=False, extra_args=()):
        extra = []
        if relation is not None:
            folder = tempfile.TemporaryDirectory()
            self.addCleanup(folder.cleanup)
            path = Path(folder.name) / 'relation.json'
            path.write_text(json.dumps(relation), encoding='utf-8')
            extra.extend(['--position-relation', str(path)])
        if address != 4:
            extra.append('--polls-only')
        choices = ['--case', case, '--function', '5'] if stop else ['--cases', case]
        return scenarios.arguments(['--scenario', 'stop-inputs' if stop else 'limits',
                                    '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--image-level', '20', '--address', str(address), *choices, *extra_args, *extra])

    def test_l1_plan_requires_independent_evidence_before_setup(self):
        for change in (None, dict(evidence=' '), dict(address=1), dict(raw_word=29), dict(config={}),
                       dict(input_functions=[1, 2, 3, 5]), dict(minimum_rpm=True), dict(qualified_us=123),
                       dict(measured_at=' ')):
            args = self.args(None if change is None else dict(POSITION_RELATION, **change))
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertFalse(plan['restoration_plan']['admissible'], change)
            refusal = plan['restoration_plan']['refused'][-1]
            self.assertEqual(refusal['drive'], 4)
            self.assertIn('start_speed_relation', refusal['reason'])
        args = self.args(POSITION_RELATION)
        with redirect_stdout(io.StringIO()), patch.object(scenarios.records, 'check_board') as board:
            self.assertEqual(scenarios.run_folder(args), 0)
            board.assert_not_called()
        plan = scenarios.folder_plan(args, fakes.BASELINE)
        self.assertTrue(plan['restoration_plan']['admissible'])
        self.assertEqual(plan['facts']['4']['position_relation'], POSITION_RELATION)
        self.assertIn('motion-profile start-speed relation 30 47', ' '.join(plan['commands']))

    def test_bad_evidence_does_not_open_a_port_or_assign_outputs(self):
        args = self.args(dict(POSITION_RELATION, minimum_rpm=61))
        args.plan_only = False
        with redirect_stdout(io.StringIO()), patch.object(scenarios.records, 'check_board') as board, \
                self.assertRaisesRegex(probe.BenchError, 'start_speed_above_request'):
            scenarios.run_folder(args)
        board.assert_not_called()
        for args in (self.args(case='L3'), self.args(case='S1', stop=True)):
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertTrue(plan['restoration_plan']['admissible'])  # untouched startup policy
            console, run = PositionBench(), Mock(scenario=plan, deviations=[])
            run_scenario = scenarios._limits if args.scenario == 'limits' else scenarios._stop_inputs
            with patch.object(scenarios, '_preflight'), self.assertRaisesRegex(probe.BenchError, 'start_speed_relation'):
                run_scenario(console, args, {}, run, fakes.BASELINE)
            self.assertTrue(all(kw.get('driver_args', ()) in (None, ('read',), ('filters', 'read'))
                                for _, kw in console.calls))
            self.assertFalse(any(n in ('move-relative', INSTALL, 'stop') for n, _ in console.calls))

    def test_l1_alone_mode_zero_and_only_selected_position_cases(self):
        soft = dict(POSITION_RELATION, config=dict(POSITION_RELATION['config'], soft_limit_enable=1))
        self.assertTrue(scenarios.folder_plan(self.args(soft, case='S6'), fakes.BASELINE)['restoration_plan']['admissible'])
        for args in (self.args(POSITION_RELATION, extra_args=('S4',)),
                     self.args(soft, case='S2', extra_args=('S6',)),
                     self.args(dict(POSITION_RELATION, config=dict(POSITION_RELATION['config'], over_limit_stop=1)),
                               extra_args=('--over-limit', '1'))):
            self.assertFalse(scenarios.folder_plan(args, fakes.BASELINE)['restoration_plan']['admissible'])
        for case in ('L9', 'S4', 'L7'):
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(POSITION_RELATION, case=case)

    def test_drive_four_mode_one_cannot_use_an_unproven_l1(self):
        for choices in (('--over-limit', '1'), ('L1', '--over-limit', '1')):
            args = self.args(case='S4', extra_args=choices)
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertFalse(plan['restoration_plan']['admissible'])
            args.plan_only = False
            with redirect_stdout(io.StringIO()), patch.object(scenarios.records, 'check_board') as board, \
                    self.assertRaisesRegex(probe.BenchError, 'mode 1'):
                scenarios.run_folder(args)
            board.assert_not_called()
        args = self.args(case='S4', extra_args=('--over-limit', '0'))
        self.assertTrue(scenarios.folder_plan(args, fakes.BASELINE)['restoration_plan']['admissible'])

    def test_limit_setup_cannot_use_a_stale_mode_zero_plan(self):
        args = self.args(case='S4', extra_args=('--over-limit', '0'))
        run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
        args.over_limit = 1
        console = PositionBench()
        with patch.object(scenarios, '_preflight'), patch.object(limits, 'soft_snapshots') as pin, \
                self.assertRaisesRegex(probe.BenchError, 'mode 1'):
            scenarios._limits(console, args, {}, run, fakes.BASELINE)
        pin.assert_not_called()
        self.assertFalse(console.calls)

    def test_limit_restore_needs_the_first_reads_and_the_same_selection(self):
        for fault in ('home', 'velocity', 'binding', 'serial', 'selected', 'profile', 'substitute', 'words'):
            args = self.args(POSITION_RELATION) if fault == 'profile' else self.args(case='S4')
            run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
            run.original = 1
            console = PositionBench()
            live = limits.Live(console, run, fakes.BASELINE, args, run.scenario['facts'], 1, args.cases[0])
            plan = run.scenario['restoration_plan']
            if fault == 'profile':
                scenarios._pin_action_profile(live, plan)
            else:
                limits.soft_snapshots(live)
            if fault in ('home', 'velocity'):
                del live.snapshots[fault]
            elif fault == 'substitute':
                live.snapshots['home']['operation_id'] += 10
            elif fault == 'words':
                live.snapshots['velocity']['words'][0] += 1
            elif fault in ('binding', 'profile'):
                console.binding += 1
            elif fault == 'selected':
                console.selected = 2
            else:
                console.serial += 1
            with self.subTest(fault=fault), patch.object(scenarios.records, 'restore', return_value=[]) as restore:
                with self.assertRaisesRegex(probe.BenchError, 'binding|source'):
                    scenarios._stop_restore(console, live, run, plan, 1)
                self.assertTrue(run.hold_selection)
                scenarios._finish(console, run, 1)
                restore.assert_not_called()
                self.assertFalse(any(n == 'useaddr' for n, _ in console.calls))
                self.assertEqual([kw['address'] for n, kw in console.calls if n == 'stop'], [1, 2, 4])

    def test_limit_snapshot_inverse_and_reselection_need_independent_observations(self):
        assert_equal = self.assertEqual

        class RestoreBench(PositionBench):
            def _command(self, name, address, host, driver, kwargs):
                if name in ('home-restore', 'velocity-restore'):
                    kind = name.split('-')[0]
                    source = live.snapshots[kind]
                    assert_equal(int(host[0]), source['operation_id'])
                    words = list(source['words'])
                    self.settings[4][kind] = copy.deepcopy(fakes.BASELINE['drives']['4']['reads'][kind]['raw'])
                    result = dict(ok=True, pending=False, execution='acknowledged', session_ok=True, address=4,
                                  target_generation=self.binding, serial_generation=self.serial, operation_id=self._next(),
                                  snapshot_id=source['operation_id'], words=words, readback_known=True, readback=words)
                    if kind == 'velocity':
                        if fault == 'receipt':
                            result['snapshot_id'] += 1
                        if fault == 'unknown':
                            result['execution'] = 'unknown'
                        if fault == 'readback':
                            self.settings[4]['velocity']['raw_speed'] = 999
                        if fault == 'serial':
                            self.serial += 1
                    elif fault == 'moving':
                        self.state[2]['running'] = True
                    return result
                if name == 'stop' and address == 2 and fault == 'lost stop':
                    raise probe.BenchError('lost reply')
                return super()._command(name, address, host, driver, kwargs)

        args = self.args(case='S4', extra_args=('--polls-only',))
        for fault in (None, 'lost stop', 'held', 'receipt', 'unknown', 'readback', 'serial', 'moving',
                      'late motion', 'late serial'):
            console = RestoreBench()
            run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
            run.original = 1
            live = limits.Live(console, run, fakes.BASELINE, args, run.scenario['facts'], 1, 'S4')
            limits.soft_snapshots(live)
            if fault == 'held':
                console.state_faults[1] = dict(raw_inputs=2)
            console.settings[4]['home']['raw_method'] = 35
            console.settings[4]['velocity']['raw_speed'] = 60
            plan = run.scenario['restoration_plan']
            with self.subTest(fault=fault), patch.object(scenarios.records, 'readback',
                                                         side_effect=lambda c, s, **kw: (s['baseline'], {})):
                if fault in ('lost stop', 'held', 'serial', 'moving'):
                    with self.assertRaises(probe.BenchError):
                        scenarios._stop_restore(console, live, run, plan, 1)
                else:
                    scenarios._stop_restore(console, live, run, plan, 1)
                self.assertEqual(run.hold_selection, fault not in (None, 'late motion', 'late serial'))
                calls = console.calls
                self.assertEqual([kw['address'] for n, kw in calls if n == 'stop'], [1, 2, 4])
                self.assertEqual([n for n, _ in calls if n.endswith('-restore')],
                                 [] if fault in ('lost stop', 'held') else ['velocity-restore', 'home-restore']
                                 if fault in (None, 'moving', 'late motion', 'late serial') else ['velocity-restore'])
                if not fault:
                    last = max(i for i, (n, _) in enumerate(calls) if n == 'home-restore')
                    self.assertEqual([kw['address'] for n, kw in calls[last:] if n == 'read-state'], [1, 1, 2, 2, 4, 4])
                    self.assertTrue(all(f['restored'] and not f['uncertain'] for f in run.fields.values()))
                if fault == 'late motion':
                    console.state[2]['running'] = True
                if fault == 'late serial':
                    console.serial += 1
                scenarios._finish(console, run, 1)
                self.assertEqual(console.selected, 4 if fault else 1)

    def test_limit_profile_binding_lost_during_cleanup_blocks_the_stage(self):
        class LostBinding(PositionBench):
            def _command(self, name, address, host, driver, kwargs):
                reply = super()._command(name, address, host, driver, kwargs)
                if name == 'motion-profile' and host == ('read',) and self.qualified:
                    reply['original'] = list(reply['current'])
                    reply['serial_generation'] += 1
                if name == 'motion-profile-stage':
                    raise AssertionError('stale profile reached the inverse')
                return reply

        args = self.args(POSITION_RELATION)
        console = LostBinding()
        run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
        live = limits.Live(console, run, fakes.BASELINE, args, run.scenario['facts'], 1, 'L1')
        plan = run.scenario['restoration_plan']
        scenarios._pin_action_profile(live, plan)
        console.qualified = 1
        console.settings[4]['motion-profile'][-1] = 4000
        with self.assertRaises(probe.BenchError):
            scenarios._stop_restore(console, live, run, plan, 1)
        self.assertTrue(run.hold_selection)
        self.assertFalse(any(n in ('motion-profile-stage', 'useaddr') for n, _ in console.calls))

    def test_s4_wrong_first_read_prevents_setup(self):
        args = self.args(case='S4', extra_args=('--polls-only',))
        for name in ('velocity-read', 'home-read'):
            for change in (dict(address=2), dict(operation_id=0), dict(generation=10), dict(host_serial={})):
                console = PositionBench()
                console.faults[name] = change
                run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
                with self.subTest(name=name, change=change), patch.object(scenarios, '_preflight'), \
                        patch.object(limits, 'run_cases') as setup, patch.object(scenarios, '_stop_restore') as restore:
                    with self.assertRaisesRegex(probe.BenchError, 'binding|source'):
                        scenarios._limits(console, args, {}, run, fakes.BASELINE)
                    setup.assert_not_called()
                    restore.assert_not_called()

    def test_s4_in_flow_inverse_requires_the_pins_and_final_configure_reads(self):
        args = self.args(case='S4', extra_args=('--polls-only',))
        for fault in (None, 'missing', 'changed', 'late'):
            console = PositionBench()
            run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
            live = limits.Live(console, run, fakes.BASELINE, args, run.scenario['facts'], 1, 'S4')
            limits.soft_snapshots(live)
            if fault == 'missing':
                del live.snapshots['velocity']
            elif fault == 'changed':
                console.binding += 1
            elif fault == 'late':
                console.faults['read-state'] = dict(host_serial=dict(known=True, generation=10))
            with self.subTest(fault=fault), patch.object(scenarios.records, 'call', return_value=dict(ok=True)) as dispatch:
                if fault is None:
                    self.assertTrue(limits.setting(live, 'drive.soft-limit', 0)['written'])
                    dispatch.assert_called_once()
                    continue
                with self.assertRaisesRegex(probe.BenchError, 'binding|source'):
                    limits.setting(live, 'drive.soft-limit', 0)
                dispatch.assert_not_called()

    def test_identity_and_configuration_drift_refuse_before_layout(self):
        for stop in (False, True):
            relation = dict(POSITION_RELATION, input_functions=[1, 2, 3, 5]) if stop else POSITION_RELATION
            args = self.args(relation, case='S1' if stop else 'L1', stop=stop)
            for kind, field in (('identity', 'raw_version'), ('config', 'encoder_resolution')):
                console = PositionBench()
                console.settings[4][kind][field] += 1
                run = Mock(scenario=scenarios.folder_plan(args, fakes.BASELINE), deviations=[])
                with self.subTest(stop=stop, kind=kind), patch.object(scenarios, '_preflight'), \
                        self.assertRaises(probe.BenchError):
                    (scenarios._stop_inputs if stop else scenarios._limits)(console, args, {}, run, fakes.BASELINE)
                self.assertFalse(any(n in ('move-relative', INSTALL, 'stop') for n, _ in console.calls))
                self.assertFalse(any(n == 'io' and kw['driver_args'][0] == 'set' for n, kw in console.calls))

    def test_stop_input_loss_after_admission_keeps_restoration_unverified(self):
        args = self.args(dict(POSITION_RELATION, input_functions=[1, 2, 3, 5]), case='S1', stop=True)
        console = PositionBench()
        run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())

        def disconnected(*_):
            console.synchronized = False
            raise probe.BenchError('lost console after admission')

        with patch.object(scenarios, '_preflight'), patch.object(stop_inputs, 'wait_running', disconnected):
            scenarios._stop_inputs(console, args, {}, run, fakes.BASELINE)
        detail = run.folder.write_json.call_args.args[1]
        self.assertIn('lost console', detail['error'])
        self.assertTrue(run.hold_selection)
        self.assertNotIn('restoration', detail)
        self.assertNotIn('action_readback', detail['snapshots'])
        self.assertEqual(detail['snapshots']['action_profile']['original'], console.original)
        self.assertEqual([name for name, _ in console.calls if name in (INSTALL, 'move-relative', 'stop')],
                         [INSTALL, 'move-relative'])
        self.assertFalse(any(o['ons'] for o in console.outputs.values()))

    def test_selected_restore_records_each_field_against_the_original(self):
        class RefusingBench(PositionBench):
            def begin(self, name, **kwargs):
                self.qualified = 0
                return super().begin(name, **kwargs)

        args = self.args(POSITION_RELATION)
        console = RefusingBench()
        run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
        with patch.object(scenarios, '_preflight'):
            scenarios._limits(console, args, {}, run, fakes.BASELINE)
        snapshots = run.folder.write_json.call_args.args[1]['snapshots']
        for key in scenarios.PROFILE_KEYS:
            row = run.fields[(4, key, None)]
            self.assertTrue(row['restored'] and not row['uncertain'])
            self.assertEqual(row['ending'], row['baseline'])
            self.assertEqual(row['profile_ids'], [snapshots['action_profile']['id'], snapshots['action_readback']['id']])
        self.assertEqual(run.fields[(4, 'profile.target', None)]['ending'], console.original[4:6])

    def test_refused_after_setup_stops_and_restores_without_retry(self):
        class RevokedBeforeAdmission(PositionBench):
            def begin(self, name, **kwargs):
                self.qualified = 0
                return super().begin(name, **kwargs)

        for case in ('L1', 'L6', 'S1', 'S6'):
            stop = case.startswith('S')
            relation = dict(POSITION_RELATION, input_functions=[1, 2, 3, 5]) if stop else POSITION_RELATION
            args = self.args(relation, case=case, stop=stop)
            console = RevokedBeforeAdmission()
            run = Mock(scenario=scenarios.folder_plan(args, fakes.BASELINE), deviations=[])
            with patch.object(scenarios, '_preflight'), patch.object(stop_inputs, 'observe') as observe:
                (scenarios._stop_inputs if stop else scenarios._limits)(console, args, {}, run, fakes.BASELINE)
            observe.assert_not_called()
            self.assertTrue(run.verdict.called)
            self.assertFalse(any(c.args[2] == 'PASS' for c in run.verdict.call_args_list))
            label, detail = run.folder.write_json.call_args.args
            self.assertEqual(label, 'stop_inputs.json' if stop else 'limits.json')
            trial, = detail['trials'] if stop else detail['cases'][case]['trials']
            self.assertEqual(trial['refused'], dict(ok=False, address=4, operation_id=0,
                                                    result='unavailable', reason='start_speed_relation'))
            steps = [(n, kw['address']) for n, kw in console.calls if n in (INSTALL, 'move-relative', 'stop')]
            self.assertEqual(steps, [(INSTALL, None), ('move-relative', 4), ('stop', 1), ('stop', 2), ('stop', 4)])
            writes = [kw['driver_args'] for n, kw in console.calls if n == 'io' and kw['driver_args'][0] == 'set']
            x3 = [('set', 'x3', '5'), ('set', 'x3', '0')] if stop else []
            self.assertEqual(writes, [('set', 'y0', '2'), *x3, ('set', 'y0', '0')])
            self.assertEqual(console.io(4), fakes.POWER_UP)
            if case == 'S6':
                # This deliberate race asserts X3 before requesting a move.
                self.assertEqual(console.outputs['mosfet2']['ons'], 1)
                self.assertFalse(console.outputs['mosfet2']['active'])
                self.assertNotIn('outcome_class', trial)
            else:
                self.assertFalse(any(o['ons'] for o in console.outputs.values()))
            self.assertTrue(all(r['restored'] and not r['uncertain'] for r in detail['restoration']))
            snaps = detail['snapshots']
            pin = snaps['action_profile']
            self.assertEqual(snaps['action_readback']['current'], pin['original'])
            self.assertEqual(snaps.get('layout_release'), pin['id'] if stop else None)
            profile_ids = [i for i, (n, kw) in enumerate(console.calls, 1)
                           if n == 'motion-profile' and kw['host_args'] == ('read',)]
            self.assertEqual([pin['id'], snaps['profile']['id']], profile_ids[:2])
            record = snaps['position_relation']
            self.assertEqual(record['evidence'], relation)
            self.assertEqual(record['checks'][0]['profile_id'], profile_ids[1])
            self.assertEqual(record['receipt']['configuration_generation'], 16 if stop else 15)

    def live(self, address=4, *, required=True):
        relation = dict(POSITION_RELATION, address=address)
        args = self.args(relation if required else None, address)
        plan = scenarios.folder_plan(args, fakes.BASELINE)
        console = PositionBench(address)
        console.required = required
        live = limits.Live(console, Mock(), fakes.BASELINE, args, plan['facts'], 3, 'L1')
        scenarios._pin_action_profile(live, plan['restoration_plan'], address)
        console.configuration += 1  # Y0 setup
        console.calls.clear()
        return live

    def test_l6_only_delays_the_limit_pulse_and_still_requires_running(self):
        for stimulus, delay in ((True, 1.0), (False, 0.0)):
            live = self.live()
            with patch.object(limits.stop, 'wait_running', return_value=False) as wait:
                with self.assertRaisesRegex(probe.BenchError, 'no RUNNING'):
                    limits.move_trial(live, 'positive', 4000 if stimulus else 1000, 3000, 1.0, stimulus=stimulus)
                self.assertEqual(wait.call_args.args[2], delay)

    def test_l1_installs_once_on_current_binding_and_retains_original(self):
        for address in (4, 1):
            live = self.live(address)
            pin = copy.deepcopy(live.snapshots['action_profile'])
            with patch.object(limits.stop, 'wait_running', return_value=False):
                with self.assertRaisesRegex(probe.BenchError, 'no RUNNING'):
                    limits.move_trial(live, 'positive', 4000, 100, .1)
            self.assertEqual([name for name, _ in live.console.calls],
                             ['wiring', 'read-identity', 'read-config', 'io', 'read-state', 'read-state',
                              'motion-profile', 'wiring', 'bench', INSTALL, 'io', 'read-config', 'read-state',
                              'move-relative'])
            self.assertEqual(live.console.calls[-1][1]['move_args'], ('4000', 'steps', 'native', '60', 'configured'))
            self.assertEqual(live.console.calls[9][1]['host_args'], ('30', '47', str(address), '9', '15', '3'))
            proof = live.snapshots['position_relation']
            self.assertEqual(proof['evidence'], dict(POSITION_RELATION, address=address))
            self.assertEqual(proof['receipt']['qualified_us'], live.console.qualified)
            live.console.settings[address]['motion-profile'][-1] += 20
            limits.motion_ready(live)
            self.assertEqual(live.snapshots['action_profile'], pin)
            self.assertEqual(len([1 for n, _ in live.console.calls if n == INSTALL]), 1)
            live.console.qualified = 0  # revoked by possible stage, even when word 30 survives
            with self.assertRaisesRegex(probe.BenchError, 'start_speed_relation'):
                limits.motion_ready(live)
            self.assertEqual(len([1 for n, _ in live.console.calls if n == INSTALL]), 1)

    def test_no_forget_or_second_read_on_failed_profile_refresh(self):
        for address in (4, 1):
            live = self.live(address)
            pin = copy.deepcopy(live.snapshots['action_profile'])
            live.console.faults['motion-profile'] = dict(ok=False, result='unavailable')
            with self.assertRaises(probe.BenchError):
                limits.motion_ready(live)
            self.assertEqual([kw['host_args'] for n, kw in live.console.calls if n == 'motion-profile'], [('read',)])
            self.assertEqual(live.snapshots['action_profile'], pin)

    def test_held_stop_checks_the_selected_drive_after_group_setup_before_pulse(self):
        class GroupSetup(PositionBench):
            def _command(self, name, address, host, driver, kwargs):
                if name == 'group-set':
                    self.binding += 1
                    return dict(ok=True)
                if name in ('home-qualification-install', 'velocity-qualification-install'):
                    return dict(ok=True)
                return super()._command(name, address, host, driver, kwargs)

        args = self.args(dict(POSITION_RELATION, input_functions=[1, 2, 3, 5]), case='S5', stop=True)
        plan = scenarios.folder_plan(args, fakes.BASELINE)
        console = GroupSetup()
        live = stop_inputs.Live(console, Mock(), fakes.BASELINE, args, plan['facts'], 3)
        scenarios._pin_action_profile(live, plan['restoration_plan'])
        console.command('io', driver_args=('set', 'x3', '5'), address=4)
        with patch.object(probe, 'install_input_facts'), patch.object(stop_inputs, 'pulse') as pulse:
            with self.assertRaisesRegex(probe.BenchError, 'selected binding changed'):
                stop_inputs.held_trial(live, 5, 3000)
            pulse.assert_not_called()
        self.assertFalse(any(name == INSTALL for name, _ in console.calls))

    def test_refuse_drift_or_stale_proof_without_install_move_or_pulse(self):
        for name, fault in [('read-identity', dict(address=2)), ('read-identity', dict(identity={})),
                            ('read-config', dict(generation=8)), ('io', dict(configuration_generation=14)),
                            ('io', dict(observation=dict(raw=[0, 1, 2, 3, 5, 0, 0, 0, 0]))),
                            ('read-state', dict(host_serial=dict(known=True, generation=4))),
                            ('motion-profile', dict(closure_qualified=False)), ('motion-profile', dict(delivered_us=1)),
                            ('motion-profile', dict(configuration_generation=14)),
                            ('motion-profile', dict(original=[30, 100, 100, 60, 0, 4000])),
                            ('motion-profile', dict(current=[29, 100, 100, 60, 0, 5000])),
                            ('motion-profile', dict(current=[30, 100])), ('motion-profile', dict(write_execution_unknown=True))]:
            with self.subTest(name=name, fault=fault):
                live = self.live()
                live.console.faults[name] = fault
                with self.assertRaises(probe.BenchError):
                    limits.move_trial(live, 'positive', 4000, 100, .1)
                self.assertFalse({INSTALL, 'move-relative'} & {n for n, _ in live.console.calls})
                self.assertFalse(any(o['ons'] for o in live.console.outputs.values()))

    def test_lost_binding_on_unrevoked_drive_cannot_fall_back_to_startup(self):
        live = self.live()
        live.console.required = False
        limits.motion_ready(live)
        live.console.binding += 2
        live.console.qualified = 0
        with self.assertRaisesRegex(probe.BenchError, 'start_speed_relation'):
            limits.motion_ready(live)
        self.assertEqual(len([1 for n, _ in live.console.calls if n == INSTALL]), 1)

    def test_require_current_stopped_state_on_the_observed_configuration(self):
        for index, fault in [(0, dict(positive_soft_limit=True)), (1, dict(unknown_input_bits=32)),
                             (2, dict(config_operation_id=0))]:
            live = self.live()
            live.console.state_faults[index] = fault
            with self.subTest(fault=fault), self.assertRaises(probe.BenchError):
                limits.motion_ready(live)
            self.assertFalse(any(n == INSTALL for n, _ in live.console.calls))

    def test_invalid_or_expired_receipt_is_not_renewed(self):
        for fault in (dict(ok=False, result='binding_changed'), dict(address=1), dict(serial_generation=9),
                      dict(qualified_us=99_000_000), dict(maximum_age_us=40_000), dict(maximum_age_us=60_000)):
            live = self.live()
            live.console.faults[INSTALL] = fault
            with self.subTest(fault=fault), self.assertRaises(probe.BenchError):
                limits.move_trial(live, 'positive', 4000, 100, .1)
            with self.assertRaises(probe.BenchError):
                limits.motion_ready(live)
            self.assertEqual([n for n, _ in live.console.calls if n in (INSTALL, 'move-relative')], [INSTALL])
            self.assertFalse(any(o['ons'] for o in live.console.outputs.values()))
        live = self.live()
        live.console.faults[INSTALL] = dict(maximum_age_us=60_001)
        limits.motion_ready(live)
        stop_inputs.pre_start(live)
        self.assertEqual(live.console.now_us - live.console.qualified, 60_000)

    def test_controller_delay_during_install_or_final_reads_blocks_the_move(self):
        for delayed in (INSTALL, 'read-config'):
            live = self.live()
            original = live.console._command

            def slow(name, *args):
                if name == delayed and (name == INSTALL or live.console.qualified):
                    live.console.now_us += 1_100_000
                return original(name, *args)
            live.console._command = slow
            with self.subTest(delayed=delayed), self.assertRaisesRegex(probe.BenchError, 'stale'):
                limits.move_trial(live, 'positive', 4000, 100, .1)
            self.assertEqual([n for n, _ in live.console.calls if n in (INSTALL, 'move-relative')], [INSTALL])
            self.assertFalse(any(o['ons'] for o in live.console.outputs.values()))

    def test_last_io_and_config_can_still_block_admission(self):
        live = self.live()
        limits.motion_ready(live)
        live.console.io(4)[4] = 5
        with self.assertRaisesRegex(probe.BenchError, 'start_speed_relation'):
            stop_inputs.pre_start(live)
        self.assertEqual([n for n, _ in live.console.calls[-3:]], ['io', 'read-config', 'read-state'])

    def test_planned_soft_limit_exit_keeps_the_restore_source(self):
        # Exercise the unchanged startup policy with a synthetic word outside the drive 4 hold.
        baseline = copy.deepcopy(fakes.BASELINE)
        baseline["drives"]["4"]["reads"]["motion-profile"]["raw"][0] = 31
        args = self.args(case='S2', extra_args=('S7',))
        plan = scenarios.folder_plan(args, baseline)
        console = PositionBench()
        console.settings[4]['motion-profile'][0] = console.original[0] = 31
        console.required = False
        live = limits.Live(console, Mock(), baseline, args, plan['facts'], 3, 'S2')
        scenarios._pin_action_profile(live, plan['restoration_plan'])
        pin = copy.deepcopy(live.snapshots['action_profile'])
        console.settings[4]['config']['soft_limit_enable'] = 1
        console.configuration += 1
        limits.motion_ready(live)
        console.settings[4]['motion-profile'][-1] = 400
        scenarios.position.before_disable(live)
        console.settings[4]['config']['soft_limit_enable'] = 0
        console.configuration += 1
        console.original = list(console.settings[4]['motion-profile'])
        limits.motion_ready(live)
        self.assertEqual(live.snapshots['action_profile'], pin)
        self.assertEqual(live.snapshots['before_disable']['current'], console.original)
        self.assertEqual([kw['host_args'] for n, kw in console.calls if n == 'motion-profile'],
                         [('read',), ('forget',), ('read',), ('read',), ('forget',), ('read',)])
        self.assertFalse(any(n == INSTALL for n, _ in console.calls))


class LimitsOtherDrivesTest(unittest.TestCase):
    """Wired bench 11 bench step 1: drives 1 and 2 repeat L1, L3 and S4 with polls only."""

    def args(self, *extra):
        return scenarios.arguments(['--scenario', 'limits', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--image-level', '20', *extra])

    def test_plan_writes_only_the_selected_drive(self):
        for address in (1, 2):
            args = self.args('--address', str(address), '--polls-only', '--cases', 'L1', 'L3', 'S4')
            plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))
            self.assertEqual({e['drive'] for e in plan['write_list']}, {address})
            keys = {e['key'] for e in plan['write_list']}
            self.assertNotIn('io.y0', keys)
            self.assertTrue({'profile.target', 'drive.soft-limit', 'homing.auxiliary', 'jog.speed'} <= keys)
            self.assertTrue(plan['restoration_plan']['admissible'], plan['restoration_plan']['refused'])
            self.assertEqual({s['drive'] for s in plan['restoration_plan']['steps']}, {address})
            self.assertEqual(plan['bounds']['address'], address)
            self.assertEqual([c['required_levels'] for c in plan['cases']], [['drive-reported']] * 3)
        args = self.args('--address', '2', '--polls-only', '--cases', 'S4', '--over-limit', '1')
        plan = scenarios.folder_plan(args, scenarios.records.load_baseline(args.baseline))
        self.assertEqual({(e['drive'], e['candidate']) for e in plan['write_list'] if e['key'] == 'drive.over-limit'},
                         {(2, 1)})

    def test_limit_plan_names_only_requested_stimuli(self):
        def commands(*cases):
            args = self.args('--address', '4', '--polls-only', '--cases', *cases)
            plan = scenarios.folder_plan(args, scenarios.records.load_baseline())
            self.assertNotIn('controller-timestamped', plan['expected_evidence'])
            return ' '.join(plan['commands'])
        s4 = commands('S4')
        self.assertIn('1000 ms', s4)
        self.assertNotIn('bench on', s4)
        positions = commands('S1', 'S2', 'S3', 'S6')
        self.assertIn('position-clear', positions)
        self.assertNotIn('velocity', positions)
        self.assertNotIn('bench on', positions)
        self.assertIn('4000 ms', commands('L5a'))
        self.assertIn('bench on', commands('L1'))

    def test_mode_one_never_runs_s4_before_l1_or_from_an_unchecked_plan(self):
        for cases in (['L1', 'S4'], ['S4', 'L1'], ['S4'], ['L4']):
            live = self.live(4, polls_only=False)
            live.args.over_limit = None if cases == ['L4'] else 1
            with self.subTest(cases=cases), patch.object(limits.stop, 'write_setting') as assign, \
                    patch.object(limits.records, 'use_drive'), patch.object(limits, 'require_headroom'), \
                    patch.object(limits.records, 'check_input_agreement', return_value={'verdict': 'PASS'}), \
                    patch.object(limits, 'set_over_limit') as setting, patch.object(limits, 'run_soft_velocity') as run:
                with self.assertRaisesRegex(probe.BenchError, 'mode 1'):
                    limits.run_cases(live, live.args, cases)
                assign.assert_not_called()
                run.assert_not_called()
                setting.assert_not_called()

    def test_l9_moving_member_and_unknown_group_stop_hold_cleanup(self):
        args = self.args('--address', '4', '--cases', 'L9')
        args.plan_only = False
        board, opener = Mock(), Mock()
        with self.assertRaisesRegex(probe.BenchError, 'L9 is plan-only'):
            scenarios.run_folder(args, check_board=board, port_opener=opener)
        board.assert_not_called()
        opener.assert_not_called()
        args.plan_only = True
        for loss in (True, False):
            run = scenarios._Run(scenarios.folder_plan(args, fakes.BASELINE), Mock())
            self.assertFalse(run.scenario['restoration_plan']['admissible'])
            run.original = 1
            console = Mock(synchronized=True)
            console.begin.return_value = Mock(accepted=True, address=4, operation_id=10)
            console.wait.return_value = dict(members=[])
            live = limits.Live(console, run, fakes.BASELINE, args, {}, 1, 'L9')

            def command(name, **kwargs):
                if name == 'group-read-state':
                    return dict(ok=True)
                if name == 'group-stop':
                    if loss:
                        raise probe.BenchError('lost group stop')
                    return dict(ok=False, count=3, members=[
                        dict(address=a, uncertain=a == 2, execution='unknown' if a == 2 else 'acknowledged',
                             outcome='observed', completion='observed') for a in (1, 2, 4)])
                if name == 'io':
                    return dict(ok=True, observation=dict(raw=[]), operation_id=kwargs['address'])
                raise AssertionError(name)

            def moving(*_):
                live.samples.extend(dict(address=a, speed=60 if a == 2 else 0, motion=4 if a == 2 else 0)
                                    for a in (1, 2, 4))

            console.command.side_effect = command
            with self.subTest(loss=loss), patch.object(live, 'state', return_value=None), \
                    patch.object(live, 'checked', side_effect=command), patch.object(limits, 'pulse', return_value=(1, 2)), \
                    patch.object(limits, 'off_us', return_value=2), patch.object(limits.stop, 'observe', moving), \
                    patch.object(limits.records, 'restore') as restore, \
                    patch.object(limits.stop, 'reconcile', side_effect=probe.BenchError('repeat stop')) as reconcile:
                with self.assertRaises(probe.BenchError):
                    limits.group_trial(live, 'positive', 4000, 3000, 0)
                self.assertTrue(live.stop_unconfirmed)
                with self.assertRaisesRegex(probe.BenchError, 'unconfirmed stop'):
                    scenarios._stop_restore(console, live, run, run.scenario['restoration_plan'], 1)
                self.assertTrue(run.hold_selection)
                reconcile.assert_not_called()
                restore.assert_not_called()
                self.assertEqual([c.args[0] for c in console.command.call_args_list], ['group-stop'])

    def test_soft_refusals_require_no_operation_and_live_traffic_counts(self):
        for cid, reason in [('S3', 'soft_limit_endpoint'), ('S6', 'soft_limit_state_unknown')]:
            def verdict(move, cleared=True):
                row = move if cid == 'S3' else dict(
                    move=move, clear=dict(ok=cleared, outcome='observed', execution='acknowledged'),
                    recover=dict(bind=dict(axis_after_enable=dict(known=True))))
                run = Mock()
                limits.soft_verdicts(run, cid, dict(soft=dict(cases={cid: row})), None)
                return run.verdict.call_args.args[2]
            refusal = dict(ok=False, result='unavailable', reason=reason, operation_id=0, purpose='motion')
            idle = dict(motion=3, position=0, speed=0, alarm=0, inputs=0, address=4)
            move = dict(admitted=False, refused=refusal, debug_observed=[36, 36], debug_modes=['decoded'] * 2,
                        before=idle, state=idle)
            self.assertEqual(verdict(move), 'PASS')
            for change in (dict(debug_observed=[None, None]), dict(debug_modes=['off'] * 2),
                           dict(debug_observed=[36, 37]), dict(admitted=True),
                           dict(refused=dict(refusal, operation_id=11)), dict(refused=dict(refusal, operation_id=None)),
                           dict(before=dict(idle, inputs=2)), dict(state=dict(idle, position=3)),
                           dict(state=dict(idle, motion=6, speed=60))):
                with self.subTest(cid=cid, change=change):
                    self.assertEqual(verdict(dict(move, **change)), 'FAIL')
            if cid == 'S6':
                self.assertEqual(verdict(move, False), 'FAIL')

    def test_soft_flow_does_not_continue_after_failed_move_or_clear(self):
        live = self.live(4)
        live.checked = Mock(return_value=dict(ok=True))
        live.call = Mock(return_value=dict(ok=False, execution='unknown'))
        with patch.object(limits, 'soft_setup'), patch.object(limits, 'soft_restore'), patch.object(limits, 'bind'), \
                patch.object(limits, 'soft_state') as state, patch.object(limits, 'unbind') as unbind, \
                patch.object(limits.stop, 'reconcile') as stop, \
                patch.object(limits, 'absolute_move', return_value=dict(admitted=True, terminal=dict(
                    ok=False, uncertain=True))) as move:
            with self.assertRaises(probe.BenchError):
                limits.run_soft(live, ['S2', 'S6'])
            move.assert_called_once_with(live, 400)
            move.reset_mock()
            state.return_value = dict(motion=6, position=0, speed=60, alarm=0, inputs=0, address=4)
            with self.assertRaises(probe.BenchError):
                limits.run_soft(live, ['S6'])
            live.call.assert_not_called()
            stop.assert_called_once_with(live, [4])
            state.return_value = dict(state.return_value, motion=3, speed=0)
            with self.assertRaises(probe.BenchError):
                limits.run_soft(live, ['S6'])
            live.call.assert_called_once_with('position-clear', address=4)
            move.assert_not_called()
            unbind.assert_not_called()

    def test_soft_move_needs_a_stationary_homed_endpoint(self):
        state = dict(motion=3, position=401, speed=0, alarm=0, inputs=0, address=4)
        terminal = dict(ok=True, completion='observed', outcome='observed', uncertain=False,
                        execution='acknowledged', setup_execution='acknowledged')
        move = dict(target=400, admitted=True, state=state, terminal=terminal)
        self.assertTrue(limits.soft_move_complete(move))
        for change in (dict(motion=1), dict(inputs=4), dict(position=405), dict(speed=1)):
            self.assertFalse(limits.soft_move_complete(dict(move, state=dict(state, **change))))

    def test_soft_refusal_observes_traffic_and_stops_unexpected_admission(self):
        for admitted in (False, True):
            live = self.live(4)
            live.console = Mock(synchronized=True)
            live.console.begin.return_value = Mock(accepted=admitted, operation_id=42 if admitted else 0)
            live.console.wait.return_value = dict(ok=False, result='unavailable', reason='soft_limit_endpoint',
                                                  operation_id=0, purpose='motion')
            off, decoded = dict(mode='off', observed=2), dict(mode='decoded', observed=36)
            live.checked = Mock(side_effect=[off, decoded, decoded] + ([] if admitted else [decoded]) + [off])
            sample = dict(address=4, position_words=[0, 0], motion=3, inputs=0, speed=0, alarm=0)
            with patch.object(limits, 'motion_ready'), patch.object(limits.stop, 'pre_start', return_value={'state': sample}), \
                    patch.object(limits, 'soft_setup'), patch.object(limits, 'bind'), patch.object(limits, 'soft_restore'), \
                    patch.object(limits, 'soft_state', return_value=limits.flags(sample)), \
                    patch.object(limits.stop, 'reconcile') as stop:
                if admitted:
                    with self.assertRaisesRegex(probe.BenchError, 'unexpected admission'):
                        limits.run_soft(live, ['S3'])
                    stop.assert_called_once_with(live, [4])
                    live.console.wait.assert_called_once_with(live.console.begin.return_value, release=True)
                    run = Mock()
                    limits.soft_verdicts(run, 'S3', dict(soft=live.partial_soft), 'unexpected admission')
                    self.assertEqual(run.verdict.call_args.args[2], 'FAIL')
                else:
                    move = limits.run_soft(live, ['S3'])['cases']['S3']
                    self.assertEqual(move['debug_observed'], [36, 36])
                    stop.assert_not_called()
                live.console.begin.assert_called_once()
                live.checked.assert_called_with('debug', host_args=('off',))

    def test_limit_off_needs_a_matching_controller_observation(self):
        live = self.live(4)
        output = dict(name='relay2', on_us=100, active=False, off_us=3000100, hold_ms=3000, off_reason='hold_elapsed')
        view = dict(ok=True, now_us=3000200, outputs=[output])
        live.views = [view]
        self.assertEqual(limits.off_us(live, 'positive', 100, 3000), 3000100)
        for last in (dict(view, ok=False), dict(view, outputs=[]),
                     *(dict(view, outputs=[dict(output, **change)]) for change in
                       (dict(active=True), dict(on_us=99), dict(off_us=0), dict(off_us=3000300),
                        dict(off_us=3000099), dict(off_reason='timer_fault'), dict(hold_ms=1)))):
            live.views = [view, last]
            with self.subTest(last=last), self.assertRaises(probe.BenchError):
                limits.off_us(live, 'positive', 100, 3000)

    def test_lost_limit_disable_is_not_replayed_or_followed_by_pair_writes(self):
        args = self.args('--address', '2', '--polls-only', '--cases', 'S4')
        baseline = scenarios.records.load_baseline()
        facts = scenarios._facts(args)
        _, plan, *_ = scenarios._limits_plan(args, baseline, facts)
        plan['steps'] = [s for s in plan['steps'] if s['key'].startswith('drive.')]
        self.assertEqual(plan['steps'][0]['key'], 'drive.soft-limit')
        live = limits.Live(Mock(), Mock(), baseline, args, facts, 5, 'S4')
        live.console.command.return_value = dict(ok=True, execution='acknowledged', outcome='observed')
        idle = dict(state_blocks=[dict(block=1, raw_inputs=0)])
        with patch.object(scenarios.records, 'use_drive'), patch.object(scenarios.records, 'enabled_idle', return_value=idle), \
                patch.object(scenarios.records, 'readback', return_value=(1, {})), \
                patch.object(scenarios.records, 'apply_write', return_value=dict(
                    written=False, uncertain=True, reply={}, result={})) as write:
            with self.assertRaises(probe.BenchError):
                limits.setting(live, 'drive.soft-limit', 0)
            results = scenarios._stop_restore(live.console, live, live.run, plan, 5, owner=2)
        write.assert_called_once()
        self.assertTrue(live.run.hold_selection and results[0]['uncertain'])
        self.assertEqual(len(results), 3)
        self.assertFalse(any(r['written'] or r['restored'] for r in results))

    def test_s4_rejects_contradictory_or_missing_stop_evidence(self):
        def witness(motion, inputs=0, alarm=0):
            payload = bytes([4, 3, 4 if inputs is None else 6, 0, alarm, 0, motion])
            if inputs is not None:
                payload += bytes([0, inputs])
            return dict(raw_hex=(payload + probe.wire_crc(payload).to_bytes(2, 'little')).hex())

        end = dict(positive_flag=True, negative_flag=False, running=False, speed=0, motion=35, address=4, inputs=0,
                   position=563, homed=True, alarm=0, released=False, alarm_bit=False)
        terminal = dict(ok=False, detail=29, needs_stop=False, stop_outcome='observed', stop_completion='observed',
                        execution='acknowledged', setup_execution='acknowledged', raw_motion=35, raw_alarm=0,
                        outcome='reply_error', limit_inputs=dict(observed=False), address=4, native_rpm=60,
                        status='ILLEGAL_VALUE', failure_evidence=witness(38), last_observation=witness(35),
                        stop_observation=witness(35, None))
        start = dict(end, motion=2, positive_flag=False, position=0)
        running = dict(start, motion=6, running=True, speed=60)
        positive = dict(rpm=60, admitted=True, start=start, samples=[running, end], end=end,
                        exit_state=end, terminal=terminal)
        neg_end = dict(end, position=-563, motion=67, positive_flag=False, negative_flag=True)
        negative = dict(positive, rpm=-60, terminal=dict(terminal, raw_motion=67, native_rpm=-60,
                        failure_evidence=witness(70), last_observation=witness(67), stop_observation=witness(67, None)),
                        samples=[dict(running, speed=65536 - 60), neg_end], end=neg_end, exit_state=neg_end)

        def verdict(a, b):
            run = Mock()
            detail = dict(soft_velocity=dict(runs=[dict(velocity=a), dict(velocity=b)]))
            limits.soft_verdicts(run, 'S4', detail, None)
            return run.verdict.call_args.args[2]
        self.assertEqual(verdict(positive, negative), 'PASS')
        # Wired 11 mode 0. Read 383 still differed. Reads 384 and 385 agreed before stop 386.
        late = dict(negative, samples=[negative['samples'][0], dict(neg_end, position=-564)])
        self.assertEqual(verdict(positive, late), 'PASS')
        for change in (None, dict(end, motion=3), dict(end, address=2), dict(end, speed=1),
                       dict(end, position=562), dict(end, inputs=2), dict(end, alarm=5)):
            self.assertEqual(verdict(dict(positive, exit_state=change), negative), 'FAIL')
        for bad in (dict(positive, end=dict(end, **change)) for change in
                    (dict(negative_flag=True), dict(motion=3), dict(running=True), dict(speed=1),
                     dict(alarm=5), dict(position=-563), dict(position=1000), dict(homed=False), dict(inputs=2))):
            self.assertEqual(verdict(bad, negative), 'FAIL')
        self.assertEqual(verdict(positive, positive), 'FAIL')
        for change in (dict(needs_stop=True), dict(raw_motion=67), dict(execution='unknown'), dict(status='OK'),
                       dict(failure_evidence=witness(70)), dict(failure_evidence=witness(102)),
                       dict(failure_evidence=witness(38, 2)), dict(last_observation=witness(67)),
                       dict(stop_observation=witness(66, None)), dict(stop_observation=witness(34, None, alarm=5)),
                       dict(setup_execution='unknown'), dict(limit_inputs=dict(observed=True))):
            self.assertEqual(verdict(dict(positive, terminal=dict(terminal, **change)), negative), 'FAIL')
        for samples in ([], [running, end, running], [dict(running, motion=70)],
                        [dict(running, speed=65536 - 60), end], [dict(running, position=-120), end],
                        [running, end, dict(end, motion=3), end]):
            self.assertEqual(verdict(dict(positive, samples=samples), negative), 'FAIL')

    def test_s4_exit_requires_each_transition_before_next_write(self):
        held = dict(motion=34, position=564, inputs=0, alarm=0, speed=0, address=4,
                    running=False, alarm_bit=False, positive_flag=True, negative_flag=False, released=False)
        released = dict(held, motion=16, released=True, positive_flag=False)
        enabled = dict(released, motion=0, released=False, position=558)
        steps = [held, held, released, enabled]
        for i, change in enumerate((dict(motion=38, speed=60), dict(inputs=2), dict(motion=34), dict(alarm=5))):
            live = self.live(4)
            live.checked = Mock(return_value=dict(ok=True, outcome='observed', execution='acknowledged'))
            with self.subTest(i=i), patch.object(limits.time, 'sleep'), \
                    patch.object(limits.stop, 'reconcile'), \
                    patch.object(limits, 'soft_state', side_effect=steps[:i] + [dict(steps[i], **change)]), \
                    self.assertRaises(probe.BenchError):
                limits.unbind(live, initial=held)
            self.assertEqual(live.checked.call_count, i + 1)

    def test_held_limit_stops_unexpected_start_before_waiting(self):
        baseline = dict(address=4, position_words=[0, 100], motion=1, inputs=0, speed=0, alarm=0)
        for admit_at in range(4):
            live = self.live(4)
            live.snapshots['profile'] = dict(current=[30])
            live.state = Mock(return_value=dict(baseline, inputs=2))
            live.view = Mock(return_value=dict(outputs=[dict(name='relay2', active=True, on_us=42)]))
            live.checked = Mock(return_value=dict(mode='decoded', observed=31))
            live.console = Mock(synchronized=True)
            refused = Mock(accepted=False, operation_id=0)
            admitted = Mock(accepted=True, operation_id=78)
            live.console.begin.side_effect = [refused] * admit_at + [admitted]
            sequence = []

            def wait(handle, release=False):
                if handle.accepted:
                    sequence.append(('wait', handle.operation_id, release))
                    return dict(operation_id=78, outcome='interrupted')
                return dict(ok=False, result='unavailable', reason='limit_input_active',
                            terminal='x1', address=4, purpose='motion', operation_id=0)
            live.console.wait.side_effect = wait
            live.call = lambda name, **kwargs: wait(live.console.begin(name, **kwargs), release=True)
            with self.subTest(admit_at=admit_at), patch.object(limits.stop, 'motion_ready'), \
                    patch.object(limits, 'pin_velocity'), patch.object(limits, 'pulse', return_value=(42, 4000042)), \
                    patch.object(limits.stop, 'pre_start', return_value={'state': baseline}), \
                    patch.object(limits.stop, 'reconcile', side_effect=lambda _, a: sequence.append(('stop', a))):
                with self.assertRaisesRegex(probe.BenchError, 'unexpected admission'):
                    limits.held_trial(live, 'positive', 4000)
                self.assertEqual(sequence, [('stop', [4]), ('wait', 78, True)])
                self.assertEqual(live.console.begin.call_count, admit_at + 1)
                self.assertEqual(live.events[-1]['operation_id'], 78)
                self.assertEqual(live.events[-1]['terminal']['outcome'], 'interrupted')

    def test_held_limit_rejects_bad_baseline_before_pulse(self):
        baseline = dict(address=4, position_words=[0, 100], motion=1, inputs=0, speed=0, alarm=0)
        for change in (dict(motion=4), dict(speed=60), dict(alarm=5), dict(inputs=2), dict(motion=34)):
            live = self.live(4)
            live.console = Mock(synchronized=True)
            live.checked = Mock(return_value=dict(mode='off'))
            with self.subTest(change=change), patch.object(limits.stop, 'motion_ready'), \
                    patch.object(limits, 'pin_velocity'), patch.object(limits, 'pulse') as pulse, \
                    patch.object(limits.stop, 'pre_start', return_value={'state': dict(baseline, **change)}), \
                    patch.object(limits.stop, 'reconcile') as stop:
                with self.assertRaises(probe.BenchError):
                    limits.held_trial(live, 'positive', 4000)
                pulse.assert_not_called()
                live.console.begin.assert_not_called()
                if change.get('motion') == 4 or change.get('speed'):
                    stop.assert_called_once_with(live, [4])
                else:
                    stop.assert_not_called()

    def test_stationary_checks_stop_the_moving_drive_first(self):
        for cid, address in [('L5a', 4), ('L10', 2)]:
            live = self.live(4)
            live.select(cid)
            moving = dict(address=address, motion=4, alarm=0, speed=60, position_words=[0, 100])
            with patch.object(limits.stop.Live, 'state', return_value=moving), \
                    patch.object(limits.stop, 'reconcile') as stop, self.assertRaises(probe.BenchError):
                limits.Live.state(live, address)
            stop.assert_called_once_with(live, [address])

    def test_incomplete_held_limit_session_cannot_pass(self):
        def held(limit):
            spec = limits.LIMITS[limit]
            return dict(limit=limit, still_held=True, off_us=4100000,
                        refusals=[dict(label=label, ok=False, result='unavailable', reason='limit_input_active',
                                       observed_before=42, observed_after=42, tx_records=0, operation_id=0,
                                       debug_modes=['decoded', 'decoded'],
                                       terminal=spec['terminal'], address=4, purpose='motion')
                                  for label in ('move +500', 'move -500', 'velocity +60', 'velocity -60')])
        trial = held('positive')
        for trials, error, expected in (([trial], None, 'FAIL'), ([trial], 'missing OFF', 'FAIL'),
                                        ([trial, held('negative')], None, 'PASS')):
            run = Mock()
            limits.case_verdicts(run, 'L5a', dict(cases=dict(L5a=dict(trials=trials))), error)
            self.assertEqual(run.verdict.call_args.args[2], expected)
        for change in (dict(terminal='x2'), dict(address=1), dict(result='busy'), dict(observed_after=43),
                       dict(label='move -500'), dict(tx_records=None), dict(operation_id=1), dict(operation_id=None),
                       dict(debug_modes=['off', 'decoded']), dict(debug_modes=['decoded', 'off']), dict(debug_modes=None)):
            trial = held('positive')
            trial['refusals'][0].update(change)
            run = Mock()
            limits.case_verdicts(run, 'L5a', dict(cases=dict(L5a=dict(trials=[trial, held('negative')]))), None)
            self.assertEqual(run.verdict.call_args.args[2], 'FAIL', change)

    def limit_trial(self, toward=True):
        def sample(us, position, inputs, speed=0, motion=0):
            return dict(address=4, motion=motion, speed=speed, alarm=0, inputs=inputs,
                        position_words=[0, position], windows=dict(motion=[us, us + 5]))
        end = 6200 if toward else 1000
        samples = [sample(100, 5500 if toward else 4500, 0, 60, 4), sample(210, end, 2, 1),
                   sample(250, end, 2), sample(300, end, 2), sample(450, end, 0), sample(500, end, 0)]
        terminal = dict(operation_id=123, address=4, execution='acknowledged', setup_execution='acknowledged',
                        trigger_evidence=dict(execution_unknown=False), raw_alarm=0, raw_motion=0,
                        limit_inputs=dict(observed=True), ok=not toward, detail=26 if toward else 0,
                        outcome='reply_error' if toward else 'observed',
                        completion='not_observed' if toward else 'observed')
        return dict(address=4, operation_id=123, limit='positive', function=2, input_bit=2, stimulus=True,
                    start_position=5000, toward=toward, steps=4000 if toward else -4000, samples=samples,
                    on_us=200, off_us=400, start_us=50, terminal=terminal, before_reconcile=limits.flags(samples[-1]))

    def test_l1_polls_only_omits_controller_verdict_even_on_abort(self):
        trial = self.limit_trial()
        trial['analysis'] = limits.stop.classify(trial)
        trial['phases'] = limits.phase_flags(trial['samples'], trial['on_us'], trial['off_us'])
        for error in (None, 'aborted'):
            run = Mock()
            detail = dict(polls_only=True, cases=dict(L1=dict(trials=[trial])))
            limits.case_verdicts(run, 'L1', detail, error)
            self.assertEqual([c.args[1] for c in run.verdict.call_args_list], ['drive-reported'])
            self.assertEqual(run.verdict.call_args.args[2], 'indeterminate' if error else 'PASS')
        run = Mock()
        limits.case_verdicts(run, 'L1', dict(detail, polls_only=False), None)
        self.assertEqual(run.verdict.call_args.args[1:3], ('controller-timestamped', 'indeterminate'))

    def prior_l1(self, root):
        """Synthetic, separate L1 folder. Use the real schema and both graders."""
        baseline = fakes.BASELINE
        args = self.args('--address', '4', '--cases', 'L1', '--over-limit', '0')
        args.position_relation = POSITION_RELATION
        plan = scenarios.folder_plan(args, baseline)
        binding = dict(address=4, binding_generation=5, configuration_generation=6, serial_generation=1)
        words = baseline['drives']['4']['reads']['motion-profile']['raw']
        pin = dict(binding, original=words, current=words, id=1, saved=True, closure_qualified=True)
        receipt = dict(binding, ok=True, bus_traffic=False, qualified_us=40, maximum_age_us=0, raw_word=words[0],
                       minimum_rpm=POSITION_RELATION['minimum_rpm'])
        proof = dict(evidence=POSITION_RELATION, receipt=receipt, checks=[])
        out = dict(over_limit=0, trials=[])
        stops = {str(a): dict(ok=True, address=a, target=a, generation=5, host_serial=dict(known=True, generation=1),
                              operation_id=200 + a, execution='acknowledged', outcome='observed')
                 for a in (1, 2, 4)}
        detail = dict(cases_requested=['L1'], address=4, polls_only=False, cases=dict(L1=out),
                      snapshots=dict(position_relation=proof, action_profile=pin, action_readback=dict(pin, id=900),
                                     cleanup_stops=stops),
                      interlock=[], edges=[], lost_edge_windows=[])
        for i in range(3):
            trial = self.limit_trial()
            offset = 6000000 * i
            trial['start_position'] += i * 1200
            for sample in trial['samples']:
                sample['position_words'][1] += i * 1200
                sample['outputs'] = int(sample['motion'] == 4)
                sample['windows']['motion'] = [offset + us * 10000 for us in sample['windows']['motion']]
            for k in ('start_us', 'on_us', 'off_us'):
                trial[k] = offset + trial[k] * 10000
            trial['off_us'] += 1000000
            trial['samples'][-2]['windows']['motion'] = [offset + 5100000, offset + 5110000]
            trial['samples'][-1]['windows']['motion'] = [offset + 5200000, offset + 5210000]
            trial['before_reconcile'] = limits.flags(trial['samples'][-1])
            trial.update(index=i + 1, operation_id=123 + i, y0=2, over_limit=0, hold_ms=3000,
                         reconcile={'4': dict(stop='observed', stopped=True)},
                         recovery=dict(final=trial['before_reconcile']),
                         edges=[dict(at_us=offset + 800000, active=False), dict(at_us=offset + 2090000, active=True)])
            trial['terminal'].update(generation=5, operation_id=123 + i, command='move-relative', native_rpm=60,
                                     host_serial=dict(known=True, generation=1))
            trial['terminal']['trigger_evidence'].update(response_confirmed=True, latest_us=trial['start_us'])
            trial['phases'] = limits.phase_flags(trial['samples'], trial['on_us'], trial['off_us'])
            trial['analysis'] = limits.stop.classify(trial)
            proof['checks'].append(dict(binding, current=words, now_us=offset + 35))
            detail['edges'].extend(trial['edges'])
            relay = dict(on_us=trial['on_us'], active=True, hold_ms=3000)
            member = limits.named(4, 'positive', 123 + i, dict(io_read={}, between=[]))
            detail['interlock'].append(dict(decision='admit', output='relay2', terminal='x1', named=member,
                                            input_agreement='PASS', declaration_agreement='PASS',
                                            ordering=dict(problems=[]), on=dict(outputs=dict(relay2=relay)),
                                            participants=[dict(address=a, decision='admit') for a in (1, 2, 4)],
                                            age_at_on_ms={'1': {'io': 200, 'read-state': 180},
                                                          '2': {'io': 120, 'read-state': 90},
                                                          '4': {'io (pre-start)': 1400, 'read-state': 50}}))
            out['trials'].append(trial)
        run = scenarios._Run(plan, Mock())
        limits.case_verdicts(run, 'L1', detail, None)
        cases = [dict(plan['cases'][0], **run.cases['L1'])]
        for key in ('io.y0', *limits.PROFILE_KEYS):
            word = scenarios.records.baseline_field(baseline, 4, key)['value']
            run.field(dict(key=key, drive=4), baseline=word, ending=word, restored=True)
        drives = [dict(d, enabled=True, stopped=True, alarm=False) for d in plan['drives']]
        ending = dict(drives={})
        settled = detail['snapshots']['after_restore'] = {}
        for a in (1, 2, 4):
            position = [0, trial['before_reconcile']['position'] if a == 4 else 0]
            settled[str(a)] = dict(operation_id=300 + a, binding=[a, 5, 1], position_words=position)
            state = dict(ok=True, operation_id=400 + a, enabled=True, released=False, running=False, raw_inputs=0,
                         raw_speed=0, position_words=position, raw_alarm=0, alarm_flag=False)
            ending['drives'][str(a)] = dict(io=baseline['drives'][str(a)]['reads']['io']['raw'], state=state)
        folder = fakes.run_folder(root, '2026-12-28_wb11_simulated', scenario=plan, cases=cases, ending=ending,
                                  restoration=dict(fields=list(run.fields.values()), drives=drives))
        folder.write_json('limits.json', detail)
        summary = dict(scenario='limits', ok=True, workload_verified=True, inputs=dict(run=folder.name),
                       firmware_artifact=scenarios.records.image_record(root / 'image.bin'), evidence=dict(exhausted=False))
        (folder / 'summary.json').write_text(json.dumps(summary), encoding='utf-8')
        return folder, detail

    def test_s4_mode_one_checks_the_prior_folder_and_each_distinct_trial(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            folder, detail = self.prior_l1(root)
            args = self.args('--address', '4', '--cases', 'S4', '--over-limit', '1', '--polls-only',
                             '--l1-run', str(folder.path))
            args.firmware = root / 'image.bin'
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertTrue(plan['restoration_plan']['admissible'], plan['restoration_plan']['refused'])
            self.assertEqual(plan['restoration_plan']['prior_l1']['run'], folder.name)
            with patch.object(scenarios, '_preflight', side_effect=probe.BenchError('reached preflight')), \
                    self.assertRaisesRegex(probe.BenchError, 'reached preflight'):
                scenarios._limits(Mock(), args, {}, scenarios._Run(plan, Mock()), fakes.BASELINE)
            console = PositionBench()
            console.settings[4]['config']['subdivision'] = 2000
            with patch.object(limits, 'soft_snapshots') as pin, self.assertRaisesRegex(probe.BenchError, 'configuration'):
                scenarios._limits(console, args, {}, scenarios._Run(plan, Mock()), fakes.BASELINE)
            pin.assert_not_called()
            for failure in ('pilot', 'duplicate', 'wrong mode', 'not stopped', 'Y0', 'edge', 'window', 'binding',
                            'failed restore', 'drift', 'missing receipt', 'expired', 'serial', 'wrong terminal',
                            'peer', 'missing cleanup', 'stop binding', 'idle binding', 'lost position',
                            'wrong motion', 'wrong image'):
                bad = copy.deepcopy(detail)
                trials = bad['cases']['L1']['trials']
                if failure == 'pilot':
                    del trials[1:]
                elif failure == 'duplicate':
                    trials[2] = dict(trials[1], index=3)
                elif failure == 'wrong mode':
                    trials[1]['over_limit'] = 1
                elif failure == 'not stopped':
                    trials[1]['reconcile']['4']['stopped'] = False
                elif failure == 'Y0':
                    trials[1]['samples'][0]['outputs'] = 0
                elif failure == 'edge':
                    bad['edges'].pop()
                elif failure == 'window':
                    bad['lost_edge_windows'].append(1)
                elif failure == 'binding':
                    bad['snapshots']['position_relation']['checks'][1]['binding_generation'] += 1
                elif failure == 'failed restore':
                    bad['snapshots']['action_readback']['current'] = [30, 100, 100, 60, 0, 4000]
                elif failure == 'drift':
                    trials[2]['samples'][-1]['inputs'] = 2
                elif failure == 'missing receipt':
                    del bad['snapshots']['position_relation']['receipt']
                elif failure == 'expired':
                    bad['snapshots']['position_relation']['receipt']['maximum_age_us'] = 1
                elif failure == 'serial':
                    trials[1]['terminal']['host_serial'] = dict(known=True, generation=2)
                elif failure == 'wrong terminal':
                    bad['interlock'][1]['named']['terminal'] = 'x2'
                elif failure == 'peer':
                    bad['interlock'][1]['input_agreement'] = 'FAIL'
                elif failure == 'missing cleanup':
                    bad['snapshots']['cleanup_stops'] = {}
                elif failure == 'stop binding':
                    bad['snapshots']['cleanup_stops']['2']['generation'] += 1
                elif failure == 'idle binding':
                    bad['snapshots']['after_restore']['4']['binding'][2] += 1
                elif failure == 'lost position':
                    trials[2]['start_position'] -= 100
                elif failure == 'wrong motion':
                    trials[0]['terminal']['native_rpm'] = 90
                else:
                    args.firmware = ROOT / 'README.md'
                (folder / 'limits.json').write_text(json.dumps(bad), encoding='utf-8')
                with self.subTest(failure=failure), patch.object(scenarios, '_preflight') as preflight:
                    self.assertFalse(scenarios.folder_plan(args, fakes.BASELINE)['restoration_plan']['admissible'])
                    with self.assertRaisesRegex(probe.BenchError, 'mode 1'):
                        scenarios._limits(Mock(), args, {}, scenarios._Run(plan, Mock()), fakes.BASELINE)
                    preflight.assert_not_called()
            args.firmware = root / 'image.bin'
            result = scenarios.records._load_json(folder / 'result.json')
            result['restoration']['fields'][0]['uncertain'] = True
            (folder / 'result.json').write_text(json.dumps(result), encoding='utf-8')
            self.assertFalse(scenarios.folder_plan(args, fakes.BASELINE)['restoration_plan']['admissible'])

    def test_l1_controller_evidence_needs_both_aux_edges_and_serial_y0(self):
        trial = self.limit_trial()
        trial['y0'] = 2
        trial['phases'] = limits.phase_flags(trial['samples'], trial['on_us'], trial['off_us'])
        start = dict(at_us=80, active=False)
        end = dict(at_us=209, active=True)
        for edges, outputs, expected in [
                ([start, end], [1, 0, 0, 0, 0, 0], 'PASS'),
                ([end], [1, 0, 0, 0, 0, 0], 'indeterminate'),
                ([start, end], [0] * 6, 'indeterminate'),
                ([start, end], [1] * 6, 'indeterminate'),
                ([start, dict(end, at_us=600)], [1, 0, 0, 0, 0, 0], 'indeterminate')]:
            trial['edges'] = edges
            for sample, value in zip(trial['samples'], outputs):
                sample['outputs'] = value
            trial['analysis'] = limits.stop.classify(trial)
            run = Mock()
            limits.case_verdicts(run, 'L1', dict(cases=dict(L1=dict(trials=[trial])), lost_edge_windows=[]), None)
            self.assertEqual([c.args[1:3] for c in run.verdict.call_args_list],
                             [('drive-reported', 'PASS'), ('controller-timestamped', expected)])

    def test_incomplete_limit_evidence_and_restarts_do_not_pass(self):
        def verdict(trial):
            trial['analysis'] = limits.stop.classify(trial)
            trial['phases'] = limits.phase_flags(trial['samples'], trial['on_us'], trial['off_us'])
            return limits.move_verdict([trial])[0]
        for toward in (True, False):
            original = self.limit_trial(toward)
            self.assertEqual(verdict(original), 'PASS')
            for change in (dict(motion=4), dict(speed=100), dict(motion=8), dict(motion=32), dict(motion=64),
                           dict(address=1), dict(alarm=1)):
                t = copy.deepcopy(original)
                t['samples'][3].update(change)
                self.assertNotEqual(verdict(t), 'PASS', change)
                with self.assertRaises(probe.BenchError):
                    limits.check_trial(t)
            for change in (dict(detail=22, raw_motion=8), dict(detail=27), dict(limit_inputs=dict(observed=False)),
                           dict(execution='unknown'), dict(outcome='transport_error'), dict(operation_id=124)):
                t = dict(original, terminal=dict(original['terminal'], **change))
                self.assertNotEqual(verdict(t), 'PASS', change)
            self.assertNotEqual(verdict(dict(original, samples=original['samples'][:-2])), 'PASS')
            self.assertNotEqual(verdict(dict(original, start_position=0 if not toward else 6500)), 'PASS')
            before = dict(original['before_reconcile'], running=True, motion=4, speed=60)
            self.assertNotEqual(verdict(dict(original, before_reconcile=before)), 'PASS')
            original['samples'].insert(-1, dict(original['samples'][-1], inputs=2, windows=dict(motion=[465, 470])))
            self.assertNotEqual(verdict(original), 'PASS')

    def test_l6_stop_alone_cannot_pass_without_both_recovery_moves(self):
        trial = self.limit_trial()
        trial['analysis'] = limits.stop.classify(trial)
        trial['phases'] = limits.phase_flags(trial['samples'], trial['on_us'], trial['off_us'])
        for trials in ([trial], [trial, trial]):
            run = Mock()
            limits.case_verdicts(run, 'L6', dict(cases=dict(L6=dict(trials=trials))), None)
            self.assertEqual(run.verdict.call_args.args[2], 'indeterminate')
            self.assertIn('recovery', run.verdict.call_args.args[3])

    def test_limit_recovery_rejects_restart_even_at_requested_endpoint(self):
        trial = self.limit_trial()
        trial.update(stimulus=False, steps=1200)
        trial['terminal'].update(ok=True, completion='observed', detail=0, outcome='observed')
        for sample in trial['samples']:
            sample['inputs'] = 0
        limits.check_trial(trial)
        for change in (dict(motion=4), dict(speed=1), dict(inputs=2)):
            bad = copy.deepcopy(trial)
            bad['samples'][-2].update(change)
            with self.assertRaises(probe.BenchError):
                limits.check_trial(bad)

    def test_stationary_limit_requires_continuous_idle_and_one_release(self):
        trial = self.limit_trial()
        trial['samples'] = trial['samples'][2:]
        before = dict(trial['before_reconcile'])
        trial['before'] = {a: dict(before, address=a) for a in (1, 2, 4)}
        trial['per_drive'] = {a: dict(moved=False, input_seen=True) for a in trial['before']}
        trial['samples'] = [dict(s, address=a) for s in trial['samples'] for a in trial['before']]
        limits.check_trial(trial)
        for change in (dict(motion=8), dict(position_words=[0, 6275]), dict(inputs=6)):
            bad = copy.deepcopy(trial)
            bad['samples'][1].update(change)
            with self.assertRaises(probe.BenchError):
                limits.check_trial(bad)

    def test_limit_follow_and_member_failures_stop_the_series(self):
        for trial in (dict(stimulus=False, terminal=dict(ok=False, outcome='reply_error')),
                      dict(per_drive={1: dict(moved=True, input_seen=True)}, limit='positive'),
                      dict(per_member={}), dict(per_member={1: dict(witnesses={}, missing=[])})):
            with self.subTest(trial=trial), self.assertRaises(probe.BenchError):
                limits.check_trial(trial)

    def test_no_next_trial_after_missing_stimulus_or_unknown_trigger(self):
        for trial in (dict(interlock_refused='not running'), dict(terminal=dict(execution='unknown')),
                      dict(analysis=dict(witnesses=dict(further_start=True)))):
            live = self.live(1)
            with patch.object(limits.records, 'use_drive'), \
                    patch.object(limits.records, 'check_input_agreement', return_value={'verdict': 'PASS'}), \
                    patch.object(limits, 'set_over_limit', return_value=0), patch.object(limits.Live, 'view'), \
                    patch.object(limits, 'move_trial', return_value=trial) as move:
                with self.assertRaises(probe.BenchError):
                    limits.run_cases(live, live.args, ['L1'])
                move.assert_called_once()

    def test_s4_pins_first_reads_and_aborts_before_reverse_on_bad_flag(self):
        args = self.args('--address', '2', '--polls-only', '--cases', 'S4')
        live = limits.Live(PositionBench(2), Mock(), fakes.BASELINE, args, {}, 1, 'S4')
        with patch.object(limits, 'soft_setup'), \
                patch.object(limits, 'bind', return_value={}), patch.object(limits, 'unbind') as exit_limit, \
                patch.object(limits, 'soft_velocity', return_value=dict(rpm=60, end=None)) as speed:
            limits.soft_snapshots(live)
            first = copy.deepcopy(live.snapshots)
            limits.soft_snapshots(live)
            with self.assertRaisesRegex(probe.BenchError, 'stop not confirmed'):
                limits.run_soft_velocity(live, 0)
            speed.assert_called_once_with(live, 60)
            exit_limit.assert_not_called()
        self.assertEqual(live.snapshots, first)
        self.assertLess(first['home']['operation_id'], first['velocity']['operation_id'])
        self.assertIsNone(live.partial_velocity['runs'][0]['velocity']['end'])

    def test_s4_auxiliary_preflight_must_not_consume_first_home_slot(self):
        args = self.args('--address', '4', '--polls-only', '--cases', 'S4')
        baseline = scenarios.records.load_baseline()
        plan = scenarios.folder_plan(args, baseline)
        run = scenarios._Run(plan, Mock())
        console = Mock(synchronized=True)
        reads = []
        idle = dict(ok=True, state_blocks=[dict(block=1, raw_inputs=0)])
        binding = dict(ok=True, address=4, target=4, generation=21, host_serial=dict(known=True, generation=1))
        config = dict(binding, operation_id=3806, config=dict(raw=dict(over_limit_stop=0, soft_limit_enable=0)))

        def command(name, **kwargs):
            if name == 'home-read':
                reads.append(3807 if not reads else 3815)
                return dict(binding, operation_id=reads[-1], homing_parameters=dict(
                    raw_method=24, raw_search_speed=120, raw_return_speed=60, raw_ramp_time=100,
                    raw_offset_words=[0, 0], raw_auxiliary=0))
            if name == 'velocity-read':
                return dict(binding, operation_id=3816, velocity_parameters=dict(
                    raw_speed=120, raw_acceleration_time=100, raw_deceleration_time=100))
            return config

        def readback(c, step, **kwargs):
            if step['read'] == 'home':
                c.command('home-read')
            return step['baseline'], {}

        def trial(live, args, cases):
            limits.soft_snapshots(live)
            for _ in range(8):
                command('home-read')
            raise probe.BenchError('abort after both signs')

        console.command.side_effect = command
        with patch.object(scenarios, '_preflight'), patch.object(scenarios.records, 'read_drive', return_value={}), \
                patch.object(scenarios.records, 'check_declarations', return_value=dict(verdict='PASS')), \
                patch.object(scenarios.records, 'diff_fields', return_value=[]), patch.object(scenarios.records, 'use_drive'), \
                patch.object(scenarios.motion, 'check_fixture_identities'), \
                patch.object(scenarios.records, 'enabled_idle', return_value=idle), \
                patch.object(scenarios.records, 'readback', side_effect=readback), \
                patch.object(limits, 'run_cases', side_effect=trial), patch.object(scenarios, '_stop_restore') as restore:
            scenarios._limits(console, args, {}, run, baseline)
        self.assertIn('abort after both signs', run.deviations[0])
        self.assertEqual(restore.call_args.args[1].snapshots['home']['operation_id'], 3807)

    def test_other_drives_refuse_other_cases_and_io_writes(self):
        for bad in (('--address', '1', '--cases', 'L1'), ('--address', '2', '--polls-only', '--cases', 'L1', 'L2'),
                    ('--address', '1', '--polls-only', '--cases', 'S1'), ('--address', '3', '--polls-only', '--cases', 'L1'),
                    ('--address', '2', '--polls-only', '--cases', 'L9'),
                    ('--address', '4', '--cases', 'L2', '--leave-profile')):
            with self.subTest(bad=bad), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(*bad)
        self.args('--address', '4', '--cases', 'L2')
        self.args('--address', '4', '--cases', 'L9')
        with redirect_stderr(io.StringIO()) as err, self.assertRaises(SystemExit):
            scenarios.arguments(['--scenario', 'limits', '--firmware', str(ROOT / 'README.md'),
                                 '--run-dir', 'build/bench/2026-12-26_wb11_group', '--image-level', '21',
                                 '--address', '4', '--cases', 'L9'])
        self.assertIn('L9 is plan-only', err.getvalue())

    def live(self, address, polls_only=True):
        class Live(limits.Live):
            def __init__(self):
                args = type('Args', (), {'address': address, 'polls_only': polls_only, 'over_limit': None,
                                         'repetitions': None})()
                limits.Live.__init__(self, None, None, None, args, {}, 1, 'L1')
                self.calls = []

            def call(self, name, **kwargs):
                self.calls.append((name, kwargs))
                return {'ok': True, 'operation_id': len(self.calls)}

            def checked(self, name, **kwargs):
                return self.call(name, **kwargs)

            def state(self, address=limits.OWNER):
                self.calls.append(('read-state', {'address': address}))
                return None
        return Live()

    def test_run_cases_refuses_before_traffic(self):
        live = self.live(1, polls_only=False)
        with patch.object(limits.records, 'use_drive') as use:
            with self.assertRaises(probe.BenchError):
                limits.run_cases(live, live.args, ['L1'])
            live = self.live(2)
            with self.assertRaises(probe.BenchError):
                limits.run_cases(live, live.args, ['L1', 'L2'])
        use.assert_not_called()
        self.assertEqual(live.calls, [])
        self.assertEqual(self.live(2).record['read_last'], 2)

    def test_trials_need_evidence_headroom(self):
        class Budget:
            max_bytes, max_records, exhausted = 12 * 1024 * 1024, 20000, False
            bytes, records = 1024, 15000  # 5000 records left: below one trial and the restoration.
        live = self.live(1)
        live.console = type('Console', (), {'evidence_budget': Budget()})()
        with patch.object(limits.records, 'use_drive'), \
                patch.object(limits.records, 'check_input_agreement', return_value={'verdict': 'PASS'}), \
                patch.object(limits, 'set_over_limit', return_value=0), \
                patch.object(limits.Live, 'view', return_value={}), \
                patch.object(limits, 'move_trial') as move:
            with self.assertRaisesRegex(probe.BenchError, 'evidence headroom .*no further trial'):
                limits.run_cases(live, live.args, ['L1'])
            move.assert_not_called()
            Budget.records = 1000
            move.return_value = {'continued_motion': False}
            limits.run_cases(live, live.args, ['L1'])
            self.assertTrue(move.called)

    def test_move_trial_addresses_the_run_drive(self):
        live = self.live(2)
        pre = {'state': None, 'io_read': {'ok': True, 'operation_id': 5, 'raw': [0, 1, 2, 3, 0, 0, 0, 0, 0]},
               'between': []}
        handle = type('Handle', (), {'accepted': True, 'operation_id': 8})()
        begins, pulses, observed = [], [], []
        live.console = type('Console', (), {'begin': lambda self, name, **kw: begins.append((name, kw)) or handle})()
        with patch.object(limits.records, 'use_drive') as use, \
                patch.object(scenarios.motion, 'profile_snapshot', return_value={'original': [1], 'current': [7]}), \
                patch.object(limits.stop, 'pre_start', return_value=pre) as pre_start, \
                patch.object(limits.stop, 'wait_running') as wait, \
                patch.object(limits.stop, 'observe', side_effect=lambda live, a, s: observed.append(a)), \
                patch.object(limits, 'pulse', side_effect=lambda live, limit, hold, m: pulses.append(m) or (1, 2)), \
                patch.object(limits, 'off_us', return_value=2), \
                patch.object(limits, 'finish_trial', side_effect=lambda live, trial, h, first, a: dict(trial, finish=a)):
            trial = limits.move_trial(live, 'positive', 4000, 3000, 1.0)
        self.assertEqual(use.call_args.args[1], 2)
        self.assertEqual(pre_start.call_args.kwargs, {'address': 2})
        self.assertEqual(wait.call_args.kwargs, {'address': 2})
        self.assertEqual(begins[0][1]['address'], 2)
        self.assertEqual([(m['address'], m['effect'], m['function'], m['operation_id']) for m in pulses[0]],
                         [(2, 'limit', 2, 8)])
        self.assertEqual((observed, trial['finish'], trial['address']), ([[2]], [2], 2))
        self.assertEqual([c for c in live.calls if c[0] == 'read-config'], [('read-config', {'address': 2})])
        self.assertNotIn('motion-profile-start-speed-relation', [name for name, _ in live.calls])



class WiredBench09MinorTest(unittest.TestCase):
    """Wired bench 09 minor items: widths 6-9 ms, poll-ms 20 with three members, A11 with an earlier ON."""

    def args(self, scenario, *extra):
        return scenarios.arguments(['--scenario', scenario, '--firmware', str(ROOT / 'README.md'), '--plan-only',
                                    '--image-level', '20', *extra])

    def test_new_cases_reuse_their_routes(self):
        self.assertEqual(starts.CASES['A3n']['kind'], starts.CASES['A3']['kind'])
        self.assertEqual(starts.CASES['A3n']['widths'], (6, 7, 8, 9))
        self.assertEqual(starts.CASES['A3n']['runs'], 10)
        self.assertEqual((starts.CASES['B1p']['kind'], starts.CASES['B1p']['poll_ms']), ('group-start', 20))
        self.assertEqual(starts.CASES['A11e']['kind'], 'fixed-length')
        self.assertLessEqual(starts.CASES['A11e']['duration_ms'], 1000)  # Prompt 09's velocity bound.
        self.assertEqual(starts.CASES['A11e']['at_s'], 0.0)

    def test_plans_stay_inside_their_families(self):
        single = scenarios.folder_plan(self.args('input-start-single', '--cases', 'A3n', 'A11e'),
                                       scenarios.records.load_baseline())
        self.assertTrue(single['restoration_plan']['admissible'])
        self.assertEqual({e['drive'] for e in single['write_list']}, {1, 2, 4})
        self.assertEqual({s['key']: s['route'] for s in single['restoration_plan']['steps']}['jog.speed'], 'snapshot')
        shared = scenarios.folder_plan(self.args('input-start-shared', '--cases', 'B1p'), scenarios.records.load_baseline())
        self.assertEqual(shared['bounds']['poll_ms_by_case'], {'B1p': 20})
        for bad in (('input-start-single', '--cases', 'B1p'), ('input-start-shared', '--cases', 'A3n')):
            with self.subTest(bad=bad), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.args(*bad)

    @staticmethod
    def shared_trial(value, endpoint, released=True):
        bases = {a: 900 - value for a in starts.DRIVES}
        armed = [dict(address=a, baseline_position=base, expected_endpoint=900) for a, base in bases.items()]
        results = {a: dict(_result(endpoint if a == 4 else value, value), position_known=True) for a in starts.DRIVES}
        session = _session(results)
        reference = dict(positions=bases, start_read=dict(binding_generation=5, host_serial=dict(generation=1)))
        return dict(session_id=300, session=session, value=value, reference=reference, armed=dict(members=armed),
                    analysis=starts.start_trial(session, []), finish={'release': released})

    @staticmethod
    def shared_live(drift=False, offset=0):
        ids = iter(range(301, 400))
        counts = {a: 0 for a in starts.DRIVES}
        def read(a):
            counts[a] += 1
            p = 902 if drift and counts[a] == 2 else 900 + offset
            return dict(address=a, target=a, binding=5, serial=1, operation_id=next(ids),
                        alarm=0, motion=0, speed=0, position_words=[0, p if a == 4 else 900])
        return SimpleNamespace(read_state=read)

    def test_group_start_passes_the_case_poll_interval(self):
        calls = []
        def trial(live, form, value, width, *, group, poll_ms, settle):
            calls.append((form, value, group, poll_ms, settle))
            return self.shared_trial(value, value)
        live = self.shared_live()
        with patch.object(starts, 'armed_trial', side_effect=trial):
            out = starts.run_group_start(live, dict(starts.CASES['B1p'], runs=2))
            starts.run_group_start(live, dict(starts.CASES['B1'], runs=1))
        self.assertEqual(calls, [('absolute-by', 2000, True, 20, False), ('absolute-by', -2000, True, 20, False),
                                 ('absolute-by', 2000, True, 50, False)])
        self.assertEqual(out['poll_ms'], 20)

    def test_group_start_blocks_return_on_a_failed_member_or_unsettled_motion(self):
        for endpoint, drift, released in ((1991, False, True), (2000, True, True), (2000, False, False)):
            with self.subTest(endpoint=endpoint, drift=drift, released=released):
                live = self.shared_live(drift=drift)
                trial = self.shared_trial(2000, endpoint, released)
                with patch.object(starts, 'armed_trial', return_value=trial) as arm, \
                        patch.object(starts.bench_group, 'fast_stop', return_value={'ok': True}) as stop:
                    out = starts.run_group_start(live, dict(starts.CASES['B1'], runs=2))
                arm.assert_called_once()
                self.assertTrue(out['continuation_blocked'])
                self.assertEqual(stop.call_count, int(drift))
                self.assertEqual(out['trials'][0]['analysis']['members'][1]['outcome'], 'attributed')
                if drift:
                    self.assertEqual(trial['settling'][4]['first']['position_words'], [0, 900])
                    self.assertEqual(trial['settling'][4]['position_words'], [0, 902])

    def test_shared_start_checks_settled_endpoint_before_next_pulse(self):
        for offset, tolerance, allowed in ((-9, 0, False), (1, 0, False), (2, 2, True), (3, 2, False)):
            with self.subTest(offset=offset, tolerance=tolerance), patch.object(
                    starts, 'armed_trial', side_effect=[self.shared_trial(v, v) for v in (2000, -2000)]) as arm:
                out = starts.run_group_start(self.shared_live(offset=offset), dict(starts.CASES['B1'], runs=2,
                                                                                 tolerance=tolerance))
                self.assertEqual(arm.call_count, 2 if allowed else 1)
                self.assertEqual(out['trials'][0]['settled_errors'], {1: 0, 2: 0, 4: offset})
                self.assertEqual(bool(out['continuation_blocked']), not allowed)
                if not allowed:
                    self.assertEqual(starts.case_verdicts('B1', out, None, tolerance)['drive-reported'][0], 'FAIL')

    def test_b1p_verdict_reports_the_achieved_spacing(self):
        edges = [{'at_us': 1_014_000, 'active': False}]
        results = {a: _result(2000, 2000) for a in starts.DRIVES}
        trials = [{'index': 1, 'analysis': starts.start_trial(_session(results), edges)}]
        detail = {'trials': trials, 'summary': starts.summarize_starts(trials), 'runs': 1}
        verdicts = starts.case_verdicts('B1p', detail, None)
        self.assertEqual(verdicts['drive-reported'][0], 'PASS')
        self.assertIn('poll-ms 20, achieved spacing', verdicts['drive-reported'][1])
        self.assertIn('drive 4 51.0/52.0 ms, late 0, lost 0', verdicts['drive-reported'][1])
        self.assertIsNone(starts.case_verdicts('B1', dict(detail, runs=1), None)['drive-reported'][1])

    def test_width_verdict_counts_per_width(self):
        trials = [{'width_ms': w, 'count': {'starts': n, 'position_change': 200 * n}}
                  for w, seen in ((6, (0,) * 10), (7, (0, 1) * 5), (8, (1,) * 10), (9, (1,) * 10)) for n in seen]
        detail = {'trials': trials, 'table': starts.width_table(trials)}
        verdict, reason = starts.case_verdicts('A3n', detail, None)['drive-reported']
        self.assertEqual(verdict, 'PASS')
        self.assertIn('6 ms 0/10, 7 ms 5/10, 8 ms 10/10, 9 ms 10/10', reason)
        self.assertIn('from it up: 8 ms', reason)

    @staticmethod
    def a11_trial(samples, on_us=1_000_000, due=1_500_000, **extra):
        trial = {'index': 1, 'on_us': on_us, 'samples': samples, 'terminal': {'ok': True, 'stop_due_us': due}}
        trial.update(extra)
        return trial

    def test_fixed_length_measured_when_the_drive_rests_before_the_timed_stop(self):
        samples = [_sample(900_000, 4, speed=30, position=1000), _sample(960_000, 4, speed=30, position=1030),
                   _sample(1_030_000, 4, speed=60, position=1060), _sample(1_100_000, 4, speed=60, position=1110),
                   _sample(1_200_000, 0, speed=0, position=1145), _sample(1_270_000, 0, speed=0, position=1145)]
        length = starts.fixed_length_analysis(self.a11_trial(samples), 100, 30)
        self.assertTrue(length['rest_before_stop'])
        self.assertEqual(length['length_bracket'], [85, 115])  # 1145 - 1060 .. 1145 - 1030.
        self.assertTrue(length['consistent'])
        trial = dict(self.a11_trial(samples), length=length)
        self.assertEqual(starts.fixed_length_verdict([trial], 100)['drive-reported'][0], 'PASS')
        short = dict(trial, length=starts.fixed_length_analysis(self.a11_trial(samples), 300, 30))
        self.assertEqual(starts.fixed_length_verdict([short], 300)['drive-reported'][0], 'FAIL')

    def test_fixed_length_cut_by_the_timed_stop_is_indeterminate(self):
        # Wired bench 09 A11: the timed stop was due 182-202 ms after the ON, during the positioning.
        samples = [_sample(900_000, 4, speed=30, position=1000), _sample(1_030_000, 4, speed=60, position=1060),
                   _sample(1_150_000, 4, speed=60, position=1140), _sample(1_300_000, 0, speed=0, position=1200),
                   _sample(1_370_000, 0, speed=0, position=1200)]
        trial = self.a11_trial(samples, due=1_190_000)
        trial['length'] = starts.fixed_length_analysis(trial, 300, 30)
        self.assertFalse(trial['length']['rest_before_stop'])
        self.assertIn('no rest before the timed stop', trial['length']['missing'])
        self.assertEqual(starts.case_verdicts('A11', {'trials': [trial]}, None)['drive-reported'][0], 'indeterminate')
        refused = {'index': 2, 'interlock_refused': 'L1 stale read'}
        self.assertEqual(starts.fixed_length_verdict([refused], 300)['drive-reported'][0], 'indeterminate')
        moved_on = dict(trial, continued_motion=[4])
        self.assertEqual(starts.fixed_length_verdict([moved_on], 300)['drive-reported'][0], 'FAIL')
        self.assertEqual(starts.fixed_length_analysis({'samples': samples}, 300, 30)['missing'], 'no ON')

    def test_v1_requires_drive_specific_restoration_evidence(self):
        base = ['--scenario', 'velocity-jog-pv', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                '--address', '1', '--image-level', '14', '--cases']
        args = scenarios.arguments(base + ['V1'])
        plan = scenarios.folder_plan(args, fakes.BASELINE)
        self.assertFalse(plan['restoration_plan']['admissible'])
        run = scenarios._Run(plan, Mock())
        bench = fakes.SpeedBench()
        scenarios._velocity(bench, args, {}, run, fakes.BASELINE)
        self.assertEqual(run.cases['V1']['verdicts'], {'drive-reported': 'NOT RUN'})
        self.assertEqual(bench.speed_calls(), [])
        args.plan_only = False
        board, opener = Mock(), Mock()
        with redirect_stdout(io.StringIO()), self.assertRaisesRegex(probe.BenchError, 'before opening the port'):
            scenarios.run_folder(args, port_opener=opener, check_board=board)
        board.assert_not_called()
        opener.assert_not_called()
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'relation.json'
            option = ['--v1-restore-relation', str(path)]
            path.write_text(json.dumps(fakes.START_RELATION), encoding='utf-8')
            args = scenarios.arguments(base + ['V1'] + option)
            plan = scenarios.folder_plan(args, fakes.BASELINE)
            self.assertTrue(plan['restoration_plan']['admissible'])
            self.assertEqual(plan['facts']['1']['start_speed_relation'], fakes.START_RELATION)
            self.assertNotIn('start_speed_relation', plan['facts']['2'])
            baseline = copy.deepcopy(fakes.BASELINE)
            records.baseline_field(baseline, 1, 'profile.start-speed')['value'] = 0
            args.v1_restore_relation = dict(fakes.START_RELATION, raw_word=0)
            self.assertFalse(scenarios.folder_plan(args, baseline)['restoration_plan']['admissible'])
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(base + ['R1'] + option)
            for bad in ('{"address":1,"address":1}', '{"address":2}', '{"address":true}'):
                path.write_text(bad, encoding='utf-8')
                with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                    scenarios.arguments(base + ['V1'] + option)

    def test_velocity_cleanup_stops_once_then_requires_stable_enabled_drives(self):
        for failure in ('stop', 'alarm', 'disabled', 'setting', 'action', 'trial-stop', None):
            with self.subTest(failure=failure):
                bench = fakes.SpeedBench()
                run = Mock()
                live = scenarios.bench_velocity.Live(bench, run, fakes.BASELINE,
                                                     Mock(address=1, v1_restore_relation=None), 5)
                if failure == 'stop':
                    bench.fail_stop = 1
                elif failure == 'alarm':
                    bench.state[2]['raw_alarm'] = 5
                elif failure == 'disabled':
                    bench.state[4]['enabled'] = False
                elif failure == 'setting':
                    live.start_speed_state = 'uncertain'
                elif failure == 'action':
                    live.action_unconfirmed = 'alarm-clear'
                elif failure == 'trial-stop':
                    live.stop_unconfirmed = True
                with patch.object(scenarios.bench_velocity, 'restore_layout') as layout, \
                        patch.object(records, 'restore', return_value=[]) as restore, \
                        patch.object(scenarios, 'checked', return_value={'ok': True}):
                    call = lambda: scenarios._stop_restore(bench, live, run, {'steps': [{}]}, 5,
                                                           owner=1, velocity_layout=True)
                    if failure:
                        with self.assertRaises(probe.BenchError):
                            call()
                        self.assertTrue(run.hold_selection)
                        layout.assert_not_called()
                        restore.assert_not_called()
                    else:
                        call()
                        self.assertFalse(run.hold_selection)
                        layout.assert_called_once()
                        restore.assert_called_once()
                        for address in (1, 2, 4):
                            self.assertEqual(sum(name == 'read-state' and kw['address'] == address
                                                 for name, kw in bench.calls), 2)
                    self.assertEqual([kw['address'] for name, kw in bench.calls if name == 'stop'],
                                     [] if failure == 'trial-stop' else [1, 2, 4])
                    self.assertFalse(any(name in ('enable', 'alarm-clear') for name, _ in bench.calls))

    def test_pv6_runs_alone(self):
        # 2026-12-16 camera JPV: PV6 selected drives 2 and 4, so drive 1's
        # `velocity restore` of the J cases' JOG words was refused.
        base = ['--scenario', 'velocity-jog-pv', '--firmware', str(ROOT / 'README.md'), '--plan-only',
                '--address', '1', '--image-level', '14']
        self.assertEqual(scenarios.arguments(base + ['--cases', 'PV6']).cases, ['PV6'])
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            scenarios.arguments(base + ['--cases', 'J1', 'PV6'])


if __name__ == '__main__':
    unittest.main()
