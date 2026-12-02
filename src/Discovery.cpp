// SPDX-License-Identifier: MIT
#include "MotorControlRS/Discovery.h"
#include "MotorControlRS/profiles/ess_rs/Discovery.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"

namespace MotorControlRS {
namespace {
struct Entry {
    Manufacturer manufacturer;
    DriveProfile profile;
    const char* manufacturerId;
    const char* manufacturerName;
    const char* profileId;
    const char* profileName;
    bool qualifiedReleaseSubset;
    DiscoveryCapabilities (*capabilities)();
};
constexpr Entry entries[] = {
    {Manufacturer::STEPPERONLINE, DriveProfile::ESS_RS, "stepperonline", "STEPPERONLINE", "ess_rs", "ESS-RS",
     true, ESS_RS::probeCapabilities},
    {Manufacturer::LICHUAN, DriveProfile::LICHUAN_LC57BK, "lichuan", "Lichuan", "lichuan_lc57bk_rs485",
     "LC57BK-R/RC RS485", false, Lichuan_LC57BK_RS485::probeCapabilities},
    {Manufacturer::LICHUAN, DriveProfile::LICHUAN_TL57, "lichuan", "Lichuan", "lichuan_tl57_rs485",
     "TL57-R RS485", false, Lichuan_TL57_RS485::probeCapabilities}
};
}
std::size_t discoveryProfileCount() noexcept { return sizeof(entries) / sizeof(entries[0]); }
Status getDiscoveryProfile(std::size_t index, DiscoveryProfile& output) noexcept {
    if (index >= discoveryProfileCount())
        return Status(Err::UNSUPPORTED, 0, "profile is not in the reviewed inventory");
    const Entry& entry = entries[index];
    output.manufacturer = entry.manufacturer; output.profile = entry.profile;
    output.manufacturerId = entry.manufacturerId; output.manufacturerName = entry.manufacturerName;
    output.profileId = entry.profileId; output.profileName = entry.profileName;
    output.qualifiedReleaseSubset = entry.qualifiedReleaseSubset;
    return Ok();
}
Status getDiscoveryCapabilities(DriveProfile profile, DiscoveryCapabilities& output) noexcept {
    for (const Entry& entry : entries) {
        if (entry.profile == profile) { output = entry.capabilities(); return Ok(); }
    }
    return Status(Err::UNSUPPORTED, 0, "discovery profile is not implemented");
}
} // namespace MotorControlRS
