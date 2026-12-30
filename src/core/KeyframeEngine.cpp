#include "core/KeyframeEngine.hpp"

#include "core/LocaleSafeText.hpp"
#include "core/OverrideTag.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace aegicut::core {

namespace {

inline constexpr std::string_view kKfMetaPrefix = "takari:kf:";

constexpr std::array<KeyframeProperty, 11> kAllScalarKeyframeProperties = {
    KeyframeProperty::ScaleUniform,
    KeyframeProperty::ScaleX,
    KeyframeProperty::ScaleY,
    KeyframeProperty::RotationZ,
    KeyframeProperty::RotationX,
    KeyframeProperty::RotationY,
    KeyframeProperty::Opacity,
    KeyframeProperty::FontSize,
    KeyframeProperty::Border,
    KeyframeProperty::Shadow,
    KeyframeProperty::Blur
};

std::string fmtNum(double v, int maxDec = 2) {
    return formatDoubleInvariant(v, maxDec);
}

bool propertyOwnsAssTag(KeyframeProperty prop, std::string_view tagName) noexcept {
    switch (prop) {
        case KeyframeProperty::ScaleUniform:
            return tagName == "fscx" || tagName == "fscy";
        case KeyframeProperty::ScaleX:
            return tagName == "fscx";
        case KeyframeProperty::ScaleY:
            return tagName == "fscy";
        case KeyframeProperty::RotationZ:
            return tagName == "frz" || tagName == "fr";
        case KeyframeProperty::RotationX:
            return tagName == "frx";
        case KeyframeProperty::RotationY:
            return tagName == "fry";
        case KeyframeProperty::Opacity:
            return tagName == "alpha";
        case KeyframeProperty::FontSize:
            return tagName == "fs";
        case KeyframeProperty::Border:
            return tagName == "bord";
        case KeyframeProperty::Shadow:
            return tagName == "shad";
        case KeyframeProperty::Blur:
            return tagName == "blur";
        case KeyframeProperty::PosX:
        case KeyframeProperty::PosY:
            return false;
    }
    return false;
}

bool anyPropertyOwnsAssTag(const std::vector<KeyframeProperty>& props, std::string_view tagName) noexcept {
    for (const auto p : props) {
        if (propertyOwnsAssTag(p, tagName)) {
            return true;
        }
    }
    return false;
}

// Selectively removes only \t(...) transforms (or individual inner tags within combined \t(...))
// owned by `managedProps`. Unrelated user/Lua \t(...) tags (e.g. \1c, \3c, \clip) survive untouched.
bool stripManagedTransformTags(AssRichText& rt, const std::vector<KeyframeProperty>& managedProps) {
    if (managedProps.empty()) {
        return false;
    }
    return rt.transformLeadingTags("t", [&](std::string_view rawVal) -> std::optional<std::string> {
        if (rawVal.size() < 4 || rawVal.front() != '(' || rawVal.back() != ')') {
            return std::string(rawVal);
        }
        const std::string_view inner(rawVal.data() + 1, rawVal.size() - 2);
        const size_t firstBackslash = inner.find('\\');
        if (firstBackslash == std::string_view::npos) {
            return std::string(rawVal);
        }
        const std::string_view prefix = inner.substr(0, firstBackslash);
        const std::string_view tagBody = inner.substr(firstBackslash);
        const auto innerRt = AssRichText::parse("{" + std::string(tagBody) + "}");
        if (innerRt.segments().empty() || !innerRt.segments().front().isOverrideBlock) {
            return std::string(rawVal);
        }

        const auto& innerTags = innerRt.segments().front().tags;
        bool anyMatched = false;
        bool anyRemainingNonComment = false;
        std::string keptBody;
        for (const auto& t : innerTags) {
            if (!t.isComment && anyPropertyOwnsAssTag(managedProps, t.name)) {
                anyMatched = true;
                continue;
            }
            if (!t.isComment) {
                anyRemainingNonComment = true;
            }
            keptBody += t.serialize();
        }

        if (!anyMatched) {
            return std::string(rawVal); // Unrelated \t(...) — preserve byte-for-byte
        }
        if (!anyRemainingNonComment) {
            return std::nullopt; // Entire \t(...) was owned by managed keyframe properties
        }
        return "(" + std::string(prefix) + keptBody + ")";
    });
}

bool isLinearPositionEasing(const KeyframePoint& pt) noexcept {
    if (pt.easing == KeyframeEasing::Linear) {
        return true;
    }
    if (pt.easing == KeyframeEasing::CustomAccel && std::abs(pt.accel - 1.0) <= 0.01) {
        return true;
    }
    return false;
}

bool trackHasNonLinearPositionSegment(const KeyframeTrack* tr) noexcept {
    if (!tr || tr->points.size() < 2) {
        return false;
    }
    for (size_t i = 0; i + 1 < tr->points.size(); ++i) {
        if (!isLinearPositionEasing(tr->points[i])) {
            return true;
        }
    }
    return false;
}

std::vector<int64_t> collectPositionBreakpoints(
    const KeyframeTrack* posX,
    const KeyframeTrack* posY
) {
    std::vector<int64_t> times;
    if (posX) {
        for (const auto& pt : posX->points) times.push_back(std::max<int64_t>(0, pt.timeMs));
    }
    if (posY) {
        for (const auto& pt : posY->points) times.push_back(std::max<int64_t>(0, pt.timeMs));
    }
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return times;
}

bool isSegmentNonLinearOnAxis(const KeyframeTrack* tr, int64_t segStart, int64_t segEnd) noexcept {
    if (!tr || tr->points.size() < 2 || segEnd <= segStart) {
        return false;
    }
    for (size_t i = 0; i + 1 < tr->points.size(); ++i) {
        const auto& a = tr->points[i];
        const auto& b = tr->points[i + 1];
        if (segStart >= a.timeMs && segEnd <= b.timeMs) {
            if (a.easing == KeyframeEasing::Hold) {
                return false; // Hold is constant over [segStart, segEnd)
            }
            return !isLinearPositionEasing(a);
        }
    }
    return false;
}

bool isSegmentHoldOnAxis(const KeyframeTrack* tr, int64_t segStart, int64_t segEnd) noexcept {
    if (!tr || tr->points.size() < 2 || segEnd <= segStart) {
        return false;
    }
    for (size_t i = 0; i + 1 < tr->points.size(); ++i) {
        const auto& a = tr->points[i];
        const auto& b = tr->points[i + 1];
        if (segStart >= a.timeMs && segEnd <= b.timeMs) {
            return a.easing == KeyframeEasing::Hold;
        }
    }
    return false;
}

std::string formatAlphaHexFromOpacityPct(double opacityPct) {
    const double clamped = std::clamp(opacityPct, 0.0, 100.0);
    const int alpha = std::clamp(static_cast<int>(std::lround((1.0 - clamped / 100.0) * 255.0)), 0, 255);
    char buf[16];
    const int len = std::snprintf(buf, sizeof(buf), "&H%02X&", static_cast<unsigned int>(alpha));
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

std::string formatTagPayload(KeyframeProperty prop, double value) {
    switch (prop) {
        case KeyframeProperty::ScaleUniform:
            return "\\fscx" + fmtNum(std::clamp(value, 1.0, 1000.0), 1) +
                   "\\fscy" + fmtNum(std::clamp(value, 1.0, 1000.0), 1);
        case KeyframeProperty::ScaleX:
            return "\\fscx" + fmtNum(std::clamp(value, 1.0, 1000.0), 1);
        case KeyframeProperty::ScaleY:
            return "\\fscy" + fmtNum(std::clamp(value, 1.0, 1000.0), 1);
        case KeyframeProperty::RotationZ:
            return "\\frz" + fmtNum(value, 1);
        case KeyframeProperty::RotationX:
            return "\\frx" + fmtNum(value, 1);
        case KeyframeProperty::RotationY:
            return "\\fry" + fmtNum(value, 1);
        case KeyframeProperty::Opacity:
            return "\\alpha" + formatAlphaHexFromOpacityPct(value);
        case KeyframeProperty::FontSize:
            return "\\fs" + fmtNum(std::clamp(value, 1.0, 600.0), 1);
        case KeyframeProperty::Border:
            return "\\bord" + fmtNum(std::max(0.0, value), 2);
        case KeyframeProperty::Shadow:
            return "\\shad" + fmtNum(std::max(0.0, value), 2);
        case KeyframeProperty::Blur:
            return "\\blur" + fmtNum(std::max(0.0, value), 2);
        case KeyframeProperty::PosX:
        case KeyframeProperty::PosY:
            return {};
    }
    return {};
}

void applyInitialStaticValue(AssRichText& rt, KeyframeProperty prop, double value) {
    switch (prop) {
        case KeyframeProperty::ScaleUniform:
            rt.setScaleX(std::clamp(value, 1.0, 1000.0));
            rt.setScaleY(std::clamp(value, 1.0, 1000.0));
            break;
        case KeyframeProperty::ScaleX:
            rt.setScaleX(std::clamp(value, 1.0, 1000.0));
            break;
        case KeyframeProperty::ScaleY:
            rt.setScaleY(std::clamp(value, 1.0, 1000.0));
            break;
        case KeyframeProperty::RotationZ:
            rt.setRotationZ(value);
            break;
        case KeyframeProperty::RotationX:
            rt.setRotationX(value);
            break;
        case KeyframeProperty::RotationY:
            rt.setRotationY(value);
            break;
        case KeyframeProperty::Opacity: {
            const double clamped = std::clamp(value, 0.0, 100.0);
            const uint8_t alpha = static_cast<uint8_t>(std::clamp(
                static_cast<int>(std::lround((1.0 - clamped / 100.0) * 255.0)), 0, 255
            ));
            rt.setOverallAlpha(alpha);
            break;
        }
        case KeyframeProperty::FontSize:
            rt.setFontSize(std::clamp(value, 1.0, 600.0));
            break;
        case KeyframeProperty::Border:
            rt.setBorder(std::max(0.0, value));
            break;
        case KeyframeProperty::Shadow:
            rt.setShadow(std::max(0.0, value));
            break;
        case KeyframeProperty::Blur:
            rt.setBlur(std::max(0.0, value));
            break;
        case KeyframeProperty::PosX:
        case KeyframeProperty::PosY:
            break;
    }
}

std::string serializeTracksMetadata(const std::vector<KeyframeTrack>& tracks) {
    // Format: propId=t1:v1:ease1:acc1,t2:v2:ease2:acc2;propId2=...
    std::string out;
    for (const auto& track : tracks) {
        if (track.points.empty()) continue;
        if (!out.empty()) out.push_back(';');
        out += keyframePropertyId(track.property);
        out.push_back('=');
        for (size_t i = 0; i < track.points.size(); ++i) {
            if (i > 0) out.push_back(',');
            const auto& pt = track.points[i];
            out += std::to_string(std::max<int64_t>(0, pt.timeMs));
            out.push_back(':');
            out += fmtNum(pt.value, 2);
            out.push_back(':');
            out += keyframeEasingId(pt.easing);
            out.push_back(':');
            out += fmtNum(std::clamp(pt.accel, 0.1, 10.0), 2);
        }
    }
    return out;
}

std::vector<KeyframeTrack> parseTracksMetadata(std::string_view meta) {
    std::vector<KeyframeTrack> tracks;
    size_t pos = 0;
    while (pos < meta.size()) {
        const size_t semi = meta.find(';', pos);
        const std::string_view entry = (semi == std::string_view::npos) ? meta.substr(pos) : meta.substr(pos, semi - pos);
        pos = (semi == std::string_view::npos) ? meta.size() : semi + 1;

        const size_t eq = entry.find('=');
        if (eq == std::string_view::npos) continue;
        const auto prop = keyframePropertyFromId(entry.substr(0, eq));
        if (!prop) continue;

        KeyframeTrack track;
        track.property = *prop;
        const std::string_view ptsStr = entry.substr(eq + 1);
        size_t pPos = 0;
        while (pPos < ptsStr.size()) {
            const size_t comma = ptsStr.find(',', pPos);
            const std::string_view ptTok = (comma == std::string_view::npos) ? ptsStr.substr(pPos) : ptsStr.substr(pPos, comma - pPos);
            pPos = (comma == std::string_view::npos) ? ptsStr.size() : comma + 1;

            const size_t c1 = ptTok.find(':');
            if (c1 == std::string_view::npos) continue;
            const size_t c2 = ptTok.find(':', c1 + 1);
            if (c2 == std::string_view::npos) continue;
            const size_t c3 = ptTok.find(':', c2 + 1);

            KeyframePoint pt;
            pt.timeMs = std::max<int64_t>(0, parseInt64Invariant(ptTok.substr(0, c1)).value_or(0));
            pt.value = parseDoubleInvariant(ptTok.substr(c1 + 1, c2 - c1 - 1)).value_or(0.0);
            if (!std::isfinite(pt.value)) pt.value = 0.0;
            const std::string_view easeStr = (c3 == std::string_view::npos) ? ptTok.substr(c2 + 1) : ptTok.substr(c2 + 1, c3 - c2 - 1);
            pt.easing = keyframeEasingFromId(easeStr).value_or(KeyframeEasing::Linear);
            if (c3 != std::string_view::npos) {
                const double acc = parseDoubleInvariant(ptTok.substr(c3 + 1)).value_or(1.0);
                pt.accel = std::isfinite(acc) ? std::clamp(acc, 0.1, 10.0) : 1.0;
            }
            track.points.push_back(pt);
        }

        if (!track.points.empty()) {
            normalizeKeyframeTrack(track);
            tracks.push_back(std::move(track));
        }
    }
    return tracks;
}

void appendTransitionSegment(
    AssRichText& rt,
    KeyframeProperty prop,
    const KeyframePoint& a,
    const KeyframePoint& b
) {
    const int64_t t1 = std::max<int64_t>(0, a.timeMs);
    const int64_t t2 = std::max<int64_t>(t1, b.timeMs);
    if (t2 <= t1) {
        return;
    }

    auto emitOne = [&](int64_t segStart, int64_t segEnd, double accelVal, double targetValue) {
        const std::string payload = formatTagPayload(prop, targetValue);
        if (payload.empty()) return;
        std::string arg = "(" + std::to_string(segStart) + "," + std::to_string(segEnd) + ",";
        if (std::abs(accelVal - 1.0) > 0.01) {
            arg += fmtNum(std::clamp(accelVal, 0.1, 10.0), 2) + ",";
        }
        arg += payload + ")";
        rt.appendTag("t", arg);
    };

    switch (a.easing) {
        case KeyframeEasing::Linear:
            emitOne(t1, t2, 1.0, b.value);
            break;
        case KeyframeEasing::EaseIn:
            emitOne(t1, t2, 2.2, b.value);
            break;
        case KeyframeEasing::EaseOut:
            emitOne(t1, t2, 0.45, b.value);
            break;
        case KeyframeEasing::CustomAccel:
            emitOne(t1, t2, std::clamp(a.accel, 0.1, 10.0), b.value);
            break;
        case KeyframeEasing::Hold:
            // Instant jump at t2
            emitOne(t2, t2, 1.0, b.value);
            break;
        case KeyframeEasing::EaseInOut: {
            const int64_t tMid = t1 + (t2 - t1) / 2;
            const double vMid = a.value + (b.value - a.value) * 0.5;
            if (tMid > t1 && tMid < t2) {
                emitOne(t1, tMid, 2.0, vMid);
                emitOne(tMid, t2, 0.5, b.value);
            } else {
                emitOne(t1, t2, 1.0, b.value);
            }
            break;
        }
        case KeyframeEasing::Overshoot: {
            // 5-segment piecewise \t approximation following exact overshoot curve
            constexpr int kSteps = 5;
            for (int s = 0; s < kSteps; ++s) {
                const double f0 = static_cast<double>(s) / static_cast<double>(kSteps);
                const double f1 = static_cast<double>(s + 1) / static_cast<double>(kSteps);
                const int64_t sStart = t1 + static_cast<int64_t>(std::llround(f0 * static_cast<double>(t2 - t1)));
                const int64_t sEnd = t1 + static_cast<int64_t>(std::llround(f1 * static_cast<double>(t2 - t1)));
                const double eased = evaluateEasing(KeyframeEasing::Overshoot, f1, a.accel);
                const double vTarget = a.value + (b.value - a.value) * eased;
                if (sEnd > sStart) {
                    emitOne(sStart, sEnd, 1.0, vTarget);
                }
            }
            break;
        }
    }
}

} // namespace

std::string_view keyframePropertyId(KeyframeProperty prop) noexcept {
    switch (prop) {
        case KeyframeProperty::ScaleUniform: return "scale";
        case KeyframeProperty::ScaleX:       return "fscx";
        case KeyframeProperty::ScaleY:       return "fscy";
        case KeyframeProperty::RotationZ:    return "frz";
        case KeyframeProperty::RotationX:    return "frx";
        case KeyframeProperty::RotationY:    return "fry";
        case KeyframeProperty::Opacity:      return "opacity";
        case KeyframeProperty::FontSize:     return "fs";
        case KeyframeProperty::Border:       return "bord";
        case KeyframeProperty::Shadow:       return "shad";
        case KeyframeProperty::Blur:         return "blur";
        case KeyframeProperty::PosX:         return "posx";
        case KeyframeProperty::PosY:         return "posy";
    }
    return "scale";
}

std::string_view keyframePropertyDisplayName(KeyframeProperty prop) noexcept {
    switch (prop) {
        case KeyframeProperty::ScaleUniform: return "Scale (Uniform)";
        case KeyframeProperty::ScaleX:       return "Scale X";
        case KeyframeProperty::ScaleY:       return "Scale Y";
        case KeyframeProperty::RotationZ:    return "Rotation Z";
        case KeyframeProperty::RotationX:    return "3D Tilt X";
        case KeyframeProperty::RotationY:    return "3D Tilt Y";
        case KeyframeProperty::Opacity:      return "Opacity (%)";
        case KeyframeProperty::FontSize:     return "Font Size";
        case KeyframeProperty::Border:       return "Border";
        case KeyframeProperty::Shadow:       return "Shadow";
        case KeyframeProperty::Blur:         return "Blur";
        case KeyframeProperty::PosX:         return "Position X";
        case KeyframeProperty::PosY:         return "Position Y";
    }
    return "Scale (Uniform)";
}

std::optional<KeyframeProperty> keyframePropertyFromId(std::string_view id) noexcept {
    if (id == "scale") return KeyframeProperty::ScaleUniform;
    if (id == "fscx") return KeyframeProperty::ScaleX;
    if (id == "fscy") return KeyframeProperty::ScaleY;
    if (id == "frz") return KeyframeProperty::RotationZ;
    if (id == "frx") return KeyframeProperty::RotationX;
    if (id == "fry") return KeyframeProperty::RotationY;
    if (id == "opacity") return KeyframeProperty::Opacity;
    if (id == "fs") return KeyframeProperty::FontSize;
    if (id == "bord") return KeyframeProperty::Border;
    if (id == "shad") return KeyframeProperty::Shadow;
    if (id == "blur") return KeyframeProperty::Blur;
    if (id == "posx") return KeyframeProperty::PosX;
    if (id == "posy") return KeyframeProperty::PosY;
    return std::nullopt;
}

std::string_view keyframeEasingId(KeyframeEasing easing) noexcept {
    switch (easing) {
        case KeyframeEasing::Linear:      return "lin";
        case KeyframeEasing::EaseIn:      return "in";
        case KeyframeEasing::EaseOut:     return "out";
        case KeyframeEasing::EaseInOut:   return "inout";
        case KeyframeEasing::Hold:        return "hold";
        case KeyframeEasing::Overshoot:   return "over";
        case KeyframeEasing::CustomAccel: return "acc";
    }
    return "lin";
}

std::string_view keyframeEasingDisplayName(KeyframeEasing easing) noexcept {
    switch (easing) {
        case KeyframeEasing::Linear:      return "Linear";
        case KeyframeEasing::EaseIn:      return "Ease In";
        case KeyframeEasing::EaseOut:     return "Ease Out";
        case KeyframeEasing::EaseInOut:   return "Ease In-Out";
        case KeyframeEasing::Hold:        return "Hold (Step)";
        case KeyframeEasing::Overshoot:   return "Overshoot (Back)";
        case KeyframeEasing::CustomAccel: return "Custom Accel";
    }
    return "Linear";
}

std::optional<KeyframeEasing> keyframeEasingFromId(std::string_view id) noexcept {
    if (id == "lin") return KeyframeEasing::Linear;
    if (id == "in") return KeyframeEasing::EaseIn;
    if (id == "out") return KeyframeEasing::EaseOut;
    if (id == "inout") return KeyframeEasing::EaseInOut;
    if (id == "hold") return KeyframeEasing::Hold;
    if (id == "over") return KeyframeEasing::Overshoot;
    if (id == "acc") return KeyframeEasing::CustomAccel;
    return std::nullopt;
}

double evaluateEasing(KeyframeEasing easing, double t, double customAccel) noexcept {
    const double u = std::clamp(t, 0.0, 1.0);
    if (u <= 0.0) return 0.0;
    if (u >= 1.0) return 1.0;

    switch (easing) {
        case KeyframeEasing::Linear:
            return u;
        case KeyframeEasing::EaseIn:
            return std::pow(u, 2.2);
        case KeyframeEasing::EaseOut:
            return std::pow(u, 0.45);
        case KeyframeEasing::EaseInOut:
            return (u < 0.5)
                       ? (2.0 * u * u)
                       : (1.0 - std::pow(-2.0 * u + 2.0, 2.0) * 0.5);
        case KeyframeEasing::Hold:
            return 0.0;
        case KeyframeEasing::Overshoot: {
            constexpr double c1 = 1.70158;
            constexpr double c3 = c1 + 1.0;
            const double x = u - 1.0;
            return 1.0 + c3 * x * x * x + c1 * x * x;
        }
        case KeyframeEasing::CustomAccel: {
            const double expVal = std::isfinite(customAccel) ? std::clamp(customAccel, 0.1, 10.0) : 1.0;
            return std::pow(u, expVal);
        }
    }
    return u;
}

void normalizeKeyframeTrack(KeyframeTrack& track) {
    for (auto& pt : track.points) {
        pt.timeMs = std::max<int64_t>(0, pt.timeMs);
        if (!std::isfinite(pt.value)) pt.value = 0.0;
        pt.accel = std::isfinite(pt.accel) ? std::clamp(pt.accel, 0.1, 10.0) : 1.0;
    }
    std::stable_sort(track.points.begin(), track.points.end(), [](const KeyframePoint& a, const KeyframePoint& b) {
        return a.timeMs < b.timeMs;
    });
    // Keep last edited point on identical timestamps
    std::vector<KeyframePoint> dedup;
    for (const auto& pt : track.points) {
        if (!dedup.empty() && dedup.back().timeMs == pt.timeMs) {
            dedup.back() = pt;
        } else {
            dedup.push_back(pt);
        }
    }
    track.points = std::move(dedup);
}

double evaluateKeyframeTrack(const KeyframeTrack& track, int64_t timeMs) noexcept {
    if (track.points.empty()) {
        return 0.0;
    }
    if (timeMs <= track.points.front().timeMs || track.points.size() == 1) {
        return track.points.front().value;
    }
    if (timeMs >= track.points.back().timeMs) {
        return track.points.back().value;
    }
    for (size_t i = 0; i + 1 < track.points.size(); ++i) {
        const auto& a = track.points[i];
        const auto& b = track.points[i + 1];
        if (timeMs >= a.timeMs && timeMs <= b.timeMs) {
            const double span = static_cast<double>(std::max<int64_t>(1, b.timeMs - a.timeMs));
            const double u = static_cast<double>(timeMs - a.timeMs) / span;
            const double eased = evaluateEasing(a.easing, u, a.accel);
            return a.value + (b.value - a.value) * eased;
        }
    }
    return track.points.back().value;
}

KeyframeCompileDiagnostics inspectKeyframeTrackAssCompatibility(
    const std::vector<KeyframeTrack>& rawTracks
) {
    KeyframeCompileDiagnostics diag;
    std::vector<KeyframeTrack> normalized;
    normalized.reserve(rawTracks.size());
    const KeyframeTrack* posX = nullptr;
    const KeyframeTrack* posY = nullptr;
    for (auto t : rawTracks) {
        normalizeKeyframeTrack(t);
        if (!t.points.empty()) {
            normalized.push_back(std::move(t));
        }
    }
    for (const auto& t : normalized) {
        if (t.property == KeyframeProperty::PosX) posX = &t;
        else if (t.property == KeyframeProperty::PosY) posY = &t;
    }

    const auto breakpoints = collectPositionBreakpoints(posX, posY);
    diag.positionSegmentCount = breakpoints.size() >= 2 ? (breakpoints.size() - 1) : 0;

    if (posX && posY && posX->points.size() >= 2 && posY->points.size() >= 2) {
        if (posX->points.size() != posY->points.size()) {
            diag.positionDesyncedAxes = true;
        } else {
            for (size_t i = 0; i < posX->points.size(); ++i) {
                if (posX->points[i].timeMs != posY->points[i].timeMs) {
                    diag.positionDesyncedAxes = true;
                    break;
                }
            }
        }
    }

    const bool nonLinearPos = trackHasNonLinearPositionSegment(posX) || trackHasNonLinearPositionSegment(posY);
    if (diag.positionSegmentCount > 1 || nonLinearPos || diag.positionDesyncedAxes) {
        diag.positionApproximated = true;
        if (diag.positionSegmentCount > 1) {
            diag.warningMessage =
                "Single-line ASS \\move supports only 2 linear endpoints; " +
                std::to_string(diag.positionSegmentCount) +
                " position segments are stored in metadata and require piecewise baking for exact libass playback.";
        } else if (nonLinearPos) {
            diag.warningMessage =
                "Single-line ASS \\move is strictly linear; eased Position curves require piecewise baking for exact libass playback.";
        } else {
            diag.warningMessage =
                "PosX and PosY use different keyframe timestamps; single-line ASS \\move spans their combined [min, max] interval.";
        }
    }
    return diag;
}

bool applyKeyframeTracksToEvent(
    AssEvent& event,
    const std::vector<KeyframeTrack>& rawTracks,
    int playResX,
    int playResY
) {
    auto rt = event.richText();

    // Determine which properties were previously managed by KeyframeEngine so we remove ONLY
    // keyframe-owned \t(...) transforms and never destroy unrelated user/Lua \t(...) tags.
    std::vector<KeyframeProperty> managedProps;
    bool hadManagedPos = false;
    if (const auto prevMeta = rt.findCommentMetadata(kKfMetaPrefix)) {
        const auto prevTracks = parseTracksMetadata(*prevMeta);
        for (const auto& pt : prevTracks) {
            if (pt.property == KeyframeProperty::PosX || pt.property == KeyframeProperty::PosY) {
                hadManagedPos = true;
            } else {
                managedProps.push_back(pt.property);
            }
        }
    }

    std::vector<KeyframeTrack> tracks;
    tracks.reserve(rawTracks.size());
    for (auto t : rawTracks) {
        normalizeKeyframeTrack(t);
        if (!t.points.empty()) {
            if (t.property != KeyframeProperty::PosX && t.property != KeyframeProperty::PosY) {
                managedProps.push_back(t.property);
            }
            tracks.push_back(std::move(t));
        }
    }

    stripManagedTransformTags(rt, managedProps);
    rt.removeCommentMetadata(kKfMetaPrefix);

    if (tracks.empty()) {
        if (hadManagedPos) {
            rt.clearMove();
        }
        const std::string next = rt.serialize();
        if (next == event.text) return false;
        event.text = next;
        return true;
    }

    // Handle PosX / PosY jointly via synchronized \move(x1,y1,x2,y2,t1,t2) or static \pos(x,y)
    const KeyframeTrack* posXTrack = nullptr;
    const KeyframeTrack* posYTrack = nullptr;
    for (const auto& t : tracks) {
        if (t.property == KeyframeProperty::PosX) posXTrack = &t;
        else if (t.property == KeyframeProperty::PosY) posYTrack = &t;
    }

    if (posXTrack || posYTrack) {
        const auto existingPos = rt.pos();
        const auto existingMove = rt.move();
        const double defX = existingPos ? existingPos->first
                                        : (existingMove ? existingMove->x1 : static_cast<double>(playResX) * 0.5);
        const double defY = existingPos ? existingPos->second
                                        : (existingMove ? existingMove->y1 : static_cast<double>(playResY) * 0.85);

        const bool xAnimated = posXTrack && posXTrack->points.size() >= 2;
        const bool yAnimated = posYTrack && posYTrack->points.size() >= 2;

        if (xAnimated || yAnimated) {
            int64_t t1 = 0;
            int64_t t2 = 0;
            if (xAnimated && yAnimated) {
                t1 = std::min(posXTrack->points.front().timeMs, posYTrack->points.front().timeMs);
                t2 = std::max(posXTrack->points.back().timeMs, posYTrack->points.back().timeMs);
            } else if (xAnimated) {
                t1 = posXTrack->points.front().timeMs;
                t2 = posXTrack->points.back().timeMs;
            } else {
                t1 = posYTrack->points.front().timeMs;
                t2 = posYTrack->points.back().timeMs;
            }

            const double x1 = posXTrack ? evaluateKeyframeTrack(*posXTrack, t1) : defX;
            const double y1 = posYTrack ? evaluateKeyframeTrack(*posYTrack, t1) : defY;
            const double x2 = posXTrack ? evaluateKeyframeTrack(*posXTrack, t2) : defX;
            const double y2 = posYTrack ? evaluateKeyframeTrack(*posYTrack, t2) : defY;

            if (t2 > t1) {
                AssMove mv;
                mv.x1 = x1;
                mv.y1 = y1;
                mv.x2 = x2;
                mv.y2 = y2;
                mv.t1 = static_cast<int>(std::max<int64_t>(0, t1));
                mv.t2 = static_cast<int>(std::max<int64_t>(t1, t2));
                rt.setMove(mv);
            } else {
                rt.setPos(x1, y1);
            }
        } else {
            const double x1 = posXTrack ? posXTrack->points.front().value : defX;
            const double y1 = posYTrack ? posYTrack->points.front().value : defY;
            rt.setPos(x1, y1);
        }
    } else if (hadManagedPos) {
        rt.clearMove();
    }

    // Compile scalar animatable tracks into initial tag + \t(...) segments
    for (const auto& track : tracks) {
        if (track.property == KeyframeProperty::PosX || track.property == KeyframeProperty::PosY) {
            continue;
        }
        applyInitialStaticValue(rt, track.property, track.points.front().value);
        for (size_t i = 0; i + 1 < track.points.size(); ++i) {
            appendTransitionSegment(rt, track.property, track.points[i], track.points[i + 1]);
        }
    }

    // Persist compact lossless metadata comment so exact curves/easings round-trip across save/reload
    const std::string meta = serializeTracksMetadata(tracks);
    if (!meta.empty()) {
        rt.setCommentMetadata(kKfMetaPrefix, meta);
    }

    const std::string next = rt.serialize();
    if (next == event.text) {
        return false;
    }
    event.text = next;
    return true;
}

std::vector<AssEvent> bakePiecewisePositionEvents(
    const AssEvent& sourceEvent,
    const std::vector<KeyframeTrack>& rawTracks,
    int playResX,
    int playResY
) {
    std::vector<KeyframeTrack> tracks;
    tracks.reserve(rawTracks.size());
    for (auto t : rawTracks) {
        normalizeKeyframeTrack(t);
        if (!t.points.empty()) {
            tracks.push_back(std::move(t));
        }
    }

    const KeyframeTrack* posXTrack = nullptr;
    const KeyframeTrack* posYTrack = nullptr;
    for (const auto& t : tracks) {
        if (t.property == KeyframeProperty::PosX) posXTrack = &t;
        else if (t.property == KeyframeProperty::PosY) posYTrack = &t;
    }

    const int64_t evStartMs = sourceEvent.start.milliseconds();
    const int64_t evEndMs = sourceEvent.end.milliseconds();
    const int64_t evDurMs = evEndMs - evStartMs;

    const auto diag = inspectKeyframeTrackAssCompatibility(tracks);
    if (evDurMs <= 0 || (!posXTrack && !posYTrack) || !diag.positionApproximated) {
        AssEvent single = sourceEvent;
        (void)applyKeyframeTracksToEvent(single, tracks, playResX, playResY);
        return {std::move(single)};
    }

    const auto rtOrig = sourceEvent.richText();
    const auto existingPos = rtOrig.pos();
    const auto existingMove = rtOrig.move();
    const double defX = existingPos ? existingPos->first
                                    : (existingMove ? existingMove->x1 : static_cast<double>(playResX) * 0.5);
    const double defY = existingPos ? existingPos->second
                                    : (existingMove ? existingMove->y1 : static_cast<double>(playResY) * 0.85);

    // Build sorted relative timestamps spanning [0, evDurMs], subdividing non-linear position spans
    std::vector<int64_t> basePts = collectPositionBreakpoints(posXTrack, posYTrack);
    basePts.push_back(0);
    basePts.push_back(evDurMs);
    for (auto& t : basePts) {
        t = std::clamp<int64_t>(t, 0, evDurMs);
    }
    std::sort(basePts.begin(), basePts.end());
    basePts.erase(std::unique(basePts.begin(), basePts.end()), basePts.end());

    std::vector<int64_t> cuts;
    cuts.push_back(basePts.front());
    constexpr int kNonLinearSubdivisions = 6;
    for (size_t i = 0; i + 1 < basePts.size(); ++i) {
        const int64_t a = basePts[i];
        const int64_t b = basePts[i + 1];
        if (b <= a) continue;
        const bool needSubdiv =
            (isSegmentNonLinearOnAxis(posXTrack, a, b) || isSegmentNonLinearOnAxis(posYTrack, a, b)) &&
            (b - a >= 40);
        if (needSubdiv) {
            for (int s = 1; s < kNonLinearSubdivisions; ++s) {
                const int64_t mid = a + ((b - a) * s) / kNonLinearSubdivisions;
                if (mid > cuts.back() && mid < b) {
                    cuts.push_back(mid);
                }
            }
        }
        if (b > cuts.back()) {
            cuts.push_back(b);
        }
    }

    if (cuts.size() < 2) {
        AssEvent single = sourceEvent;
        (void)applyKeyframeTracksToEvent(single, tracks, playResX, playResY);
        return {std::move(single)};
    }

    std::vector<AssEvent> baked;
    baked.reserve(cuts.size() - 1);

    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        const int64_t relA = cuts[i];
        const int64_t relB = cuts[i + 1];
        if (relB <= relA) continue;
        const int64_t segDur = relB - relA;

        AssEvent segEv = sourceEvent;
        segEv.start = AssTime(evStartMs + relA);
        segEv.end = AssTime(evStartMs + relB);
        segEv.dirty = true;

        const bool holdX = isSegmentHoldOnAxis(posXTrack, relA, relB);
        const bool holdY = isSegmentHoldOnAxis(posYTrack, relA, relB);
        const double x1 = posXTrack ? evaluateKeyframeTrack(*posXTrack, relA) : defX;
        const double y1 = posYTrack ? evaluateKeyframeTrack(*posYTrack, relA) : defY;
        const double x2 = posXTrack ? (holdX ? x1 : evaluateKeyframeTrack(*posXTrack, relB)) : defX;
        const double y2 = posYTrack ? (holdY ? y1 : evaluateKeyframeTrack(*posYTrack, relB)) : defY;

        std::vector<KeyframeTrack> segTracks;
        if (std::abs(x2 - x1) > 1e-4 || std::abs(y2 - y1) > 1e-4) {
            KeyframeTrack tx;
            tx.property = KeyframeProperty::PosX;
            tx.points = {
                KeyframePoint{0, x1, KeyframeEasing::Linear, 1.0},
                KeyframePoint{segDur, x2, KeyframeEasing::Linear, 1.0}
            };
            KeyframeTrack ty;
            ty.property = KeyframeProperty::PosY;
            ty.points = {
                KeyframePoint{0, y1, KeyframeEasing::Linear, 1.0},
                KeyframePoint{segDur, y2, KeyframeEasing::Linear, 1.0}
            };
            segTracks.push_back(std::move(tx));
            segTracks.push_back(std::move(ty));
        } else {
            KeyframeTrack tx;
            tx.property = KeyframeProperty::PosX;
            tx.points = {KeyframePoint{0, x1, KeyframeEasing::Linear, 1.0}};
            KeyframeTrack ty;
            ty.property = KeyframeProperty::PosY;
            ty.points = {KeyframePoint{0, y1, KeyframeEasing::Linear, 1.0}};
            segTracks.push_back(std::move(tx));
            segTracks.push_back(std::move(ty));
        }

        // Slice scalar tracks cleanly into [relA, relB] -> [0, segDur]
        for (const auto& tr : tracks) {
            if (tr.property == KeyframeProperty::PosX || tr.property == KeyframeProperty::PosY) {
                continue;
            }
            KeyframeTrack sliced;
            sliced.property = tr.property;
            sliced.points.push_back(KeyframePoint{
                0, evaluateKeyframeTrack(tr, relA), KeyframeEasing::Linear, 1.0
            });
            for (const auto& pt : tr.points) {
                if (pt.timeMs > relA && pt.timeMs < relB) {
                    KeyframePoint shifted = pt;
                    shifted.timeMs = pt.timeMs - relA;
                    sliced.points.push_back(shifted);
                }
            }
            sliced.points.push_back(KeyframePoint{
                segDur, evaluateKeyframeTrack(tr, relB), KeyframeEasing::Linear, 1.0
            });
            normalizeKeyframeTrack(sliced);
            segTracks.push_back(std::move(sliced));
        }

        (void)applyKeyframeTracksToEvent(segEv, segTracks, playResX, playResY);
        baked.push_back(std::move(segEv));
    }

