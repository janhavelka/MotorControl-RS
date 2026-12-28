# MotorControl-RS

C++11 library for RS485 motor control. Version **1.2.0** implements the ESS-RS
profile, exact target preparation, checked Modbus RTU codecs and bounded typed
operations, plus two Lichuan profiles in software only. Applications own
transport, time, storage and scheduling. The core performs no I/O, allocation
or automatic retry.

The repository also contains a shared Arduino/native ESP-IDF ESP32-S3 console,
bus owner and finite Python bench tests. These are application examples, not
dependencies of the installed library.

The [three-drive bench](docs/hardware_bench.md) is back at baseline.
Drive 4 still requires independent start-speed evidence before L1 can run.
The [backlog](docs/backlog.md) tracks open
findings and the [ESS plan](docs/prompts/ess_driver/README.md#status)
records each stage's status. Inspect the offline qualification inventory
with `python scripts/hil.py --plan`. Finish 07 and 19–21 offline before
selecting the [physical campaign](docs/prompts/ess_driver/12_qualification.md).
Firmware authors can
[connect an adapter](docs/architecture.md#firmware-adapter). Machine workflows,
coordination and recovery policy stay in the consumer.

Start with [getting started](docs/getting_started.md), the
[interactive console](docs/console.md) or the [C++ move example](docs/move_example.md).
See [all documentation](docs/README.md), [changelog](CHANGELOG.md) and
[1.2.0 scope and upgrade notes](docs/releases/1.2.0.md).
1.2.0 adds ESS velocity acceleration, group PV arming, stop and settings
fixes, and TL57 commissioning, homing, I/O and stored paths in software.
The [1.1.0](docs/releases/1.1.0.md) and [1.0.0](docs/releases/1.0.0.md)
scope pages retain their original evidence.

The [unreleased changes](CHANGELOG.md#unreleased) tighten transmit-only
deadlines, input-start evidence, velocity admission and bench checks.
See the [offline audit follow-up](docs/reports/2026-12-27_offline_followup.md),
[integration review](docs/reports/2026-12-27_audit_integration.md)
and [tuning evidence](docs/reports/2026-12-27_ess_08.md).

## Supported scope

| Area | Included |
| --- | --- |
| Core | Exact units/coordinates, quantization, limits, profiles and caller-owned sequences |
| ESS wire protocol | Checked FC03/FC06/FC10 builders and parsers; raw exceptions and explicit pair order |
| Operations | Typed reads/settings, position, velocity, actions/stop, selected homing, input-started motion, soft limits and limit inputs, commissioning and discovery |
| Standalone firmware | Shared Arduino/native ESP-IDF S3 console, per-terminal qualification and unicast groups of up to 15 drives |
| Lichuan profiles | LC57BK and TL57 codecs and owner-backed console routes; software only (see [drive profiles](#drive-profiles)) |
| Packages | CMake source/install consumers and PlatformIO; C++11, plus C++17 with RTTI disabled |

Typed native coverage is partial. The [API/CLI inventory](docs/ess_api_cli_coverage.md)
lists four named gaps; no paired setter remains guarded. Stored PT targets and
PV record speeds are signed (wired bench 21); stored PT records run relative
only. Current settings do not
provide torque/current motion; stored segments require external triggers.
Each Lichuan profile has its own coverage ledger. CANopen remains outside
this package.

Features retained from 1.1.0 include

- Drive groups of up to 15 drives and independent member requests.
- Per-terminal I/O qualification (inputs 0-17, outputs 0-5/9-10) and
  board-declared wiring; see [I/O policy](docs/ess_io.md).
- Input-started motion: function 7 starts, stored PT records, speed/JOG and PV
  inputs; see [input-started motion](docs/ess_input_start.md).
- Limit inputs and soft limits.
- Switch homing methods 1-14 and 17-30 and native velocity/homing reads.
- Named position and velocity limits.
- Stated communication and persistence facts, and explicit saves.
- `read state` as one FC03 `0x0006/7` request.

The console can install explicit homing, velocity, position-clear and
per-terminal I/O facts; installation itself sends no motor command. See the
[console guide](docs/console.md) and the [changelog](CHANGELOG.md).
The [prompt index](docs/prompts/README.md) lists active and deferred qualification work. Finished instructions
and their evidence are indexed in the [archive](docs/archive/README.md).

## Drive profiles

Each profile is independent. The Lichuan profiles are software only: neither
has run on hardware, and no Lichuan fixture has been identified.

| Profile | JSON / console | Software | Hardware |
| --- | --- | --- | --- |
| ESS-RS | `ess_rs` / top-level verbs | Implemented, four named native-family gaps ([inventory](docs/ess_api_cli_coverage.md)) | ESS23-RS20 raw model `0x4EEA`, firmware word `0x0029`, for the [recorded cases](docs/releases/1.2.0.md#features-and-evidence); ESS23-RS10 not bench-qualified |
| Lichuan LC57BK-R / RC | `lichuan_lc57bk_rs485` / `lc57` | 76 operations: 39 implemented, 20 partial, 17 not implemented ([closeout](docs/reports/2026-12-14_lc57bk_12b_software_closeout.md)); 9600/19200/38400 8N1 | NOT RUN: no fixture |
| Lichuan TLO57R / TLC57R | `lichuan_tl57_rs485` / `tl57` | 50 operations: 37 implemented, 6 unresolved, 7 unsupported ([closeout](docs/reports/2026-12-14_tl57_12_software_closeout.md)); 9600-115200 8N1/8N2/8E1/8O1. Stages 07-12 are included in 1.2.0 | NOT RUN: no fixture |

The top-level `probe`, motion verbs and plain `discover` still address ESS.
See the [TL57](docs/cli_contract.md#tl57-responder-probe-reads-and-actions) and
[LC57BK](docs/cli_contract.md#lc57bk-reads-and-fixture-facts) commands.

Drive groups accept up to 15 independent relative or absolute requests through
the ordinary application API and an inert console plan. Every member keeps its
own units, reference and result; all staging checks finish before staged starts.
See [member requests](docs/console.md#different-member-targets).
Groups reject wrapped requests and revoked start-speed relations. A qualified
selected-axis route remains available after relation revocation.

The recorded bench has three ESS23-RS20 drives (raw model `0x4EEA`, firmware
word `0x0029`; not a resolved model/version mapping) at addresses 1, 2 and 4,
normally at 115200 8N1, with free shafts. A relay/MOSFET fixture is wired to
inputs X0-X3 and to drive 4's Y0 ([bench I/O](docs/bench_io.md)). Wired bench
01-20 and the 4-7 December owner sessions tested wired inputs and outputs,
input-started motion, limits, switch homing with host-driven switches, PT
records, velocity/JOG/PV, link loss, saves across power cycles, and ten-minute
soaks at 115200, 38400, 19200 and 9600 8N1 ([report index](docs/reports/README.md)).
Keep all drives on one bus at the same serial settings. Real switches and
loads, electrical timing and calibrated shaft measurements remain open. S3 has
hardware evidence; S2 has core/portable compile checks only, with no supported
S2 UART adapter.

ESS replies arrive about five characters after TX end. The runner admits a
35-bit first-reply gap at 115200 in every format (304 µs) and at 38400 8N1
(912 µs) only ([host serial](docs/host_serial.md)).

## Build and use the core

Requires CMake 3.16+ and a C++11 compiler. No Python, firmware SDK or vendor
download is needed to build the exported core package.

```sh
cmake -S . -B core-build -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/absolute/core-install
cmake --build core-build
cmake --install core-build
```

Consumer `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(MotorConsumer LANGUAGES CXX)
find_package(MotorControlRS 1.2.0 EXACT CONFIG REQUIRED)
add_executable(motor_consumer main.cpp)
target_link_libraries(motor_consumer PRIVATE MotorControlRS::MotorControlRS)
set_target_properties(motor_consumer PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
```

Consumer `main.cpp`:

```cpp
#include <MotorControlRS/profiles/ess_rs/Codec.h>

int main() {
    uint8_t request[8] = {};
    const std::size_t length = MotorControlRS::ESS_RS::buildProbe(
        1, request, sizeof(request));
    return length == 8 ? 0 : 1;
}
```

This builds a model-read frame; it sends nothing. Configure the consumer with
`-DCMAKE_PREFIX_PATH=/absolute/core-install`, then build and run it.
Source consumers can use `add_subdirectory` and the same target.

The core ZIP contains `include/`, `src/`, CMake, metadata, license, README and
changelog. Documentation links, examples, tests and references require the full
checkout. Public headers carry API buffer, lifetime, unit and error contracts.

## Operation model

1. Supply the target, actual configuration and required reference evidence.
2. Prepare the typed operation. Invalid or unsupported requests fail before TX.
3. Execute yielded requests through one application-owned transport.
4. Validate replies and return events/time to the sequence.
5. Retain the terminal result and its evidence.

A write acknowledgement is not motion completion. Local cancellation is not a
motor stop. A transmitted write with no confirmed reply may have executed;
never replay it automatically. Raw codecs validate wire access and framing,
not readiness or motion limits.

See [position](docs/ess_position.md), [actions/stop](docs/ess_actions.md),
[observations](docs/ess_reads.md), [units/coordinates](docs/axis_preparation.md)
and [ownership](docs/architecture.md).

The standalone application exports every ESS console operation that sends a
frame or changes state in `ProbeApp.h` (actions, stop, reads, moves, velocity,
homing, settings, recovery, communication and persistence sessions, input
start, groups and discovery); the console calls those functions. Stop escalation has reserved capacity, and a never-transmitted
stop may use one bounded recovery. Transmitted writes are never replayed.
Position-clear qualification is bound to the exact target and configuration;
inspect it with `position-clear qualification`. The application also checks
both home rates against a nominal 50,000 increments/s ceiling using the actual
subdivision. See [homing](docs/ess_homing.md) for native bounds and source limits.

## Position defaults and limits

Typed finite positioning defaults to all of:

- At most **2,000 rpm**.
- At most **50,000 command increments/s**.
- Native acceleration/deceleration time words **100..2,000 ms**.

The speed ceiling is `min(2000, floor(3000000 / subdivision))` rpm: 2,000 up
to subdivision 1,500, 500 at 6,000 and 58 at 51,200. `settings` displays the
current ceiling. Above about 60,000 increments/s firmware `0x0029` can turn a
late `stop normal` into endless creep; see the
[stop normal report](docs/reports/2026-11-04_stop_normal_rate_ceiling.md).
Preparations require the active subdivision and reject excess values without
silent clamping. Explicit caller policies remain possible under the caller's
qualification responsibility.

These defaults come from one tested motor/firmware and are not universal drive
ratings. High-speed reset-like events and persistent RUNNING reports remain
unresolved. [Four-hour testing](docs/reports/2026-10-07_rate_boundary.md),
[408 boundary cases](docs/reports/2026-10-07_position_limits.md) and the
[stop normal study](docs/reports/2026-11-04_stop_normal_rate_ceiling.md) support
the documented envelope. Actual shaft speed, calibrated travel and electrical
timing were not independently measured.

Serial velocity defaults to |rpm| <= 60 and runs of 1..1000 ms unless an
explicit `velocity limits` call admits more ([velocity](docs/ess_velocity.md)).
`position limits set` installs named RAM-only host limits for the selected axis
([position](docs/ess_position.md#named-position-limits-in-the-standalone-application-wired-bench-16)).

ESS observation age expiry defaults to off (`maxAgeUs`/`maximumAgeUs=0`).
TL57 requires a nonzero age budget for stationary evidence. Missing
evidence, generation changes, transaction deadlines and new-event completion
checks still apply. Applications needing time-based expiry must configure it.
No communication-loss stop or industrial certification is claimed. A serial
velocity run kept running through 60 s of bus silence
([wired bench 18](docs/reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md)).

## Firmware and verification

- [Arduino build/flash](docs/esp32_probe.md)
- [Native ESP-IDF build/flash](docs/esp_idf_probe.md)
- [Named finite test scenarios](docs/bench_scenarios.md)
- [Quick/full verifier and CI](docs/verification.md)
- [Generate API documentation](docs/verification.md#api-documentation)
- [Reports by date](docs/reports/README.md) and [coverage by release image](docs/backlog.md#coverage-by-release-image)
- [Source map](docs/source_map.md) and [completed development work](docs/archive/README.md)

```sh
python -m pip install -r scripts/requirements-verification.txt
python scripts/verify.py --mode quick
python scripts/verify.py --mode full
```

Full mode requires the pinned PlatformIO and ESP-IDF toolchains described in
the verification guide. Hosted CI runs quick mode with GCC and Clang, and full
mode for Arduino (PlatformIO 6.1.19) and native ESP-IDF (`espressif/idf:v5.5.5`).
It does not run hardware.

## License and repository

Library source is MIT licensed. Original vendor and Modbus reference files
retain their own licensing and hashes; they are excluded from core packages.
`library.json` controls the version; `Version.h` is generated from it.

Package name: `MotorControl-RS`. Namespace/include/CMake identity:
`MotorControlRS`. The repository is
[`janhavelka/MotorControl-RS`](https://github.com/janhavelka/MotorControl-RS).
The [archived rename guide](docs/archive/reports/2026-10-11_repository_rename.md) records the completed rename and
instructions for updating older clones.
The [FieldCore handoff](docs/fieldcore_handoff.md) records RodTester's existing
software integration and remaining consumer qualification;
FieldCore is not a library dependency.
