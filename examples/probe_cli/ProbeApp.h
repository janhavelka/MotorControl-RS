// SPDX-License-Identifier: MIT
#pragma once
#include "../common/Esp32S3Uart.h"
#include "../common/RtuBusOwner.h"
#include "../common/BenchIo.h"
#include "../common/FixtureWiring.h"
#include "ProbeConsole.h"
#include "MoveRelation.h"
#include "DriveGroup.h"
#include "ProfileCandidate.h"
#include "TargetPair.h"
#include "QualificationConsole.h"
#include "IoQualification.h"
#include "ParameterWrite.h"
#include "InputStartRoute.h"
#include "VelocityPromoted.h"
#include <MotorControlRS/profiles/ess_rs/Position.h>
#include <MotorControlRS/profiles/ess_rs/Reads.h>
#include <MotorControlRS/profiles/ess_rs/Velocity.h>
#include <MotorControlRS/profiles/ess_rs/DriverSettings.h>
#include <MotorControlRS/profiles/ess_rs/Homing.h>

namespace MotorControlRSExample {
/// Accepted range and default of ApplicationOptions::enableWaitMs. The maximum
/// keeps the simple moveby/moveto 5 s preparation deadline 3 s beyond the wait.
constexpr uint32_t ENABLE_WAIT_MIN_MS = 100, ENABLE_WAIT_DEFAULT_MS = 1000, ENABLE_WAIT_MAX_MS = 2000;
/** Age-only expiry is opt-in. Zero keeps checked observations until invalidated
 * by an event/configuration change; it does not prove the drive stayed powered.
 * Transaction deadlines, missing evidence and generation checks always apply. */
struct ApplicationOptions {
    uint32_t observationMaxAgeMs = 0;
    uint32_t moveTimeoutMs = 30000; ///< 1..30000 ms, move and home observation deadline.
    /** HW-15 post-enable wait, ENABLE_WAIT_MIN_MS..ENABLE_WAIT_MAX_MS. After the
     * first service that sees accepted enable or alarm-clear bytes, every motion
     * start on that address (serial starts, input-start arm and trigger, JOG
     * setter, profile candidates) waits or is refused for this long. Set at
     * boot only; `version` reports it. The default 1 s is a margin over one
     * drive's measurement (ignored at 0.59 s, acted on from 0.91 s), not a family
     * bound. Shorter values exist to measure that bound (wired bench 19 E1). */
    uint32_t enableWaitMs = ENABLE_WAIT_DEFAULT_MS;
    ApplicationOptions() {
        // Usable nominal convention, explicitly assumed rather than calibrated.
        positionUnits.commandStepsPerMotorTurn = MotorControlRS::UnitScale(1000, 1, MotorControlRS::ScaleSource::ASSUMED);
    }
    MotorControlRS::UnitConfig positionUnits; ///< Host scales; default 1000 command steps/turn is ASSUMED. No device settings write.
    /** Optional bench outputs/input wired to drive terminals; null hides the
     * bench command. It must outlive the application. Every motor stop request
     * turns its outputs OFF before admission; no other motor command uses it. */
    BenchIo::Port* benchIo = nullptr;
    /** Optional board declaration of wired terminals (FixtureWiring.h). Ignored
     * unless fixtureWiringSupplied: an absent table keeps the legacy defaults
     * (UNCONNECTED at boot, UNKNOWN after `useaddr` and for new group members).
     * A supplied table is validated once at construction and kept, unchanged,
     * as the board declaration; listed addresses take it at boot, after
     * `useaddr` and as new group members, other addresses keep the defaults.
     * An empty supplied table is valid. A table that fails validation makes
     * every declaration of every address UNKNOWN; motor control still starts.
     * Host `wiring` and `group wiring` override only the session declaration. */
    FixtureWiringEntry fixtureWiring[FIXTURE_WIRING_CAPACITY] = {};
    uint8_t fixtureWiringCount = 0; ///< Entries used; more than FIXTURE_WIRING_CAPACITY is invalid.
    bool fixtureWiringSupplied = false; ///< Distinguishes an absent table from an empty one.
    /** Optional board declaration of the drive input terminal each bench output
     * drives (BenchIo order relay1, relay2, mosfet1, mosfet2; -1 none), used by
     * the input-start trigger (wired bench 08) and reported by `wiring`. Ignored
     * unless benchOutputTerminalsSupplied; an invalid map leaves the trigger
     * unavailable and the wiring declarations unchanged. */
    int8_t benchOutputTerminals[FIXTURE_BENCH_OUTPUTS] = {FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE,
                                                         FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE};
    bool benchOutputTerminalsSupplied = false;
};
/** Construct the shared standalone application in required PSRAM and initialize
 * its one UART/capture owner. Failure is explicit; there is no internal-RAM
 * fallback. Pins/topology are supplied by the selected example configuration.
 * Call once from the same task that subsequently calls serviceApplication().
 */
bool beginApplication(const Esp32S3Uart::Pins&, bool receiverDisabledDuringTransmit,
                      const ApplicationOptions& = ApplicationOptions());
/// One bounded cooperative console/owner service turn, including an idle yield.
void serviceApplication();

/** Use the shared bounded scan. Null inspects retained evidence without I/O.
 * The view borrows application storage for synchronous use on the owner task. */
Probe::Action requestDiscovery(const Probe::DiscoveryCommand*, Probe::DiscoveryView&);

/** Snapshot the active bus binding for a non-changing Lichuan probe. The host
 * tuple is caller-declared. Rebinding, recovery and serial changes expire it. */
struct ProfileProbeTarget {
    MotorControlRS::ReadTarget target;
    HostTuple tuple;
    uint32_t serialGeneration = 0, configurationGeneration = 0, coordinateGeneration = 0;
};
struct Lc57ProbeTarget : ProfileProbeTarget {};
struct Tl57ProbeTarget : ProfileProbeTarget {};
/** Snapshot, submit and retain a TL57 responder probe through the shared owner. */
MotorControlRS::Status inspectTl57ProbeTarget(uint8_t address, Tl57ProbeTarget& output);
MotorControlRS::Status submitTl57Probe(const Tl57ProbeTarget&, uint32_t& operationId);
bool copyTl57ProbeResult(uint32_t operationId, Probe::Tl57ProbeResult& output);
bool acknowledgeTl57ProbeDelivery(uint32_t operationId);
bool cancelTl57Probe(uint32_t operationId);
/** Submit one bounded non-changing read through the shared owner. Optional
 * fixture facts apply only to this binding. No probe or factory word supplies them.
 */
MotorControlRS::Status submitTl57Read(const Tl57ProbeTarget&,
    MotorControlRS::Lichuan_TL57_RS485::ReadKind, uint32_t& operationId,
    const MotorControlRS::Lichuan_TL57_RS485::ReadInterpretation& =
        MotorControlRS::Lichuan_TL57_RS485::ReadInterpretation());
/** Copy historical evidence. A superseded binding is marked stale. */
bool copyTl57ReadResult(uint32_t operationId, Probe::Tl57ReadResult& output);
bool acknowledgeTl57ReadDelivery(uint32_t operationId);
bool cancelTl57Read(uint32_t operationId);
/** Submit an explicit TL57 action. Both stop policies interrupt only TL57 work at this address. */
MotorControlRS::Status submitTl57Action(const Tl57ProbeTarget&, const MotorControlRS::ActionRequest&, uint32_t& operationId);
bool copyTl57ActionResult(uint32_t operationId, Probe::Tl57ActionResult& output);
bool acknowledgeTl57ActionDelivery(uint32_t operationId);
bool cancelTl57Action(uint32_t operationId);
/** Submit a bounded TL57 JOG. The owner services its stop. */
MotorControlRS::Status submitTl57Jog(const Tl57ProbeTarget&, const Probe::Tl57JogCommand&, uint32_t& operationId);
bool copyTl57JogResult(uint32_t operationId, Probe::Tl57JogResult& output);
bool acknowledgeTl57JogDelivery(uint32_t operationId);
bool cancelTl57Jog(uint32_t operationId);
/** Submit a finite TL57 move with this endpoint's checked state and coordinate facts. */
MotorControlRS::Status submitTl57Move(const Tl57ProbeTarget&, const MotorControlRS::Lichuan_TL57_RS485::PositionCommand&,
    const MotorControlRS::AxisConfig&, const MotorControlRS::AxisReference&,
    const MotorControlRS::Lichuan_TL57_RS485::PositionPrerequisites&, uint32_t& operationId);
bool copyTl57MoveResult(uint32_t operationId, Probe::Tl57MoveResult& output);
bool acknowledgeTl57MoveDelivery(uint32_t operationId);
bool cancelTl57Move(uint32_t operationId);
/** Submit a checked TL57 settings edit: stored path, homing parameters or soft
 * limits. The caller supplies this endpoint's stationary state and a trigger
 * inhibition for this exact candidate lasting through the bounded edit and
 * readback. No trigger, enable or save is sent.
 */
MotorControlRS::Status submitTl57Settings(const Tl57ProbeTarget&, const MotorControlRS::Lichuan_TL57_RS485::SettingsCandidate&,
    const MotorControlRS::Lichuan_TL57_RS485::SettingsPrerequisites&, uint32_t& operationId);
/** Read the path policy, homing parameters or soft limits (slot 0), or one
 * stored position or speed slot. */
MotorControlRS::Status submitTl57SettingsRead(const Tl57ProbeTarget&, MotorControlRS::Lichuan_TL57_RS485::SettingsKind,
    uint8_t slot, uint32_t& operationId);
/** Change one TL57 serial word (prepareSerialChange) at the target's route.
 * Requires the edit prerequisites for the SERIAL candidate and the change's
 * switch, endpoint and route-back declarations. The plan bounds the checks
 * that may follow: 1..SERIAL_MAX_CHECKS reads, none before delayUs after the
 * write settled, none after windowUs more. One transition at a time; nothing
 * saves, restarts or switches the host tuple.
 */
MotorControlRS::Status submitTl57SerialChange(const Tl57ProbeTarget&, const MotorControlRS::Lichuan_TL57_RS485::SerialChange&,
    const MotorControlRS::Lichuan_TL57_RS485::SettingsPrerequisites&, const Probe::Tl57SerialPlan&, uint32_t& operationId);
/** Read one stored serial word at the target's route. */
MotorControlRS::Status submitTl57SerialRead(const Tl57ProbeTarget&, MotorControlRS::Lichuan_TL57_RS485::SerialField,
    uint32_t& operationId);
/** One check read of the open transition at the target's route: its address
 * and the host's current tuple. The caller switches the host tuple first. */
MotorControlRS::Status submitTl57SerialCheck(const Tl57ProbeTarget&, uint32_t& operationId);
/** Copy the open or last serial transition; false when there is none. */
bool copyTl57SerialTransition(MotorControlRS::Lichuan_TL57_RS485::SerialTransition& output);
/** Save (preparePersistence). The request carries the caller's configuration
 * backup of this binding. FACTORY_RESTORE is refused before any TX. */
MotorControlRS::Status submitTl57Persistence(const Tl57ProbeTarget&, const MotorControlRS::Lichuan_TL57_RS485::PersistenceRequest&,
    const MotorControlRS::Lichuan_TL57_RS485::SettingsPrerequisites&, uint32_t& operationId);
/** Settings, serial and save results share these. */
bool copyTl57SettingsResult(uint32_t operationId, Probe::Tl57SettingsResult& output);
bool acknowledgeTl57SettingsDelivery(uint32_t operationId);
bool cancelTl57Settings(uint32_t operationId);
/** Start a checked native home (prepareHome). The application keeps the axis
 * reserved after a possible start of a moving method until a stop settles it.
 */
MotorControlRS::Status submitTl57Home(const Tl57ProbeTarget&, const MotorControlRS::Lichuan_TL57_RS485::HomeCommand&,
        const MotorControlRS::Lichuan_TL57_RS485::HomePrerequisites&, uint32_t& operationId);
bool copyTl57HomeResult(uint32_t operationId, Probe::Tl57HomeResult& output);
bool acknowledgeTl57HomeDelivery(uint32_t operationId);
bool cancelTl57Home(uint32_t operationId);
MotorControlRS::Status inspectLc57ProbeTarget(uint8_t address, Lc57ProbeTarget& output);
MotorControlRS::Status submitLc57Probe(const Lc57ProbeTarget&, uint32_t& operationId);
/** Copy historical terminal evidence without consuming it. Acknowledge delivery
 * separately, then call releaseOperation. Local cancellation never sends a stop. */
bool copyLc57ProbeResult(uint32_t operationId, Probe::Lc57ProbeResult& output);
bool acknowledgeLc57ProbeDelivery(uint32_t operationId);
bool cancelLc57Probe(uint32_t operationId);

/** Uses the current LC binding from inspectLc57ProbeTarget and one absolute read budget.
 * The operation result remains available until acknowledged and explicitly released.
 */
MotorControlRS::Status submitLc57Read(const Lc57ProbeTarget&,
    const MotorControlRS::Lichuan_LC57BK_RS485::ReadRequest&, uint32_t& operationId);
/** Passive copy. The stale flag marks historical evidence from a superseded binding. */
bool copyLc57ReadResult(uint32_t operationId, Probe::Lc57ReadResult& output);
bool acknowledgeLc57ReadDelivery(uint32_t operationId);
bool cancelLc57Read(uint32_t operationId);

/** Submit the documented LC57BK emergency stop, alarm reset or position zero. */
MotorControlRS::Status submitLc57Action(const Lc57ProbeTarget&, const Probe::Lc57ActionCommand&, uint32_t& operationId);
bool copyLc57ActionResult(uint32_t operationId, Probe::Lc57ActionResult& output);
bool acknowledgeLc57ActionDelivery(uint32_t operationId);
bool cancelLc57Action(uint32_t operationId);

/** Reserve the LC axis for one finite move. The target binds the supplied fixture
 * declarations to this endpoint and its current generations. Start with
 * inspectLc57PositionPrerequisites, then supply the operation-specific facts.
 * Status/stationary facts come from setLc57Qualification. Native and common
 * requests use the same owner and existing explicit emergency stop.
 */
MotorControlRS::Status submitLc57Position(const Lc57ProbeTarget&, const Probe::Lc57PositionCommand&, uint32_t& operationId);
/** Seed a fresh binding and the current host status/stationary declarations.
 * No wire request is sent. The caller supplies the remaining fixture facts.
 */
MotorControlRS::Status inspectLc57PositionPrerequisites(const Lc57ProbeTarget&,
    MotorControlRS::Lichuan_LC57BK_RS485::MovePrerequisites&);
bool copyLc57PositionResult(uint32_t operationId, Probe::Lc57PositionResult& output);
bool acknowledgeLc57PositionDelivery(uint32_t operationId);
bool cancelLc57Position(uint32_t operationId);

/** Snapshot the current endpoint binding and read declarations, without traffic.
 * The application owns the bounded stop and requires an attributable control
 * reply. A failed or cancelled run can retain an obligation to explicitly stop.
 */
MotorControlRS::Status inspectLc57VelocityPrerequisites(const Lc57ProbeTarget&,
    MotorControlRS::Lichuan_LC57BK_RS485::VelocityPrerequisites&);
MotorControlRS::Status submitLc57Velocity(const Lc57ProbeTarget&, const Probe::Lc57VelocityCommand&, uint32_t& operationId);
bool copyLc57VelocityResult(uint32_t operationId, Probe::Lc57VelocityResult& output);
bool acknowledgeLc57VelocityDelivery(uint32_t operationId);
bool cancelLc57Velocity(uint32_t operationId);

/** Snapshot the current settings binding and host read declarations with no traffic.
 * The caller supplies independent input inhibition for the entire update. */
MotorControlRS::Status inspectLc57SettingsPrerequisites(const Lc57ProbeTarget&,
    MotorControlRS::Lichuan_LC57BK_RS485::SettingsPrerequisites&);
MotorControlRS::Status submitLc57Settings(const Lc57ProbeTarget&, const Probe::Lc57SettingsCommand&, uint32_t& operationId);
bool copyLc57SettingsResult(uint32_t operationId, Probe::Lc57SettingsResult& output);
bool acknowledgeLc57SettingsDelivery(uint32_t operationId);
bool cancelLc57Settings(uint32_t operationId);

/** Snapshot the current home binding, then supply method-specific fixture
 * facts. A possible start invalidates the previous coordinate generation. */
MotorControlRS::Status inspectLc57HomePrerequisites(const Lc57ProbeTarget&,
    MotorControlRS::Lichuan_LC57BK_RS485::HomePrerequisites&);
MotorControlRS::Status submitLc57Home(const Lc57ProbeTarget&, const Probe::Lc57HomeCommand&, uint32_t& operationId);
bool copyLc57HomeResult(uint32_t operationId, Probe::Lc57HomeResult& output);
bool acknowledgeLc57HomeDelivery(uint32_t operationId);
bool cancelLc57Home(uint32_t operationId);

/** A host-only fixture declaration. Success returns the new facts with their binding.
 * Reinspect the target after a change. The caller must revoke stationary evidence
 * after external activity and redeclare facts after unobserved configuration changes.
 */
MotorControlRS::Status setLc57Qualification(const Lc57ProbeTarget&, const Probe::Lc57QualificationCommand&,
    MotorControlRS::Lichuan_LC57BK_RS485::ReadQualification& output);
MotorControlRS::Status inspectLc57Qualification(const Lc57ProbeTarget&,
    MotorControlRS::Lichuan_LC57BK_RS485::ReadQualification& output);

/** Copy a fresh terminal baseline with caller facts unset and declared wiring
 * copied. ASSIGN uses selected-axis IO settings; other purposes use CONFIG.
 * Group members support FINITE_MOVE inputs only. Rejection preserves output. */
MotorControlRS::Status inspectIoQualification(uint8_t address, uint8_t terminal, IoPurpose, IoQualification& output, bool member = false);
/** Validate and copy one exact supplied record while idle. No motor traffic.
 * Replaces the previous purpose for that terminal. Non-assignment purposes
 * require candidate == current assignment. */
MotorControlRS::Status installIoQualification(const IoQualification&);
/** Copy retained facts and their current validity. Assignment requires the same
 * settings/state read identities. Does not refresh the supplied fact age.
 * An absent record or different purpose returns false and preserves outputs. */
bool copyIoQualification(uint8_t address, uint8_t terminal, IoPurpose, IoQualification& output, bool& valid, bool member = false);
/** Revoke future use and cancel unsent dependent work. Local revocation is not a stop. */
MotorControlRS::Status revokeIoQualification(uint8_t address, uint8_t terminal, IoPurpose, bool member = false);
/** The recorded input status mapping (IoStatusRecord.h, wired bench 05) of
 * input terminal 0..3 of the selected axis or a group member. True only when
 * that exact target and binding has a fresh checked identity read whose model
 * and firmware a record names; output is unchanged otherwise. Console token
 * `recorded`; installIoQualification refuses a stated mapping that contradicts
 * an applicable record. No bus traffic. */
bool copyRecordedInputMapping(uint8_t address, uint8_t terminal, MotorControlRS::ESS_RS::IoStatusMapping& output,
                              bool member = false);
/** The recorded output status mapping (IoStatusRecord.h, wired bench 06) of
 * output 0 (Y0) or 1 (Y1) of the selected axis, under the same identity rule.
 * The record has Y0 after inversion for 0x4EEA/0x0029; Y1 has none. Console
 * token `recorded` in an output install; a stated mapping that contradicts it is
 * refused (mapping_contradicts_record). No bus traffic. */
bool copyRecordedOutputMapping(uint8_t address, uint8_t output, MotorControlRS::ESS_RS::IoStatusMapping& mapping);
/** Read one typed settings group through the ordinary owner. Segment groups
 * require index 1..16. Copy results with copySettingsResult; release explicitly.
 * Calls run in the service task and preserve operationId on rejection. */
MotorControlRS::Status submitDriverRead(uint8_t address, MotorControlRS::ESS_RS::DriverGroup,
                                      uint32_t& operationId, uint8_t segmentIndex = 0);
/** Submit an exact selected-axis settings candidate using retained checked reads
 * and supplied qualification. Same API as console settings writes; no replay.
 * DRIVE fields need four current CONFIGURE input records (io qualification,
 * installIoQualification), except subdivision alone on the passive unconnected
 * path. The tuning experiments (input filter 2/3, position-error threshold
 * 1..4000) take the passive path or the same CONFIGURE records; PT, PV and
 * start records take the passive path or four SEGMENT records. A refusal the
 * input facts decide returns detail QUALIFICATION_REQUIRED, msg the reason
 * (input_facts_required, input_facts_stale or input_active; copySettingsRefusal)
 * and sends no frame. An IO update refused for a terminal without matching
 * `assign` facts keeps detail INVALID; msg and copySettingsRefusal name the
 * cause (purpose assign, wiring_unknown or assign_facts_required, _stale or
 * _differ) and its terminal (x0..x3, y0, y1). An update without a current read
 * of its group keeps detail INVALID with msg settings_stale; copySettingsRefusal
 * names the read (purpose configure, readFirst e.g. "driver read"). */
MotorControlRS::Status submitDriverSettings(uint8_t address, const MotorControlRS::ESS_RS::DriverRequest&, uint32_t& operationId);
/** Restore the six homing words 0x0031..0x0036 (method, search and return
 * rates, ramp, raw offset pair) of the selected axis from an earlier checked
 * home read of the same drive and binding (snapshotId = that read's operation
 * ID; the first checked read of the binding and the seven most recent are
 * kept, so the state before the first write survives the restoration's own
 * reads): one FC10 to the reviewed 0x0031/6 window
 * with the exact words (D7, a nonzero offset included), no start, then one FC03
 * readback. Needs fresh stopped, alarm-free state with zero speed, a fresh
 * checked configuration and no input with function 11 unless a current
 * CONFIGURE record states triggers inhibited. The axis stays reserved until the
 * readback; a write with unknown execution keeps it reserved and refuses the
 * next write until a checked home read settles it. Nothing is resent. A
 * possible write expires home qualification and prepared work, as a stored
 * homing policy does; the position counter is untouched. Copy the session with
 * copyParameterWrite. Refusal detail is the Probe::Action and sends nothing. */
MotorControlRS::Status restoreHomingParameters(uint32_t snapshotId, uint32_t& operationId);
/** The same for the three velocity (JOG) words 0x001D..0x001F from an earlier
 * checked velocity read (0x001D/3 window); inputs with functions 8-10 refuse
 * unless inhibited; a velocity read settles an unknown write. */
MotorControlRS::Status restoreVelocityParameters(uint32_t snapshotId, uint32_t& operationId);
/** JOG setter (wired bench 14), the console `velocity jog set SPEED ACCEL DECEL`:
 * one FC10 of the speed, acceleration and deceleration words to 0x001D/3 with no
 * start, then one FC03 readback, in the restore session (copyParameterWrite).
 * Needs a checked velocity read of the selected axis and binding first, a nonzero
 * signed speed whose magnitude lies within the input velocity limit (inputs 8-10
 * run at the stored speed: 60 rpm; raised limits are serial-only), ramp words
 * 0..2000, fresh stopped state, no active input with function 8-10 and CONFIGURE
 * facts with triggers inhibited for any 8-10 input. Refusal detail is the
 * Probe::Action; copySettingsRefusal names the reason. Nothing is resent. */
MotorControlRS::Status setJogParameters(int16_t speedRpm, uint16_t accelerationTime, uint16_t decelerationTime,
                                       uint32_t& operationId);
/** Velocity limits of the selected axis (wired bench 14, D6/D12), the console
 * `velocity limits` route. A null or SHOW command copies the active envelope;
 * QUALIFY arms one exact run above the legacy envelope (the cell's subdivision
 * must equal the checked 0x0011; one cell at a time, none while raised), which
 * its admitted run consumes; RAISE admits the promoted table and its
 * interpolation rule (VelocityLimits.h), not while a cell is armed or its run is
 * active; RESET returns to the legacy envelope. Raised limits apply to serial
 * runs only. Unknown kinds return Probe::Action::INVALID as the refusal
 * detail with reason invalid_request. Local, no traffic.
 * `useaddr`, recovery, a host tuple change and a restart also return to legacy.
 * Refusal detail is the Probe::Action; output.reason names it. */
MotorControlRS::Status velocityLimits(const Probe::VelocityLimitsCommand* command, Probe::VelocityLimitsView& output);
/** Install named position limits for the selected axis (wired bench 16, D6/D12),
 * the console `position limits set RPM RATE RAMP case NAME`. command.kind must
 * be SET; the values must lie within the wire ranges (rpm 1..3000, rate
 * 1..2,560,000 increments/s, minimum ramp 0..2000 ms) and the case name follow
 * positionLimitsCaseValid. The install replaces the core defaults for the
 * selected axis's finite moves and staging until `recover`, `useaddr`, a
 * configuration change, a host tuple change, revokePositionLimits or a restart;
 * each admitted move result echoes the case and values. Interrupts keep their
 * original move's limits; group moves, input-started moves and homing keep the
 * defaults. Local, no traffic; a refusal keeps the previous install and output
 * shows the active limits with the reason. Refusal detail is the Probe::Action. */
MotorControlRS::Status installPositionLimits(const Probe::PositionLimitsCommand& command, Probe::PositionLimitsView& output);
/** Copy the active position limits of the selected axis (`position limits`):
 * the install while it is current, else the core defaults, with the speed
 * ceilings at the checked subdivision. False only before the application starts. */
bool inspectPositionLimits(Probe::PositionLimitsView& output);
/** Return the selected axis to the core position defaults (`position limits
 * default`). Admitted moves keep the limits they were admitted with. Local. */
MotorControlRS::Status revokePositionLimits();
/** State the facts of one exact drive communication change (wired bench 17),
 * the console `communication qualification install FIELD VALUE stationary
 * effects route-back [dip-off]`. command.action must be INSTALL, every fact the
 * field needs set (dip-off for ADDRESS only: SW2-SW5 go OFF before the
 * activation restart). The statement binds the selected target, its binding,
 * configuration and host serial generations and expires after
 * COMMISSIONING_FACTS_MAX_AGE_US; the next parsed `communication begin` takes
 * it before any check, refused or not, and a begin without a valid statement of the
 * same request is refused before TX. The begin's write is handed to the runner
 * only before the statement expires; still queued at the expiry, it ends unsent
 * (NOT_TRANSMITTED). Refused while a commissioning lease or a
 * discovery scan is held. Local, no traffic. Refusal detail is the
 * Probe::Action; output.reason names a specific cause. */
MotorControlRS::Status installCommunicationFacts(const Probe::CommunicationFactsCommand& command,
                                                 Probe::CommunicationFactsView& output);
/** Copy the stated communication facts and their validity now. False only before the application starts. */
bool inspectCommunicationFacts(Probe::CommunicationFactsView& output);
/** Clear the stated communication facts. Local. */
MotorControlRS::Status revokeCommunicationFacts();
/** State the facts of one save (wired bench 17), the console `persistence
 * qualification install KIND stationary effects route-back backup TOKEN
 * [complete-backup]`: bound and age-limited like installCommunicationFacts and
 * consumed by the next `persistence begin`, whose save write likewise ends
 * unsent if still queued when the statement expires. The statement binds the persistence
 * endpoint: the confirmed responding endpoint inside an open communication
 * session, else the selected axis; the begin needs it for the snapshot's
 * endpoint. TOKEN is nonzero, the first 32 bits of the SHA-256 of the harness
 * field table. FACTORY_RESTORE is refused ("recommissioning_unavailable"), as
 * is `persistence begin factory-restore`, until the restricted recommissioning
 * sequence of prompt 17 item 6 exists. Allowed inside the commissioning lease. Local. */
MotorControlRS::Status installPersistenceFacts(const Probe::PersistenceFactsCommand& command,
                                               Probe::PersistenceFactsView& output);
/** Copy the stated persistence facts and their validity now. False only before the application starts. */
bool inspectPersistenceFacts(Probe::PersistenceFactsView& output);
/** Clear the stated persistence facts. Local. */
MotorControlRS::Status revokePersistenceFacts();
/** Communication-setting session (wired bench 17, docs/ess_communication.md),
 * the console `communication` routes, which call this function. A null command
 * inspects; PREVIEW changes nothing. BEGIN takes the stated facts
 * (installCommunicationFacts) before any check, then reads, writes the one
 * setting and confirms it; SELECT_*, CONFIRM_* and FINISH follow that session.
 * output always holds the current session view, also on refusal; its context
 * pointer is valid until the next serviceApplication turn or session call.
 * Rejection detail is the Probe::Action. Call from the service task. A confirmed
 * setting is register evidence of the responding drive, not a saved value. */
MotorControlRS::Status communicationSession(const Probe::CommunicationCommand* command,
                                            Probe::CommunicationView& output);
/** Persistence session (wired bench 17, docs/ess_persistence.md), the console
 * `persistence` routes, which call this function; this is the explicit save. A
 * null command inspects. SNAPSHOT reads the drive's before-values; BEGIN of SAVE
 * takes the stated facts (installPersistenceFacts) and sends the save command;
 * VERIFY reads the values back. FINISH ends the session. The standalone
 * witness takes BASELINE after SNAPSHOT and before SAVE, then MARKER after
 * the quiet interval. RESTART states an independently observed power cycle.
 * RESTORE instead states no restart and requests the exact checked inverse.
 * Both require the current SAVE and marker IDs, a fresh observation ID and
 * the controller completion time. Neither route starts the motor.
 * Copy the retained evidence before a new snapshot. At most two save admissions per
 * controller boot. BEGIN of FACTORY_RESTORE is refused before TX. output holds
 * the current view, also on refusal; its pointers are valid until the next
 * serviceApplication turn or session call. Rejection detail is the
 * Probe::Action. Call from the service task. Verification is register evidence,
 * not proof that nonvolatile saving completed. Nothing is resent. */
MotorControlRS::Status persistenceSession(const Probe::PersistenceCommand* command,
                                          Probe::PersistenceView& output);
/** The custom node route back of wired bench 17 (`persistence node ...`, D7).
 * RECORD (local) retains target, `0x0013` word and source read ID of the
 * current checked session snapshot, normally S1. RESTORE writes exactly that
 * word back (FC06, then an FC03 readback) inside a later snapshot lease of the
 * same drive: command.word and command.source must equal the record,
 * command.dipObserved states the operator's observation of SW2-SW5, and the
 * snapshot's identity read, at most COMMISSIONING_FACTS_MAX_AGE_US old, must
 * show `0x0002` equal to the drive's address with another word in `0x0013`,
 * and the write is handed to the runner only before that read expires.
 * Any other request is refused before bus admission; the write is one attempt,
 * never resent. INSPECT copies the state. *reason names a refusal. */
MotorControlRS::Status persistenceNode(const Probe::NodeCommand& command, Probe::NodeView& output,
                                       const char** reason = nullptr);
/** Control and tuning candidates (wired bench 15, `tuning candidates`). SHOW
 * reports the deviation-threshold D6 call of the selected axis; THRESHOLD names
 * one value 4001..65535 for 0x010A, bound to the selected address, binding and
 * host serial generation (`useaddr`, recovery, a host tuple change, RESET and a
 * restart drop it); CHECK runs the ordinary admission of one control or tuning
 * field without any frame and reports the rule that admits it (row,
 * listed_current or exact_restore) or the refusal reason, and the pinned read
 * an exact restore would use. Updates themselves use the ordinary setters.
 * Refusal detail is the Probe::Action. */
MotorControlRS::Status tuningCandidates(const Probe::CandidatesCommand& command, Probe::CandidatesView& output);
/// Copy the current or finished restore session; another ID preserves output.
bool copyParameterWrite(uint32_t operationId, Probe::ParameterWriteView& output);
/** Copy the input-facts cause of the settings or profile-stage refusal just
 * returned by a submit call or console command: reason, read_first, purpose and
 * terminal. Valid until the next serviceApplication turn or admission attempt.
 * False when the latest refusal had another cause. No traffic.
 * A selected move or stage readiness refusal includes the drive address and
 * the first failed check. start_speed_relation needs renewed independent
 * evidence. start_speed_above_request means the request is below the minimum.
 * The same reason is returned as the submit call's status message.
 * Wired bench 07: also a motion refusal of the shared stop/release rule
 * (purpose motion): moves, stages, group moves, velocity and home with an
 * assigned function 4-6 input active, stale or of unknown mapping, and enable
 * with an assigned release input active. Wired bench 02 W05: also an IO
 * update refused for a terminal without matching assign facts (purpose assign). */
bool copySettingsRefusal(Probe::SettingsRefusal& output);

/** Explicit stop on a configured address (selected axis, `group set` member or
 * board-table address, D21) or a previously checked one, through the same
 * admission and owner path as the console. Rejection preserves operationId.
 * Two primary results and two same-address fast-escalation reserves are separate
 * from ordinary work. A never-transmitted stop may use one bounded recovery;
 * a transmitted stop is never replayed. Call from the service task. */
MotorControlRS::Status submitStop(uint8_t address, const MotorControlRS::StopPolicy&, uint32_t& operationId);
/** One drive action on a checked address (1..247), through the admission and
 * owner path of the console `enable`, `motor-release`, `alarm-clear`,
 * `position-clear` and `stop` commands, which call this function. STOP is
 * submitStop. Call from the service task. Rejection preserves operationId; the
 * status detail is the Probe::Action, for example UNAVAILABLE (address not
 * checked, or for ENABLE a fresh input status with an assigned release input
 * active: copySettingsRefusal names it), AXIS_CONFLICT (work on that address),
 * BUSY (discovery, commissioning or a group sequence), RECOVERY_REQUIRED,
 * RESULTS_FULL or QUEUE_FULL.
 * - ENABLE and CLEAR_ALARM start the ApplicationOptions::enableWaitMs hold
 *   at the first service that sees accepted bytes. Alarm clear is admitted against a stuck
 *   historical conflict only in the witnessed wired bench 15 state (alarm 5,
 *   motion word 28, speed 0, equal positions) after an uncertain finite move.
 * - RELEASE: ordinary winding release. Observation lasts up to the configured
 *   stop window (brake output, wired bench 06). After a failed transmitted stop
 *   use submitReleaseAfterStop.
 * - CLEAR_POSITION: devicePosition must be 0 (else UNSUPPORTED). Requires
 *   installPositionClearQualification (QUALIFICATION_REQUIRED) and fresh
 *   stopped, enabled, alarm-free state (UNAVAILABLE). Expires the host origin.
 * Copy evidence with copyActionResult; a terminal copy marks delivery and
 * releaseOperation frees it. The result is never recycled before that. An
 * acknowledgement is not completion; OBSERVED completion is the drive's state
 * report, not a measured shaft state. No retry, replay or automatic stop. */
MotorControlRS::Status submitAction(uint8_t address, const MotorControlRS::ActionRequest&, uint32_t& operationId);
/** Host transport recovery, the console `recover` command, which calls this
 * function. Never a motor command: it settles the bus owner and UART and bumps
 * the binding generation, so every checked fact, cache, group member and probe
 * result expires. Unsent sequenced work is cancelled; a never-transmitted held
 * stop takes this recovery as its one attempt. BUSY while a serial velocity run
 * owes its stop; RESULTS_FULL while an earlier recovery runs or its result is
 * not yet delivered. Rejection preserves operationId; the status detail is the
 * Probe::Action. Call from the service task. Copy with copyRecoveryResult; a
 * terminal copy marks delivery and releaseOperation frees it. RECOVERED is
 * host transport evidence, not drive state or a stop. No retry. */
MotorControlRS::Status submitRecovery(uint32_t& operationId);
/** Copy a submitRecovery result. pending stays true, with output unchanged,
 * until the recovery ends; a terminal copy marks delivery. A result displaced
 * by a held stop's recovery is still copied. Console results and wrong IDs
 * preserve both outputs. No traffic. */
bool copyRecoveryResult(uint32_t operationId, Rtu::RecoveryResult& output, bool& pending);
/** Copied application action evidence. Recovery and the zero-byte attempt before
 * recovery remain separate from the action's eventual write and observation. */
struct ActionResult {
    MotorControlRS::ESS_RS::ActionContext action;
    bool pending = false, interruptedByStop = false, stopEscalation = false;
    uint32_t replacedOperationId = 0, recoveryOperationId = 0;
    bool beforeRecoveryKnown = false;
    Rtu::Completion beforeRecovery;
    Rtu::RecoveryResult recovery;
};
/** Copy a submitAction, submitStop or submitReleaseAfterStop result; console
 * results are not copied. A terminal copy marks
 * delivery, allowing explicit releaseOperation or documented stop-slot reuse.
 * Pending includes attached recovery, even after the action ends. Pending copies
 * do not acknowledge delivery or release storage. Wrong IDs/kinds preserve output. */
bool copyActionResult(uint32_t operationId, ActionResult& output);
struct ReleaseAfterStopPrerequisites {
    MotorControlRS::ReadTarget target;
    uint32_t configurationGeneration = 0;
    uint64_t qualifiedUs = 0;
    bool mechanicsPermitRelease = false, externalTriggersInhibited = false;
};
/** Inspect the current binding/configuration/time for an exact retained failed
 * transmitted stop on the selected axis. Supplied-fact flags are returned false.
 * No traffic, fixture inference or change to the failed stop occurs. */
MotorControlRS::Status inspectReleaseAfterStop(uint32_t failedStopId, ReleaseAfterStopPrerequisites& output);
/** Explicitly release winding drive after that failed stop. Supply the actual
 * mechanical and external-trigger facts against inspectReleaseAfterStop's
 * snapshot. Generation and observation-age policy are checked again before TX.
 * RELEASED does not prove standstill or clear possible-motion uncertainty.
 * Enable/alarm clear remain blocked; no restart or replay follows. */
MotorControlRS::Status submitReleaseAfterStop(uint32_t failedStopId,
    const ReleaseAfterStopPrerequisites&, uint32_t& operationId);

/** Submit through the same owner/admission/polling path as console moves.
 * Existing configuration, state and motion-profile reads establish readiness.
 * Call from the serviceApplication task. Output ID is unchanged on rejection.
 * moveBy requests relative motion: steps are native command
 * increments; other units use the motor frame, except millimetres (load frame).
 * Scales come from ApplicationOptions::positionUnits or host axis configuration.
 * Optional setup policy defaults to full write. USE_STORED requires a matching
 * remembered profile/binding in this example; it does not detect an unseen reset.
 * During the configured enable wait, these API calls return BUSY without
 * traffic. The console's moveby/moveto commands wait through that window.
 * Each bus address retains its wait across selection, group changes and recovery;
 * fresh readiness reads do not shorten it.
 */
// Convenience targets round to nearest command step, ties to even, at most
// half a step. Use submitMove for explicit EXACT or another rounding policy.
MotorControlRS::Status moveBy(MotorControlRS::Rational value, MotorControlRS::PositionUnit unit,
                            uint32_t& operationId, uint16_t speedRpm = 60,
                            MotorControlRS::MoveSetup = MotorControlRS::MoveSetup::WRITE_ALL);
/// Absolute target. Engineering coordinates require their configured origin/scales.
MotorControlRS::Status moveTo(MotorControlRS::Rational value, MotorControlRS::PositionUnit unit,
                            uint32_t& operationId, uint16_t speedRpm = 60,
                            MotorControlRS::MoveSetup = MotorControlRS::MoveSetup::WRITE_ALL);
/// Advanced units/frame/rounding/absolute request; configuration generation is checked, not rebound.
MotorControlRS::Status submitMove(const MotorControlRS::PositionRequest&, uint16_t speedRpm,
                            uint32_t& operationId,
                            MotorControlRS::MoveSetup = MotorControlRS::MoveSetup::WRITE_ALL);
/// Copy current host coordinates/scales/generation for an advanced request; no bus traffic.
bool positionConfiguration(MotorControlRS::AxisConfig&);
/** Small copied progress/result. Observation flags describe drive reports;
 * success requires the existing new RUNNING then ARRIVED sequence. */
struct MoveProgress {
    bool pending = false, runningObserved = false, interruptedByStop = false, uncertain = false;
    bool observationKnown = false;
    uint16_t rawAlarm = 0, rawMotion = 0;
    MotorControlRS::ActionOutcome outcome = MotorControlRS::ActionOutcome::NONE;
    MotorControlRS::ActionExecution execution = MotorControlRS::ActionExecution::NOT_TRANSMITTED;
    MotorControlRS::ActionCompletion completion = MotorControlRS::ActionCompletion::NOT_OBSERVED;
    MotorControlRS::Status status;
    int64_t effectiveNative = 0;
    /// Position-limits install the move was admitted under; empty under the
    /// core defaults (wired bench 16). An interrupt replacement keeps its
    /// original's case.
    char positionLimitsCase[Probe::POSITION_LIMITS_CASE_CAPACITY] = {};
};
/// Cached inspection only; serviceApplication performs actual bus polling.
bool moveProgress(uint32_t operationId, MoveProgress&);
/// Explicitly free a completed programmatic move result; does not stop the motor.
bool releaseMove(uint32_t operationId);
/** Explicit native stored-profile start-or-interrupt, through the ordinary
 * owner. Original must be an active acknowledged programmatic observed move,
 * with native unwrapped steps and no consumed reference/soft-limit dependence.
 * Simple-motion parent/child IDs are unsupported. command must request
 * INTERRUPT_CURRENT/USE_STORED and exactly match the independently retained original
 * qualification. Its .stored field is ignored: this application supplies that
 * witness, never the new candidate. Rejection preserves operationId and old work.
 * A separate ordinary result is reserved before superseding old observation;
 * in-flight work settles first. A known completed original cancels the unsent
 * replacement. RUNNING clear in a current checked explicit state-read motion
 * sample whose read began after the original's start ACK (not proven arrival;
 * no speed word is required) refuses before TX with status detail
 * Probe::Action::ORIGINAL_STOPPED, or cancels an unsent replacement. The
 * observer's own polls do not decide. Without such a sample, a physical
 * finish-before-TX can still produce a new stored start.
 * ACK is not arrival; possible motion remains interlocked until checked stop.
 * Call from the service task. No retry, automatic stop or result recycling. */
MotorControlRS::Status submitPositionInterrupt(uint32_t originalOperationId,
    const MotorControlRS::ESS_RS::PositionCommand&, uint32_t targetBits, bool relative,
    uint32_t& operationId);
/** Copy pending/terminal programmatic MOVE evidence and relation without traffic
 * or consumption. Missing/released/wrong-kind/console-owned IDs preserve both
 * outputs. Explicit release is blocked while the related peer remains active. */
bool copyMoveResult(uint32_t operationId, MotorControlRS::ESS_RS::MoveContext&, MoveRelation&);
/** One non-changing typed read on a checked address, through the admission
 * path of the console `read identity|config|state`, `velocity-read` and
 * `home-read` commands, which call this function. STATE is one FC03 0x0006/7.
 * VELOCITY_PARAMETERS and HOMING_PARAMETERS need the selected address (else
 * INVALID). Call from the service task. Rejection preserves operationId; the
 * status detail is the Probe::Action: BUSY (discovery, commissioning, a group
 * sequence or a profile candidate), RECOVERY_REQUIRED, AXIS_CONFLICT (a Lichuan
 * owner holds the address), RESULTS_FULL or QUEUE_FULL. A completed read updates
 * the same application caches as a console read. Copy with copyReadResult; the
 * result stays until releaseOperation. A read reports the words at that time
 * only: it does not qualify motion, stage parameters or set an origin. */
MotorControlRS::Status submitRead(uint8_t address, MotorControlRS::ESS_RS::ReadKind, uint32_t& operationId);
/** Serial velocity run on the selected axis, through the admission path of the
 * console `velocity` command, which calls this function. The request's
 * configurationGeneration must equal the current axis generation
 * (positionConfiguration). Use VERIFIED_CONFIGURED or ACCELERATION with
 * rampTimeVerified. The positive durationUs must fit the active limits.
 * Runs outside the legacy limits require whole milliseconds.
 * Needs installVelocityQualification, a
 * checked configuration read of the selected axis, fresh I/O with no active
 * stop, release or limit input, and a known soft-limit state; copySettingsRefusal
 * names an input cause. The run must fit the active velocity limits
 * (velocityLimits), else INVALID. BUSY while other bus work is active or within
 * the configured enable wait. The run writes the speed, starts, observes and
 * sends request.stop when the duration ends. Rejection preserves operationId;
 * the status detail is the Probe::Action. Call from the service task. Copy with
 * copyVelocityResult and release with releaseOperation once it ends. SUCCEEDED is
 * the drive's report of the run and its stop, not a measured shaft speed. No
 * retry or replay; local cancellation is not a stop. */
MotorControlRS::Status submitVelocity(uint8_t address, const MotorControlRS::VelocityRequest&, uint32_t& operationId);
struct VelocityResult {
    MotorControlRS::ESS_RS::VelocityContext velocity;
    bool pending = false, interruptedByStop = false;
};
/** Copy pending or terminal evidence of a submitVelocity run. Console runs and
 * missing, released or wrong-kind IDs preserve output. No traffic; a copy does
 * not release the result. */
bool copyVelocityResult(uint32_t operationId, VelocityResult& output);
/** Submit one non-changing velocity-parameter read for the selected axis through
 * the normal owner. Call from the service task; rejection preserves operationId.
 * No console is needed. Result storage remains reserved until explicit release;
 * reading does not stage parameters or establish motion qualification. */
MotorControlRS::Status submitVelocityParameterRead(uint32_t& operationId);
/** Submit one seven-word non-changing homing-parameter read for the selected
 * axis. Same service-task, rejection, retention and release contract as velocity
 * reads. Raw parameters do not qualify homing, offset decoding or an origin. */
MotorControlRS::Status submitHomingParameterRead(uint32_t& operationId);
/** Copy pending, failed or completed typed-read state, including owned evidence.
 * Historical target/configuration generations remain those admitted. Missing,
 * released or wrong-kind IDs preserve output. No traffic or result consumption. */
bool copyReadResult(uint32_t operationId, MotorControlRS::ESS_RS::ReadContext& output);
/** Send one documented FC03 exception example (function manual p11) once to a
 * unicast address and keep what the drive answers. The console `read exception
 * 3|5|6` command calls this function. Non-changing; same admission and result
 * ownership as submitRead: rejection preserves operationId and the status detail
 * is the Probe::Action (INVALID for address 0 or above 247 or an unknown example,
 * before any traffic). The result stays until releaseOperation. A classified
 * exception completes as DEVICE_REJECTED and a classified normal reply as
 * SUCCESS; any other reply interlocks the bus until recover. No model refresh,
 * retry or write. One run is evidence for that drive and firmware only. */
MotorControlRS::Status submitExceptionRead(uint8_t address, MotorControlRS::ESS_RS::ExceptionRead,
                                           uint32_t& operationId);
struct ExceptionReadResult {
    uint8_t address = 0;
    MotorControlRS::ESS_RS::ExceptionRead request = MotorControlRS::ESS_RS::ExceptionRead::EMPTY_ADDRESS;
    bool pending = false;
    Rtu::Completion completion; ///< Owner outcome, transport timing and raw reply; valid once not pending.
    /** Checked reply; outcome NONE unless the transport closed a FRAME that
     * parseExceptionRead classified. */
    MotorControlRS::ESS_RS::ExceptionReadReply reply;
    MotorControlRS::ESS_RS::FrameError frameError = MotorControlRS::ESS_RS::FrameError::NONE;
};
/** Copy pending or terminal evidence of an exception example, console or
 * programmatic. Missing, released or wrong-kind IDs preserve output. No traffic;
 * a copy does not release the result. */
bool copyExceptionReadResult(uint32_t operationId, ExceptionReadResult& output);
/** Explicit selected-axis native start-speed setting (0..3000). Requires checked
 * configuration, stopped state, feedback and an input policy before any traffic:
 * the passive one (every input function 0, or <= 3 on an UNCONNECTED terminal,
 * none active) or four current CONFIGURE input records with no assigned
 * limit/stop/control input active. A refusal the input facts decide returns
 * QUALIFICATION_REQUIRED with the reason as msg (copySettingsRefusal) and sends
 * not even the prior read; the same check before the FC06 ends the result with
 * UPDATE_NOT_ADMITTED and the reason. One reserved result owns prior FC03, FC06 and separate readback
 * under one immutable deadline. No motion, save, retry or rollback. Call from
 * the service task; rejection preserves ID. Possible writes expire readiness,
 * not the fixed host origin. Readback proves stored state, not physical RPM or
 * activation. Retained results require releaseOperation, including failures.
 */
MotorControlRS::Status submitPositionStartSpeed(uint32_t native, uint32_t& operationId);
/** Install caller qualification from the service task while idle, against a
 * fresh matching full position-profile read. Rejection preserves the previous
 * witness; no bus traffic or motion occurs. A possible start-speed write or a
 * contradictory observation revokes it. Fresh reads alone never recreate it.
 * Required after a possible start-speed change before ordinary moves resume.
 * The requirement lives in RAM: a controller restart forgets it and uses the
 * stored word under the startup policy. The console route is
 * `motion-profile start-speed relation RAW_WORD MIN_RPM`.
 */
MotorControlRS::Status installPositionStartSpeedRelation(const PositionStartSpeedRelation&);
/** Explicit selected-axis homing auxiliary choice (0..11 enumeration). Uses the
 * same stopped/input/trigger admission (passive or CONFIGURE records, named
 * refusals), immutable prior/update/readback session
 * and retained result contract as the start-speed setter. A possible write
 * expires dependent home qualification/prepared work and current references;
 * fixed host origins/scales and desired values remain. Reading back 7 does not
 * qualify its active policy, zero offset, any method or a mechanical origin.
 * No home, parameter staging, I/O reassignment, save, retry or rollback follows.
 */
MotorControlRS::Status submitHomingAuxiliary(MotorControlRS::ESS_RS::HomingAuxiliary choice, uint32_t& operationId);
/** Copy the current/terminal settings context directly into caller storage.
 * kind=READ identifies an unfinished/failed prior read; UPDATE retains its prior
 * in prerequisites.previous. UPDATE_NOT_ADMITTED retains a checked prior read
 * when changed prerequisites/deadline prevent the update. No write follows it.
 * Missing/released/wrong-kind IDs preserve output.
 * No large temporary copy, traffic or result consumption. */
bool copySettingsResult(uint32_t operationId, MotorControlRS::ESS_RS::DriverContext& output);
/** Install exact externally supplied fixture/method/native-word qualification
 * against current checked CONFIG, MOTION, IO and HOMING_PARAMETERS reads.
 * Call from the service task while idle. Moving methods accept stored auxiliary
 * 0..11. Method 35 accepts 7 with zero or 6 with offsetQualified. Supply
 * zeroOffsetQualified for submitHome even with offsetQualified. A stored or
 * requested nonzero offset needs offsetQualified. Any nonzero request or
 * auxiliary other than 7 needs order 0. Staging overwrites method, rates and
 * ramp. Reads never supply mechanical, index or reference qualification.
 * Replacement during an active home rejects without changing its snapshot. */
MotorControlRS::Status installHomeQualification(const MotorControlRS::ESS_RS::HomePrerequisites&);
/** Passive future-slot inspection. Absent returns false and preserves outputs.
 * valid includes current binding, independent ages and checked live readback.
 * Own staging consumes this slot; copyHomeResult retains the admitted snapshot. */
bool inspectHomeQualification(MotorControlRS::ESS_RS::HomePrerequisites& output, bool& valid);
/** Clear future qualification and revoke every active home, including after
 * single-use consumption. Unsent work is cancelled; transmitted work settles
 * with its evidence intact. No physical stop or automatic replay occurs. */
MotorControlRS::Status revokeHomeQualification();
/** Install supplied velocity facts against a checked velocity-parameter read, from
 * the service task while idle. Rejection preserves the previous witness; no traffic
 * or motion occurs. Fresh stationary state is still checked at each submission, and
 * each run must fit the active velocity limits (velocityLimits): the legacy
 * +-60 rpm, 1..1000 ms envelope unless a cell or the promoted table admits it. */
MotorControlRS::Status installVelocityQualification(const MotorControlRS::ESS_RS::VelocityPrerequisites&);
/// Clear future velocity admission. An admitted run keeps its snapshot and its stop.
MotorControlRS::Status revokeVelocityQualification();
/** State that zero-only clear semantics are qualified for the current exact
 * target, binding and configuration generation. Call from the service task while
 * idle. No traffic occurs; each clear still needs fresh stopped, enabled,
 * alarm-free state. Recovery, rebind and configuration changes expire the fact. */
MotorControlRS::Status installPositionClearQualification();
/** Passive inspection. Absent preserves both outputs; valid checks the current
 * target/binding/configuration, without claiming current stopped state. */
bool inspectPositionClearQualification(PositionClearQualification& output, bool& valid);
/// Revoke future and unsent clears. Transmitted actions settle with copied evidence.
MotorControlRS::Status revokePositionClearQualification();
/** Ordinary selected-axis home route. Zero generation selects current config;
 * nonzero is checked. Rejection preserves operationId. Results are retained
 * until releaseOperation; the console uses the same admission/owner path.
 * Returns BUSY without traffic during the configured enable wait.
 * Application policy requires checked subdivision and both native rate words
 * times subdivision / 60 <= 50,000 increments/s. This is a nominal host ceiling,
 * not physical rate qualification or a vendor limit; values are never clamped. */
MotorControlRS::Status submitHome(const MotorControlRS::ESS_RS::HomeRequest&, uint32_t& operationId);
/// Copy pending/terminal programmatic home evidence. Wrong/missing IDs preserve output.
bool copyHomeResult(uint32_t operationId, MotorControlRS::ESS_RS::HomeContext& output);
/// Release any terminal ordinary, group or input-start operation after service has retained its result; no motor stop.
bool releaseOperation(uint32_t operationId);

/** Input-start session (wired bench 08, docs/ess_input_start.md): the console
 * `arm`, `trigger`, `disarm` and inspect routes, which call this function.
 * ARM stages the selected axis or the declared group for an input-started
 * position (native steps; absolute-by adds the fresh feedback position),
 * PT segment, velocity or PV run; TRIGGER pulses one owned bench output for
 * widthMs (INPUT_START_MIN_WIDTH_MS..INPUT_START_MAX_WIDTH_MS) after the
 * line-isolation reads; DISARM ends the session; INSPECT refreshes the view.
 * One session at a time. reply holds the session operation ID on success, or
 * the refusal reason and deciding address; rejection detail is the
 * Probe::Action and the session is unchanged. A non-null output receives a
 * copy of the current view, also on refusal (about 1.5 KB: keep it in caller
 * storage, not a small task stack). Call from the service task.
 * releaseOperation releases a done session. An attributed result is drive
 * feedback after a controller GPIO write: it is not an electrical timing
 * measurement and does not prove the input wiring by itself. */
MotorControlRS::Status inputStartSession(const Probe::InputStartCommand& command, Probe::InputStartReply& reply,
                                         Probe::InputStartView* output = nullptr);

/* Host selection, host configuration and local cancellation: the console
 * `useaddr`, `axis`/`prepare`, `cancel`, `host` and `motion-profile` routes call
 * these functions. Call from the serviceApplication task. Rejection detail is
 * the Probe::Action, except hostAxis, which returns the axis check's own status. */
/** Select the unicast drive address (1..247) that selected-axis functions
 * use. Idle only: BUSY while any bus work, monitor, session or group sequence
 * is active. A new address starts a new axis and binding generation with no
 * command scale, origin, qualification, stated facts or limits; the board
 * wiring table applies again. Sends nothing; proves nothing about the drive. */
MotorControlRS::Status selectAxis(uint8_t address);
/** Host axis configuration of the selected axis (AxisConsole.h): QUERY copies
 * it, CONFIGURE sets one scale, unit or limit field, ORIGIN fixes the host
 * origin at the given native position from fresh checked feedback, and PREPARE
 * converts a position request without sending it. Refused while a bus session
 * or a simple move owns the axis. Read output only after success. Host data
 * only: no drive setting is written or read. */
MotorControlRS::Status hostAxis(const Probe::AxisCommand& command, Probe::AxisView& output);
/** Cancel unsent work of one operation (0: the active discovery, else the
 * latest operation, as the console verb). A transaction already on the wire
 * settles first. Local cancellation is not a motor stop: use submitStop.
 * ALREADY_TERMINAL for settled work; UNSUPPORTED when a run may already move. */
MotorControlRS::Status cancelOperation(uint32_t operationId);
/** Host UART tuple (ProbeConsole.h HostRequest): null request copies the
 * current snapshot; a tuple or restore reconfigures the host adapter once
 * idle. Never a drive write: a drive's own setting changes only through
 * communicationSession. UNSUPPORTED for a tuple the adapter cannot time;
 * output holds the snapshot on success. A failed restore leaves motor traffic
 * blocked until a successful one. */
MotorControlRS::Status hostSerialSetting(const Probe::HostRequest* request, Probe::HostSnapshot& output);
/** Stored position-profile snapshot of the selected axis: SNAPSHOT reads
 * 0x0020/6, RESTORE writes the snapshot's 0x0021/5 words back and reads them
 * again, FORGET drops it locally, INSPECT copies the view. output holds the
 * current view, also on refusal. A restore acknowledgement is not proof of stored
 * values until its readback matches; nothing is resent. */
MotorControlRS::Status motionProfileSession(Probe::MotionProfileCommand command, Probe::MotionProfileView& output);

/** Drive group: the same application functions as the console
 * `group` routes. Call from the serviceApplication task; rejection preserves
 * operationId. A group is a host selection of up to Probe::GROUP_CAPACITY
 * unicast drives, never a drive change, and leaves the selected axis unchanged.
 * declareGroup is idle-only (1..Probe::GROUP_CAPACITY addresses, start order).
 * Each member needs a fresh checked identity (this
 * exact node, model 0x4EEA, firmware 0x0029), configuration and position-profile
 * read; an absent or unexpected responder rejects the whole declaration. These
 * reads send no write. useaddr, recovery, a host tuple change or a broadcast
 * expire every member's facts; declare the group again. Copy terminal evidence
 * with copyGroupResult and free it with releaseOperation. */
MotorControlRS::Status declareGroup(const uint8_t* addresses, std::size_t count, uint32_t& operationId);
/// Idle-only; forgets members, but preserves enable waits and retained results.
MotorControlRS::Status clearGroup();
/** Same declaration as the selected axis's `wiring`, for one member (X0..X3 =
 * 0..3, Y0..Y1 = 4..5). No drive assignment changes; cached state expires.
 * A change sets the member terminal's source to HOST; the board declaration
 * is never changed. An unchanged value keeps its source. */
MotorControlRS::Status declareGroupWiring(uint8_t address, uint8_t terminal, MotorControlRS::InputWiring state);
/** Selected-axis declaration, the console `wiring` route (X0..X3 = 0..3,
 * Y0..Y1 = 4..5). Idle-only; no bus traffic and no drive assignment change.
 * A change sets the source to HOST, expires I/O facts, prepared work, cached
 * state and the boot origin, and bumps the configuration generation. An
 * unchanged value keeps its source and expires nothing. The board declaration
 * is never changed. Rejection detail is the Probe::Action. Service task only. */
MotorControlRS::Status declareWiring(uint8_t terminal, MotorControlRS::InputWiring state);
/** Copy the selected axis's effective declaration, the source of each
 * terminal, its board declaration and the board table state. No bus traffic. */
bool copyWiring(Probe::WiringSnapshot& output);
/** Copy cached member facts, state and group operation IDs; no bus traffic.
 * Each member view carries its declaration sources and board declaration.
 * The view holds up to 15 members: keep output in static or PSRAM storage, not on
 * a small task stack. The same applies to copyGroupResult. */
bool inspectGroup(Probe::GroupView& output);
/** Supply one member's independent minimum rpm for a matching, fresh profile
 * while the owner is idle. No drive traffic. Failure preserves an existing
 * witness. The caller supplies the original qualification time. A replacement
 * declaration discards this install and retains any per-address revocation.
 * Selected-axis and group qualifications are separate. See inspectGroup for
 * the current declaration, generations, raw profile and qualification state. */
MotorControlRS::Status installGroupStartSpeedRelation(const Probe::GroupStartSpeedRelation& supplied);
/** One common relative displacement and speed. Every member uses its own facts
 * and the shared move preparation rules before any frame is
 * sent. STAGED (default): every member's five 0x0021 words are written and read
 * back first with no start; any staging failure sends no start to any member.
 * Then only the start words go out, back to back, each after the previous start
 * reply was checked, and each start relies on that member's checked staged words.
 * SEQUENTIAL: each member runs its ordinary move after the previous start resolved.
 * The failure policy is mandatory. After a failed or lost start no later start
 * is sent and nothing is resent; each member's outcome stays its own.
 * Stop policies require one free/reusable stop result per member and reserve
 * fallback stop/recovery IDs before writes. Existing undelivered results stay.
 * An explicit stop takes over its member's stop obligation; the group keeps its
 * recovery reserve until those stops settle. Results remain independently owned.
 * Any member's unexpired enable wait returns BUSY before staging or start. */
MotorControlRS::Status submitGroupMove(const Probe::GroupMoveRequest& request, uint32_t& operationId);
/** Copied per-member relative/absolute requests, using the same group executor.
 * Reject incomplete, duplicate, stale or unsupported intent before any write.
 * The setup, stop reservations and enable waits documented by submitGroupMove
 * also apply. Wrapped angles remain unsupported. Rejection preserves operationId. */
MotorControlRS::Status submitGroupMoves(const Probe::GroupMemberMoves& request, uint32_t& operationId);
/** Apply ordinary host axis configuration/origin rules to one member. No I/O.
 * Requires current stationary observations; origins require an installed reference.
 * QUERY copies only; failures preserve output. */
MotorControlRS::Status configureGroupAxis(uint8_t address, const Probe::AxisCommand& command, Probe::AxisView& output);
/// Install exact caller-qualified reference against current config/read IDs; no I/O.
MotorControlRS::Status installGroupReference(const Probe::GroupReference& reference);
/// Revoke future reference/origin use while idle; does not stop a motor.
MotorControlRS::Status revokeGroupReference(uint8_t address);
/** Bounded inert plan used by the console and upper firmware. Begin refuses an
 * existing plan; add rejects duplicates/non-members and captures current generation
 * if the supplied generation is zero. Only submit can send motor work. A rejected
 * submit preserves the plan; success consumes it. inspectGroup copies its state. */
MotorControlRS::Status beginGroupPlan(Probe::GroupStartMode start, Probe::GroupFailurePolicy onFailure);
/// Add one copied member intent to the inert plan; no motor traffic.
MotorControlRS::Status addGroupPlanMember(uint8_t address, const MotorControlRS::MoveRequest& request);
/// Forget only the inert plan. Does not cancel an admitted operation or stop a drive.
MotorControlRS::Status clearGroupPlan();
/// Submit a complete plan through submitGroupMoves admission; rejection preserves plan and output ID.
MotorControlRS::Status submitGroupPlan(uint32_t& operationId);
/// One urgent unicast stop per member, each with its own reservation and result.
MotorControlRS::Status submitGroupStop(MotorControlRS::StopBehavior behavior, uint32_t& operationId);
/// Refresh every member's cached state with one checked state read each.
MotorControlRS::Status submitGroupStateRead(uint32_t& operationId);
/// Copy pending or terminal group evidence without releasing it. Missing IDs preserve output.
bool copyGroupResult(uint32_t operationId, Probe::GroupResult& output);

/** Stage one finite move on the selected axis without starting it: the same
 * readiness and preparation as submitMove, then one FC10 write of the five 0x0021
 * words and one FC03 readback. No start word is sent and 0x0020 is not written.
 * A matching readback records the stored-word witness, so a following
 * submitMove(..., MoveSetup::USE_STORED) for the same request sends only the
 * start. Any later write, settings change, profile restore, broadcast, rebinding
 * or recovery ends the witness. A stop cancels staging; an in-flight reply
 * settles and its evidence remains, but cannot publish a stored-word witness.
 * An unexpired enable wait returns BUSY before the staging write.
 * One session: a new stage replaces a finished one. Rejection preserves ID. */
MotorControlRS::Status stagePositionMove(const MotorControlRS::PositionRequest& position, uint16_t speedRpm,
                                         uint32_t& operationId);
/// Copy the selected axis's pending or finished stage evidence; another ID preserves output.
bool copyPositionStage(uint32_t operationId, Probe::PositionStageView& output);
/** Stage untrusted raw profile values after fresh checked readiness and a saved
 * drive snapshot. Inputs follow submitPositionStartSpeed: the passive path or
 * four CONFIGURE records, with named refusals before any traffic.
 * Uses one three-second deadline and a fresh six-word prior
 * read. Wire-valid values may exceed motion policy; this operation never starts
 * motion. Output ID stays unchanged on refusal, including TARGET_RANGE.
 * A possible write revokes the address's start-speed relation, including for
 * groups. Matching readback does not publish a prepared-move witness.
 * Call from the service task; the retained slot requires explicit release. */
MotorControlRS::Status submitProfileCandidate(const Probe::ProfileCandidate&, uint32_t& operationId);
/// Copy pending or terminal candidate evidence. Missing IDs preserve output.
bool copyProfileCandidate(uint32_t operationId, Probe::ProfileCandidateResult& output);
/// Release a delivered terminal candidate only; no bus traffic or rollback.
bool releaseProfileCandidate(uint32_t operationId);

/** Issue an isolated active-target update, explicit inverse or read-only
 * settlement. No start is prepared. Only one result can be retained. */
MotorControlRS::Status submitTargetPair(const Probe::TargetPairRequest&, uint32_t& operationId);
/** Copy the retained evidence. Release the copied result before another request. */
bool copyTargetPair(uint32_t operationId, Probe::TargetPairResult& output);
/** Release a delivered result. The separately pinned original survives release. */
bool releaseTargetPair(uint32_t operationId);
}