    return baked;
}

std::vector<KeyframeTrack> extractKeyframeTracksFromEvent(const AssEvent& event) {
    const auto rt = event.richText();
    if (const auto meta = rt.findCommentMetadata(kKfMetaPrefix)) {
        auto parsed = parseTracksMetadata(*meta);
        if (!parsed.empty()) {
            return parsed;
        }
    }

    // Fallback: import raw ASS \move(...) and \t(t1,t2,[accel,]...) tags written by hand or Aegisub
    std::vector<KeyframeTrack> imported;
    if (const auto mv = rt.move()) {
        const int64_t t1 = mv->t1.value_or(0);
        const int64_t t2 = mv->t2.value_or(static_cast<int>(std::max<int64_t>(100, event.durationMs())));
        KeyframeTrack tx;
        tx.property = KeyframeProperty::PosX;
        tx.points = {
            KeyframePoint{t1, mv->x1, KeyframeEasing::Linear, 1.0},
            KeyframePoint{t2, mv->x2, KeyframeEasing::Linear, 1.0}
        };
        KeyframeTrack ty;
        ty.property = KeyframeProperty::PosY;
        ty.points = {
            KeyframePoint{t1, mv->y1, KeyframeEasing::Linear, 1.0},
            KeyframePoint{t2, mv->y2, KeyframeEasing::Linear, 1.0}
        };
        imported.push_back(std::move(tx));
        imported.push_back(std::move(ty));
    }

    const auto tValues = rt.findAllTagValues("t");
    for (const auto& rawVal : tValues) {
        if (rawVal.size() < 4 || rawVal.front() != '(' || rawVal.back() != ')') {
            continue;
        }
        const std::string_view inner(rawVal.data() + 1, rawVal.size() - 2);
        const size_t firstBackslash = inner.find('\\');
        if (firstBackslash == std::string_view::npos) continue;

        // Parse optional t1, t2, accel prefix before first '\'
        int64_t t1 = 0;
        int64_t t2 = std::max<int64_t>(100, event.durationMs());
        double accel = 1.0;
        std::vector<double> nums;
        {
            const std::string_view prefix = inner.substr(0, firstBackslash);
            size_t p = 0;
            while (p < prefix.size()) {
                const size_t c = prefix.find(',', p);
                const std::string_view tok = (c == std::string_view::npos) ? prefix.substr(p) : prefix.substr(p, c - p);
                p = (c == std::string_view::npos) ? prefix.size() : c + 1;
                if (tok.empty()) continue;
                if (const auto parsed = parseDoubleInvariant(tok)) {
                    nums.push_back(*parsed);
                }
            }
        }
        if (nums.size() == 1) {
            accel = std::clamp(nums[0], 0.1, 10.0);
        } else if (nums.size() == 2) {
            t1 = std::max<int64_t>(0, static_cast<int64_t>(std::llround(nums[0])));
            t2 = std::max<int64_t>(t1, static_cast<int64_t>(std::llround(nums[1])));
        } else if (nums.size() >= 3) {
            t1 = std::max<int64_t>(0, static_cast<int64_t>(std::llround(nums[0])));
            t2 = std::max<int64_t>(t1, static_cast<int64_t>(std::llround(nums[1])));
            accel = std::clamp(nums[2], 0.1, 10.0);
        }

        const KeyframeEasing easing = (std::abs(accel - 1.0) <= 0.02)
                                          ? KeyframeEasing::Linear
                                          : KeyframeEasing::CustomAccel;

        const auto innerRt = AssRichText::parse("{" + std::string(inner.substr(firstBackslash)) + "}");
        auto addImportedProp = [&](KeyframeProperty prop, double initialVal, double targetVal) {
            for (auto& existing : imported) {
                if (existing.property == prop) {
                    if (!existing.points.empty()) {
                        existing.points.back().easing = easing;
                        existing.points.back().accel = accel;
                    }
                    existing.points.push_back(KeyframePoint{t2, targetVal, KeyframeEasing::Linear, 1.0});
                    normalizeKeyframeTrack(existing);
                    return;
                }
            }
            KeyframeTrack tr;
            tr.property = prop;
            tr.points = {
                KeyframePoint{t1, initialVal, easing, accel},
                KeyframePoint{t2, targetVal, KeyframeEasing::Linear, 1.0}
            };
            normalizeKeyframeTrack(tr);
            imported.push_back(std::move(tr));
        };

        if (const auto sx = innerRt.scaleX()) {
            const auto sy = innerRt.scaleY();
            if (sy && std::abs(*sx - *sy) < 0.05) {
                addImportedProp(KeyframeProperty::ScaleUniform, rt.scaleX().value_or(100.0), *sx);
            } else {
                addImportedProp(KeyframeProperty::ScaleX, rt.scaleX().value_or(100.0), *sx);
            }
        }
        if (const auto sy = innerRt.scaleY()) {
            const auto sx = innerRt.scaleX();
            if (!sx || std::abs(*sx - *sy) >= 0.05) {
                addImportedProp(KeyframeProperty::ScaleY, rt.scaleY().value_or(100.0), *sy);
            }
        }
        if (const auto rz = innerRt.rotationZ()) {
            addImportedProp(KeyframeProperty::RotationZ, rt.rotationZ().value_or(0.0), *rz);
        }
        if (const auto rx = innerRt.rotationX()) {
            addImportedProp(KeyframeProperty::RotationX, rt.rotationX().value_or(0.0), *rx);
        }
        if (const auto ry = innerRt.rotationY()) {
            addImportedProp(KeyframeProperty::RotationY, rt.rotationY().value_or(0.0), *ry);
        }
        if (const auto bl = innerRt.blur()) {
            addImportedProp(KeyframeProperty::Blur, rt.blur().value_or(0.0), *bl);
        }
        if (const auto bd = innerRt.border()) {
            addImportedProp(KeyframeProperty::Border, rt.border().value_or(2.0), *bd);
        }
        if (const auto sh = innerRt.shadow()) {
            addImportedProp(KeyframeProperty::Shadow, rt.shadow().value_or(2.0), *sh);
        }
        if (const auto fs = innerRt.fontSize()) {
            addImportedProp(KeyframeProperty::FontSize, rt.fontSize().value_or(48.0), *fs);
        }
        if (const auto al = innerRt.overallAlpha()) {
            const double initOp = (1.0 - static_cast<double>(rt.overallAlpha().value_or(0)) / 255.0) * 100.0;
            const double tgtOp = (1.0 - static_cast<double>(*al) / 255.0) * 100.0;
            addImportedProp(KeyframeProperty::Opacity, initOp, tgtOp);
        }
    }

    return imported;
}

