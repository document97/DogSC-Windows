#pragma once
#include <QString>
#include <optional>
namespace dogsc {
struct FragmentedMp4RepairResult {
    double duration = 0;          // seconds covered by the kept fragments
    qint64 removedTrailingBytes = 0;
    int fragments = 0;
};
// An interrupted fragmented MP4 ends in a partial fragment and still carries
// the zero duration written at start. Keep every complete moof+mdat pair, cut
// the rest and write the real duration into mvhd (and mehd when present), so
// Media Foundation can open it. Returns nothing for files that are not
// fragmented MP4 or keep no complete fragment; such files are left untouched.
std::optional<FragmentedMp4RepairResult> repairInterruptedFragmentedMp4(const QString &path);
} // namespace dogsc
