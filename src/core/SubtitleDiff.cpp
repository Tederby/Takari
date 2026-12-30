#include "core/SubtitleDiff.hpp"

#include <algorithm>
#include <sstream>

namespace aegicut::core {

namespace {

[[nodiscard]] bool eventsEqualExact(const AssEvent& a, const AssEvent& b) noexcept {
    return a.type == b.type &&
           a.layer == b.layer &&
           a.start == b.start &&
           a.end == b.end &&
           a.style == b.style &&
           a.actor == b.actor &&
           a.marginL == b.marginL &&
           a.marginR == b.marginR &&
           a.marginV == b.marginV &&
           a.effect == b.effect &&
           a.text == b.text;
}

[[nodiscard]] bool metadataDiffers(const AssEvent& a, const AssEvent& b) noexcept {
    return a.type != b.type ||
           a.layer != b.layer ||
           a.style != b.style ||
           a.actor != b.actor ||
           a.marginL != b.marginL ||
           a.marginR != b.marginR ||
           a.marginV != b.marginV ||
           a.effect != b.effect;
}

[[nodiscard]] std::string formatDeltaMs(int64_t deltaMs) {
    if (deltaMs > 0) {
        return "+" + std::to_string(deltaMs) + "ms";
    }
    return std::to_string(deltaMs) + "ms";
}

[[nodiscard]] DiffEntry makeModifiedEntry(size_t baseIdx, const AssEvent& b,
                                          size_t targetIdx, const AssEvent& t) {
    DiffEntry entry;
    entry.kind = DiffKind::Modified;
    entry.baseIndex = baseIdx;
    entry.targetIndex = targetIdx;
    entry.startDeltaMs = t.start.milliseconds() - b.start.milliseconds();
    entry.endDeltaMs = t.end.milliseconds() - b.end.milliseconds();
    entry.timingChanged = (entry.startDeltaMs != 0 || entry.endDeltaMs != 0);
    entry.textChanged = (b.text != t.text);
    entry.metadataChanged = metadataDiffers(b, t);
    entry.baseText = b.text;
    entry.targetText = t.text;

    std::vector<std::string> parts;
    if (entry.startDeltaMs != 0) {
        parts.push_back("start " + formatDeltaMs(entry.startDeltaMs));
    }
    if (entry.endDeltaMs != 0) {
        parts.push_back("end " + formatDeltaMs(entry.endDeltaMs));
    }
    if (entry.textChanged) {
        parts.push_back("text changed");
    }
    if (entry.metadataChanged) {
        parts.push_back("metadata changed");
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) entry.summary += ", ";
        entry.summary += parts[i];
    }
    if (entry.summary.empty()) {
        entry.summary = "modified";
    }
    return entry;
}

} // namespace

