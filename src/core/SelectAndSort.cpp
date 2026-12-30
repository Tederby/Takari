#include "core/SelectAndSort.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>

namespace aegicut::core {

namespace {

int compareInt64(int64_t a, int64_t b) noexcept {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

int compareInt(int a, int b) noexcept {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

int compareString(const std::string& a, const std::string& b) noexcept {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}

int compareByCriterion(const AssEvent& a, const AssEvent& b, SortKey key) noexcept {
    switch (key) {
        case SortKey::Start:
            return compareInt64(a.start.milliseconds(), b.start.milliseconds());
        case SortKey::End:
            return compareInt64(a.end.milliseconds(), b.end.milliseconds());
        case SortKey::Duration:
            return compareInt64(
                a.end.milliseconds() - a.start.milliseconds(),
                b.end.milliseconds() - b.start.milliseconds()
            );
        case SortKey::Layer:
            return compareInt(a.layer, b.layer);
        case SortKey::Style:
            return compareString(a.style, b.style);
        case SortKey::Actor:
            return compareString(a.actor, b.actor);
        case SortKey::Effect:
            return compareString(a.effect, b.effect);
        case SortKey::Text:
            return compareString(a.text, b.text);
        case SortKey::MarginL:
            return compareInt(a.marginL, b.marginL);
        case SortKey::MarginR:
            return compareInt(a.marginR, b.marginR);
        case SortKey::MarginV:
            return compareInt(a.marginV, b.marginV);
    }
    return 0;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string extractField(const AssEvent& ev, SelectionMatchField field) {
    switch (field) {
        case SelectionMatchField::Text:
            return ev.text;
        case SelectionMatchField::Style:
            return ev.style;
        case SelectionMatchField::Actor:
            return ev.actor;
        case SelectionMatchField::Effect:
            return ev.effect;
        case SelectionMatchField::Layer:
            return std::to_string(ev.layer);
    }
    return {};
}

bool lineTypeMatches(const AssEvent& ev, SelectionLineTypeFilter filter) noexcept {
    switch (filter) {
        case SelectionLineTypeFilter::Any:
            return true;
        case SelectionLineTypeFilter::DialogueOnly:
            return ev.type == AssEventType::Dialogue;
        case SelectionLineTypeFilter::CommentOnly:
            return ev.type == AssEventType::Comment;
    }
    return true;
}

} // namespace

void sortEvents(AssDocument& doc, const std::vector<SortCriterion>& criteria) {
    const size_t n = doc.eventCount();
    if (n <= 1 || criteria.empty()) {
        return;
    }

    std::vector<AssEvent> items = doc.events();
    std::stable_sort(items.begin(), items.end(), [&](const AssEvent& a, const AssEvent& b) {
        for (const auto& c : criteria) {
            const int cmp = compareByCriterion(a, b, c.key);
            if (cmp != 0) {
                return c.ascending ? (cmp < 0) : (cmp > 0);
            }
        }
        return false;
    });

    for (size_t i = 0; i < n; ++i) {
        doc.setEvent(i, std::move(items[i]));
    }
}

std::vector<size_t> applySelectionQuery(
    const AssDocument& doc,
    const std::vector<size_t>& currentSelection,
    const SelectionQuery& query
) {
    const size_t n = doc.eventCount();
    std::set<size_t> currentSet;
    for (size_t r : currentSelection) {
        if (r < n) {
            currentSet.insert(r);
        }
    }

    bool regexValid = true;
    std::regex re;
    if (query.mode == SelectionMatchMode::Regex) {
        auto flags = std::regex_constants::ECMAScript;
        if (!query.caseSensitive) {
            flags |= std::regex_constants::icase;
        }
        try {
            re = std::regex(query.pattern, flags);
        } catch (const std::regex_error&) {
            regexValid = false;
        }
    }

    const std::string needleLower = query.caseSensitive ? query.pattern : toLowerAscii(query.pattern);

    std::set<size_t> matches;
    for (size_t i = 0; i < n; ++i) {
        const auto& ev = doc.eventAt(i);
        if (!lineTypeMatches(ev, query.lineType)) {
            continue;
        }

        const std::string fieldValue = extractField(ev, query.field);
        bool hit = false;
        if (query.mode == SelectionMatchMode::Regex) {
            hit = regexValid && std::regex_search(fieldValue, re);
        } else if (query.mode == SelectionMatchMode::Exact) {
            if (query.caseSensitive) {
                hit = (fieldValue == query.pattern);
            } else {
                hit = (toLowerAscii(fieldValue) == needleLower);
            }
        } else {
            if (query.caseSensitive) {
                hit = (fieldValue.find(query.pattern) != std::string::npos);
            } else {
                hit = (toLowerAscii(fieldValue).find(needleLower) != std::string::npos);
            }
        }

        if (query.invertMatch) {
            hit = !hit;
        }
        if (hit) {
            matches.insert(i);
        }
    }

    std::set<size_t> result;
    switch (query.setOp) {
        case SelectionSetOp::Set:
            result = std::move(matches);
            break;
        case SelectionSetOp::Add:
            result = std::move(currentSet);
            result.insert(matches.begin(), matches.end());
            break;
        case SelectionSetOp::Subtract:
            for (size_t r : currentSet) {
                if (matches.find(r) == matches.end()) {
                    result.insert(r);
                }
            }
            break;
        case SelectionSetOp::Intersect:
            for (size_t r : currentSet) {
                if (matches.find(r) != matches.end()) {
                    result.insert(r);
                }
            }
            break;
    }

    return std::vector<size_t>(result.begin(), result.end());
}

} // namespace aegicut::core
