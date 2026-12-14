/** @file Communication.h
 * @brief Explicit TL57 serial commissioning: software address 0x0020, frame
 * format 0x0021 and baud code 0x0028 (TL-USER pp. 9, 17).
 *
 * SW1..SW4 select address 1..15; all OFF selects the software address. SW5 OFF
 * fixes 115200 baud; SW5 ON selects the baud code. No switch selects the
 * format, and no serial read reports a switch. When a written word takes
 * effect, which route acknowledges the write and whether a restart or save is
 * needed are not documented (TL-D02, TL-D11). A change therefore writes the
 * stored word once at the active route and ends there. A separate bounded
 * transition records explicit checks at the before or requested route. Nothing
 * here saves, restarts, switches the host, scans, retries or replays a write.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

constexpr uint8_t SERIAL_MAX_CHECKS = 4;

/** Caller declarations for one change. The drive reports none of them. */
struct SerialChange {
    SerialSetting setting;
    bool addressSwitchesOff = false; ///< ADDRESS: SW1..SW4 are all OFF, so 0x0020 is the active address.
    bool baudSwitchOn = false;       ///< BAUD: SW5 is ON, so 0x0028 selects the baud.
    bool endpointVacant = false;     ///< ADDRESS: the requested address is vacant and reserved by the caller.
    bool routeBackQualified = false; ///< A manual route back exists if the drive stops answering (switches, restart).
};

/** Change one serial word. The context reads that word at the binding's route,
 * then sends at most one FC06 there. Requires the SettingsPrerequisites of an
 * edit (checked stationary state and a trigger inhibition for the SERIAL
 * candidate), routeBackQualified, addressSwitchesOff and endpointVacant for
 * ADDRESS, baudSwitchOn for BAUD, and a value other than the active route's.
 * After the prior read the stored word must equal the active route's value;
 * otherwise SERIAL_SOURCE stops it before the write. The context ends at the
 * write (ACKNOWLEDGED, a documented rejection or unknown execution). No
 * readback, save or restart follows. Outputs stay unchanged on failure.
 */
Status prepareSerialChange(SettingsContext&, const SerialChange&, const SettingsPrerequisites&,
                           uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read one serial word at the binding's route, without prerequisites. */
Status prepareSerialRead(SettingsContext&, const ReadBinding&, SerialField, uint32_t operationId,
                         uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** The stored word of a succeeded read: an address 0..254 or a code 0..3.
 * Other values fail. An edit publishes nothing: its word is known only from a
 * later read. */
Status getSerialSetting(const SettingsContext&, SerialSetting&) noexcept;

/** A route is an address and host tuple; generations are not part of it. */
struct SerialRoute {
    uint8_t address = 0;
    ActiveSerialTuple serial;
};
/** Checks made at one route. Only replies acquired after eligibleUs count. */
struct SerialRouteEvidence {
    SerialRoute route;
    uint8_t checks = 0;       ///< Checks prepared at this route.
    bool answered = false;    ///< A checked reply arrived here.
    uint16_t word = 0;        ///< The stored word of the last reply.
    uint32_t operationId = 0; ///< The check that read it.
    uint64_t earliestUs = 0, latestUs = 0;
};
enum class SerialActivation : uint8_t {
    UNOBSERVED,       ///< No checked reply yet; activation and execution stay unknown.
    STORED_UNCHANGED, ///< The before route answered with the before word.
    STORED_INACTIVE,  ///< The before route answered with the requested word: stored, not active there.
    ACTIVE,           ///< The requested route answered with the requested word.
    CONFLICT          ///< A route answered with a word that is neither value.
};
/** Fixed caller-owned state after one serial write that may have executed
 * (acknowledged or unknown). Before each check the application settles the
 * bus, switches its host route and excludes other producers. Each check is one
 * FC03 of the changed word at the before or requested route: at most maxChecks
 * in total, none before eligibleUs and none after deadlineUs. A check is never
 * a write, retry or scan. Before and requested evidence stay separate. Restart
 * and save stay unresolved: no restart is performed or observed here.
 * state is ACTIVE while checks may follow, SUCCEEDED once the requested route
 * answered with the requested word, and FAILED when checks or time ran out.
 */
struct SerialTransition {
    SerialSetting requested;
    uint16_t before = 0;            ///< The stored word read before the write.
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    uint32_t operationId = 0;       ///< The change.
    uint64_t eligibleUs = 0, deadlineUs = 0;
    uint8_t maxChecks = 0, checks = 0;
    uint32_t pendingOperationId = 0; ///< The check in flight; 0 when none.
    bool pendingRequested = false;
    SerialRouteEvidence beforeRoute, requestedRoute;
    ActionState state = ActionState::EMPTY;
};

/** Start a transition from a settled change whose write was acknowledged or has
 * unknown execution. eligibleUs is the change's last service time plus the
 * caller's declared checkDelayUs. maxChecks is 1..SERIAL_MAX_CHECKS. */
Status beginSerialTransition(SerialTransition&, const SettingsContext& change, uint64_t checkDelayUs,
                             uint8_t maxChecks, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Prepare one check read at route, which must be the before or requested
 * route. Refused while another check is pending, before eligibleUs, after the
 * last check or with a deadline beyond the transition's. Consumes one check. */
Status prepareSerialCheck(SerialTransition&, SettingsContext& check, const ReadBinding& route,
                          uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Record the settled pending check. A reply counts only when its request was
 * sent at or after eligibleUs; a failed check records no word. */
Status recordSerialCheck(SerialTransition&, const SettingsContext& check, uint64_t nowUs) noexcept;
/** What the recorded checks show. ACTIVE takes precedence. */
SerialActivation serialActivation(const SerialTransition&) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
