// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include "MotorControlRS/MoveOperation.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h"
#include "../../rtu/Frame.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 { namespace Detail {
// Refusal of a position, homing, settings, serial or save step.
inline Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}

// Registers used by the sequences (docs/reference/14_lichuan_tl57_rs485.md).
// 0x0004/7: status, alarm, DI, DO, signed position pair and signed speed.
constexpr uint16_t STATE_FIRST = 0x0004, STATE_WORDS = 7;
// 0x0030/9: JOG speed and ramps, then direct-position start speed, ramps, speed and target pair.
constexpr uint16_t MOTION_FIRST = 0x0030, MOTION_WORDS = 9;
constexpr uint16_t JOG_SPEED = 0x0030, JOG_ACCELERATION = 0x0031, JOG_DECELERATION = 0x0032, JOG_WORDS = 3;
constexpr uint16_t POSITION_FIRST = 0x0033;
static_assert(POSITION_FIRST == MOTION_FIRST + JOG_WORDS, "direct-position words follow the JOG words");
constexpr uint16_t CONTROL_WORD = 0x004E, AUXILIARY_COMMAND = 0x004F;

// Control word bits.
constexpr uint16_t CONTROL_START_POSITION = 0x0001, CONTROL_ABSOLUTE = 0x0002;
constexpr uint16_t CONTROL_INTERRUPT = 0x0004; // Interrupt instead of ignoring a busy position command.
constexpr uint16_t CONTROL_JOG = 0x0008, CONTROL_HOME = 0x0010, CONTROL_STOP = 0x0020, CONTROL_EMERGENCY_STOP = 0x0040;
// DI polarity word then the five DI function words (0x0010/6), and the homing words (0x0040/6).
constexpr uint16_t INPUT_FIRST = 0x0010, INPUT_WORDS = 6, HOME_FIRST = 0x0040, HOME_WORDS = 6;

// Auxiliary commands are whole words, not flags.
constexpr uint16_t AUXILIARY_CLEAR_ALARM = 0x0300, AUXILIARY_CLEAR_POSITION = 0x0400;
constexpr uint16_t AUXILIARY_ENABLE = 0x0500, AUXILIARY_RELEASE = 0x0600;

inline bool validTuple(const ActiveSerialTuple& tuple) noexcept {
    const bool framing = tuple.parity == SerialParity::NONE ?
        (tuple.stopBits == 1 || tuple.stopBits == 2) :
        ((tuple.parity == SerialParity::EVEN || tuple.parity == SerialParity::ODD) && tuple.stopBits == 1);
    return tuple.known && tuple.dataBits == 8 && framing &&
        (tuple.baud == 9600 || tuple.baud == 19200 || tuple.baud == 38400 || tuple.baud == 115200);
}
inline bool validBinding(const ReadBinding& binding) noexcept {
    const auto& t = binding.target;
    return t.id && t.address >= 1 && t.address <= 247 && t.generation &&
        binding.configurationGeneration && binding.referenceGeneration && Detail::validTuple(binding.activeSerial);
}

// A zero addend adds nothing. evidenceAgeDeadline treats a zero age as unbounded instead.
constexpr uint64_t saturatingAdd(uint64_t a, uint64_t b) noexcept {
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

// Checks after ProbeDetail::checkReadEvent. A complete transmission accepted the
// whole request, a confirmed reply was qualified and fully transmitted, and the
// reply bytes do not overlap the sequence context.
template<class Context>
bool invalidEnvelope(const ActionEvent& wire, std::size_t requestLength, const Context& context) noexcept {
    const ReadEvent& e = wire.transport;
    return (wire.txComplete && e.txAccepted != requestLength) ||
        (wire.responseConfirmed && (!e.qualified || !wire.txComplete)) ||
        (e.frame && Rtu::overlaps(e.frame, e.length, &context, sizeof(context)));
}

// raw holds the STATE_WORDS words read from STATE_FIRST.
Status decodeState(const uint16_t* raw, StateObservation&) noexcept;

// Bind a checked state reply to its operation and acquisition bounds, then decode it.
template<std::size_t N>
Status sampleState(StateObservation& state, const ReadBinding& binding, uint32_t operationId,
                   const ReadEvent& e, const uint16_t (&raw)[N]) noexcept {
    static_assert(N >= STATE_WORDS, "a state sample holds STATE_WORDS words");
    state.binding = binding; state.operationId = operationId;
    state.earliestUs = e.earliestUs; state.latestUs = e.latestUs;
    return decodeState(raw, state);
}
}}}