std::vector<DiffEntry> diffDocuments(
    const AssDocument& base,
    const AssDocument& target
) {
    const auto& a = base.events();
    const auto& b = target.events();
    const size_t n = a.size();
    const size_t m = b.size();

    std::vector<DiffEntry> raw;
    raw.reserve(std::max(n, m));

    // Use LCS DP on event text for normal script sizes; fall back to index-aligned diff for huge scripts.
    constexpr size_t kMaxDpCells = 4'000'000u;
    if (n * m <= kMaxDpCells && (n > 0 || m > 0)) {
        const size_t cols = m + 1;
        std::vector<uint32_t> dp((n + 1) * cols, 0);
        for (size_t i = n; i-- > 0;) {
            for (size_t j = m; j-- > 0;) {
                if (a[i].text == b[j].text) {
                    dp[i * cols + j] = dp[(i + 1) * cols + (j + 1)] + 1u;
                } else {
                    dp[i * cols + j] = std::max(dp[(i + 1) * cols + j], dp[i * cols + (j + 1)]);
                }
            }
        }

        size_t i = 0;
        size_t j = 0;
        while (i < n || j < m) {
            if (i < n && j < m && a[i].text == b[j].text) {
                if (eventsEqualExact(a[i], b[j])) {
                    DiffEntry e;
                    e.kind = DiffKind::Unchanged;
                    e.baseIndex = i;
                    e.targetIndex = j;
                    e.baseText = a[i].text;
                    e.targetText = b[j].text;
                    e.summary = "unchanged";
                    raw.push_back(std::move(e));
                } else {
                    raw.push_back(makeModifiedEntry(i, a[i], j, b[j]));
                }
                ++i;
                ++j;
            } else if (i < n && (j == m || dp[(i + 1) * cols + j] >= dp[i * cols + (j + 1)])) {
                DiffEntry e;
                e.kind = DiffKind::Removed;
                e.baseIndex = i;
                e.baseText = a[i].text;
                e.summary = "removed";
                raw.push_back(std::move(e));
                ++i;
            } else {
                DiffEntry e;
                e.kind = DiffKind::Added;
                e.targetIndex = j;
                e.targetText = b[j].text;
                e.summary = "added";
                raw.push_back(std::move(e));
                ++j;
            }
        }
    } else {
        const size_t minLen = std::min(n, m);
        for (size_t i = 0; i < minLen; ++i) {
            if (eventsEqualExact(a[i], b[i])) {
                DiffEntry e;
                e.kind = DiffKind::Unchanged;
                e.baseIndex = i;
                e.targetIndex = i;
                e.baseText = a[i].text;
                e.targetText = b[i].text;
                e.summary = "unchanged";
                raw.push_back(std::move(e));
            } else {
                raw.push_back(makeModifiedEntry(i, a[i], i, b[i]));
            }
        }
        for (size_t i = minLen; i < n; ++i) {
            DiffEntry e;
            e.kind = DiffKind::Removed;
            e.baseIndex = i;
            e.baseText = a[i].text;
            e.summary = "removed";
            raw.push_back(std::move(e));
        }
        for (size_t j = minLen; j < m; ++j) {
            DiffEntry e;
            e.kind = DiffKind::Added;
            e.targetIndex = j;
            e.targetText = b[j].text;
            e.summary = "added";
            raw.push_back(std::move(e));
        }
        return raw;
    }

    // Coalesce adjacent Removed + Added hunks pairwise into Modified entries.
    std::vector<DiffEntry> result;
    result.reserve(raw.size());
    size_t idx = 0;
    while (idx < raw.size()) {
        if (raw[idx].kind == DiffKind::Removed) {
            const size_t remStart = idx;
            while (idx < raw.size() && raw[idx].kind == DiffKind::Removed) {
                ++idx;
            }
            const size_t remEnd = idx;
            const size_t addStart = idx;
            while (idx < raw.size() && raw[idx].kind == DiffKind::Added) {
                ++idx;
            }
            const size_t addEnd = idx;

            const size_t remCount = remEnd - remStart;
            const size_t addCount = addEnd - addStart;
            const size_t paired = std::min(remCount, addCount);
            for (size_t k = 0; k < paired; ++k) {
                const size_t bi = raw[remStart + k].baseIndex.value();
                const size_t ti = raw[addStart + k].targetIndex.value();
                result.push_back(makeModifiedEntry(bi, a[bi], ti, b[ti]));
            }
            for (size_t k = paired; k < remCount; ++k) {
                result.push_back(std::move(raw[remStart + k]));
            }
            for (size_t k = paired; k < addCount; ++k) {
                result.push_back(std::move(raw[addStart + k]));
            }
        } else {
            result.push_back(std::move(raw[idx]));
            ++idx;
        }
    }

    return result;
}

DiffSummary summarizeDiff(const std::vector<DiffEntry>& entries) noexcept {
    DiffSummary s;
    for (const auto& e : entries) {
        switch (e.kind) {
            case DiffKind::Unchanged: ++s.unchangedCount; break;
            case DiffKind::Added:     ++s.addedCount;     break;
            case DiffKind::Removed:   ++s.removedCount;   break;
            case DiffKind::Modified:  ++s.modifiedCount;  break;
        }
    }
    return s;
}

} // namespace aegicut::core
