#pragma once
#include <QString>
#include <optional>
namespace dogsc {
struct FragmentedMp4RepairResult {
    double duration = 0;          // seconds covered by the kept fragments
    qint64 removedTrailingBytes = 0;
    int fragments = 0;
};
enum class FragmentedMp4RepairStatus {
    NotNeeded,
    Repaired,
    Failed,
};
struct FragmentedMp4RepairOutcome {
    FragmentedMp4RepairStatus status = FragmentedMp4RepairStatus::NotNeeded;
    std::optional<FragmentedMp4RepairResult> result;
    QString error;
};
// An interrupted fragmented MP4 ends in a partial fragment and still carries
// the zero duration written at start. Keep every complete moof+mdat pair, cut
// the rest and write the real duration into mvhd (and mehd when present), so
// Media Foundation can open it.
FragmentedMp4RepairOutcome repairInterruptedFragmentedMp4WithStatus(const QString &path);
// Backward-compatible wrapper: returns the repair result when repaired, or
// std::nullopt when no repair was needed or repair failed (leaving the file untouched).
std::optional<FragmentedMp4RepairResult> repairInterruptedFragmentedMp4(const QString &path);
} // namespace dogsc