bool clearKeyframesFromEvent(AssEvent& event) {
    auto rt = event.richText();
    std::vector<KeyframeProperty> ownedProps;
    bool hadManagedPos = false;

    if (const auto meta = rt.findCommentMetadata(kKfMetaPrefix)) {
        const auto parsed = parseTracksMetadata(*meta);
        for (const auto& tr : parsed) {
            if (tr.property == KeyframeProperty::PosX || tr.property == KeyframeProperty::PosY) {
                hadManagedPos = true;
            } else {
                ownedProps.push_back(tr.property);
            }
        }
    } else {
        ownedProps.assign(kAllScalarKeyframeProperties.begin(), kAllScalarKeyframeProperties.end());
    }

    const bool r1 = stripManagedTransformTags(rt, ownedProps);
    const bool r2 = rt.removeCommentMetadata(kKfMetaPrefix);
    bool r3 = false;
    if (hadManagedPos && rt.move().has_value()) {
        rt.clearMove();
        r3 = true;
    }
    if (!r1 && !r2 && !r3) {
        return false;
    }
    event.text = rt.serialize();
    return true;
}

bool clearPropertyKeyframeTrack(
    AssEvent& event,
    KeyframeProperty property,
    int playResX,
    int playResY
) {
    auto tracks = extractKeyframeTracksFromEvent(event);
    const size_t before = tracks.size();
    std::erase_if(tracks, [property](const KeyframeTrack& tr) {
        return tr.property == property;
    });
    if (tracks.size() == before) {
        // Still strip any raw unmanaged \t(...) belonging strictly to `property` if present
        auto rt = event.richText();
        bool changed = false;
        if (property == KeyframeProperty::PosX || property == KeyframeProperty::PosY) {
            if (rt.move().has_value()) {
                rt.clearMove();
                changed = true;
            }
        } else {
            changed = stripManagedTransformTags(rt, {property});
        }
        if (!changed) {
            return false;
        }
        event.text = rt.serialize();
        return true;
    }
    return applyKeyframeTracksToEvent(event, tracks, playResX, playResY);
}

} // namespace aegicut::core
