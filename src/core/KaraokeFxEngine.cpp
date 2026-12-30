#include "core/KaraokeFxEngine.hpp"

#include "core/KaraokeEngine.hpp"
#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cmath>

namespace aegicut::core {

namespace {

std::string fmtNum(double v, int maxDec = 1) {
    return formatDoubleInvariant(v, maxDec);
}

double estimateSyllableAdvancePx(std::string_view text, double fontSize) {
    // Practical UTF-8 advance estimator for PlayRes-space syllable layout (Latin/Kana/Kanji aware)
    double advance = 0.0;
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        if (b < 0x80) {
            if (b == ' ') advance += fontSize * 0.30;
            else if (b == 'i' || b == 'l' || b == 'I' || b == '\'' || b == '.' || b == ',') advance += fontSize * 0.28;
            else if (b == 'm' || b == 'w' || b == 'M' || b == 'W') advance += fontSize * 0.72;
            else if (b >= 'A' && b <= 'Z') advance += fontSize * 0.60;
            else advance += fontSize * 0.50;
            ++i;
        } else {
            // Multi-byte UTF-8 (CJK / Kana) ~ full em width
            size_t len = 1;
            if ((b & 0xE0) == 0xC0) len = 2;
            else if ((b & 0xF0) == 0xE0) len = 3;
            else if ((b & 0xF8) == 0xF0) len = 4;
            advance += fontSize * 0.96;
            i += len;
        }
    }
    return std::max(advance, fontSize * 0.22);
}

std::pair<int, int> resolvePlayRes(const AssDocument& doc) {
    int rx = 1920;
    int ry = 1080;
    if (const auto sx = doc.scriptInfo("PlayResX")) {
        const int v = parseIntInvariant(*sx).value_or(0);
        if (v > 0) rx = v;
    }
    if (const auto sy = doc.scriptInfo("PlayResY")) {
        const int v = parseIntInvariant(*sy).value_or(0);
        if (v > 0) ry = v;
    }
    return {rx, ry};
}

double resolveAnchorY(KaraokePositionSlot slot, int resY) noexcept {
    switch (slot) {
        case KaraokePositionSlot::TopOp:        return static_cast<double>(resY) * 0.085;
        case KaraokePositionSlot::CenterHero:   return static_cast<double>(resY) * 0.50;
        case KaraokePositionSlot::BottomDefault:
        default:                                return static_cast<double>(resY) * 0.90;
    }
}

int resolveAlignment(KaraokePositionSlot slot) noexcept {
    switch (slot) {
        case KaraokePositionSlot::TopOp:        return 8;
        case KaraokePositionSlot::CenterHero:   return 5;
        case KaraokePositionSlot::BottomDefault:
        default:                                return 2;
    }
}

} // namespace

bool eventHasKaraokeTags(std::string_view rawAssText) noexcept {
    const auto syls = parseKaraokeSyllables(rawAssText);
    if (syls.empty()) {
        return false;
    }
    for (const auto& s : syls) {
        if (s.durationCs > 0) {
            return true;
        }
    }
    return rawAssText.find("\\k") != std::string_view::npos ||
           rawAssText.find("\\K") != std::string_view::npos;
}

size_t revertKaraokeFx(AssDocument& doc) {
    size_t restored = 0;
    for (size_t i = doc.eventCount(); i-- > 0;) {
        const auto& ev = doc.eventAt(i);
        if (ev.effect == kTakariFxEffectTag) {
            doc.removeEvent(i);
            ++restored;
        }
    }
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const auto& ev = doc.eventAt(i);
        if (ev.type == AssEventType::Comment && ev.effect == kTakariKaraSourceEffectTag && eventHasKaraokeTags(ev.text)) {
            AssEvent restoredEv = ev;
            restoredEv.type = AssEventType::Dialogue;
            doc.setEvent(i, std::move(restoredEv));
            ++restored;
        }
    }
    return restored;
}

KaraokeFxResult generateKaraokeFx(
    AssDocument& doc,
    const std::vector<size_t>& sourceRows,
    const KaraokeFxConfig& config,
    const TextMetricsCallback& textMetrics
) {
    KaraokeFxResult res;
    const auto [resX, resY] = resolvePlayRes(doc);

    // 1. Identify target karaoke source rows BEFORE deleting any existing FX lines
    //    so caller-provided row indices stay 100% valid and unrelated lines keep their FX.
    std::vector<AssEvent> sourceSnapshots;
    std::vector<size_t> resolvedTargets;
    if (!sourceRows.empty()) {
        std::vector<size_t> dedup = sourceRows;
        std::sort(dedup.begin(), dedup.end());
        dedup.erase(std::unique(dedup.begin(), dedup.end()), dedup.end());
        for (const size_t r : dedup) {
            if (r < doc.eventCount()) {
                const auto& ev = doc.eventAt(r);
                if (ev.effect != kTakariFxEffectTag && eventHasKaraokeTags(ev.text)) {
                    resolvedTargets.push_back(r);
                }
            }
        }
    } else {
        for (size_t i = 0; i < doc.eventCount(); ++i) {
            const auto& ev = doc.eventAt(i);
            if (ev.effect == kTakariFxEffectTag) continue;
            if (eventHasKaraokeTags(ev.text)) {
                resolvedTargets.push_back(i);
            }
        }
    }

    if (resolvedTargets.empty()) {
        return res;
    }

    // Archive targeted source rows as Comment (Effect="karaoke") and capture snapshots
    // (along with time spans so we only strip old FX belonging to these lines when scoped).
    std::vector<std::pair<int64_t, int64_t>> targetSpans;
    targetSpans.reserve(resolvedTargets.size());
    for (const size_t srcIdx : resolvedTargets) {
        const AssEvent src = doc.eventAt(srcIdx);
        sourceSnapshots.push_back(src);
        targetSpans.emplace_back(src.start.milliseconds(), src.end.milliseconds());
        AssEvent archived = src;
        archived.type = AssEventType::Comment;
        archived.effect = std::string(kTakariKaraSourceEffectTag);
        doc.setEvent(srcIdx, std::move(archived));
        ++res.sourceLinesProcessed;
    }

    // Remove previous generated takari-fx lines (all if global apply, or only overlapping target spans if scoped)
    for (size_t i = doc.eventCount(); i-- > 0;) {
        const auto& ev = doc.eventAt(i);
        if (ev.effect != kTakariFxEffectTag) {
            continue;
        }
        if (sourceRows.empty()) {
            doc.removeEvent(i);
            continue;
        }
        const int64_t s = ev.start.milliseconds();
        const int64_t e = ev.end.milliseconds();
        bool matchesTarget = false;
        for (const auto& [ts, te] : targetSpans) {
            if (e >= ts - 500 && s <= te + 500) {
                matchesTarget = true;
                break;
            }
        }
        if (matchesTarget) {
            doc.removeEvent(i);
        }
    }

    // Sort snapshots chronologically to clamp lead-in/lead-out cleanly against adjacent karaoke lines
    // so consecutive lines at the same position slot NEVER overlap visually on screen!
    std::sort(sourceSnapshots.begin(), sourceSnapshots.end(), [](const AssEvent& a, const AssEvent& b) {
        return a.start < b.start;
    });

    const std::string cHighlight = config.highlightColor.toAssOverrideColor();
    const std::string cBase = config.baseColor.toAssOverrideColor();
    const std::string cGlow = config.glowColor.toAssOverrideColor();
    const int align = resolveAlignment(config.positionSlot);
    const double baseY = resolveAnchorY(config.positionSlot, resY);
    const double centerX = static_cast<double>(resX) * 0.5;

    std::vector<AssEvent> generated;

    // Helper: preserve user's custom typography overrides from source line (\fn, \fs, \b, \i, \u, \s, \fsp)
    auto buildPreservedTypoTags = [](const AssRichText& rt) -> std::string {
        std::string extra;
        if (const auto fn = rt.fontName()) extra += "\\fn" + *fn;
        if (const auto fs = rt.fontSize()) extra += "\\fs" + fmtNum(*fs);
        if (const auto b = rt.bold()) extra += (*b ? "\\b1" : "\\b0");
        if (const auto it = rt.italic()) extra += (*it ? "\\i1" : "\\i0");
        if (const auto u = rt.underline()) extra += (*u ? "\\u1" : "\\u0");
        if (const auto s = rt.strikeout()) extra += (*s ? "\\s1" : "\\s0");
        if (const auto sp = rt.spacing()) extra += "\\fsp" + fmtNum(*sp);
        if (const auto rz = rt.rotationZ()) extra += "\\frz" + fmtNum(*rz);
        return extra;
    };

    for (size_t snapIdx = 0; snapIdx < sourceSnapshots.size(); ++snapIdx) {
        const AssEvent& src = sourceSnapshots[snapIdx];
        const auto syls = parseKaraokeSyllables(src.text);
        if (syls.empty()) {
            continue;
        }

        const auto* st = doc.findStyle(src.style);
        const auto rt = src.richText();
        const double fontSize = rt.fontSize().value_or(st ? st->fontSize : 48.0);
        const double baseBord = rt.border().value_or(st ? st->outline : 2.0);
        const int baseLayer = std::max(0, src.layer);
        const std::string preservedTypo = buildPreservedTypoTags(rt);

        // Build clean single-line \kf body for line-level presets
        std::string kfBody;
        for (const auto& s : syls) {
            kfBody += "{\\kf" + std::to_string(std::max(1, s.durationCs)) + "}" + s.text;
        }

        if (config.preset == KaraokeFxPreset::CleanLightSweep) {
            AssEvent fg = src;
            fg.type = AssEventType::Dialogue;
            fg.layer = baseLayer + 1;
            fg.effect = std::string(kTakariFxEffectTag);
            fg.text = "{\\an" + std::to_string(align) + preservedTypo +
                      "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                      "\\1c" + cHighlight + "\\2c" + cBase + "\\3c" + cGlow +
                      "\\blur0.8}" + kfBody;
            generated.push_back(std::move(fg));
            continue;
        }

        if (config.preset == KaraokeFxPreset::SmoothGlowSweep ||
            config.preset == KaraokeFxPreset::NeonBloomDualLayer) {
            const bool isNeon = (config.preset == KaraokeFxPreset::NeonBloomDualLayer);
            const double glowBord = isNeon ? (baseBord + 5.0) : (baseBord + 3.0);
            const double blurAmt = isNeon ? std::max(4.5, config.glowBlur * 1.4) : std::max(2.0, config.glowBlur);

            // Layer +1: Soft glowing bloom underlay
            AssEvent glow = src;
            glow.type = AssEventType::Dialogue;
            glow.layer = baseLayer + 1;
            glow.effect = std::string(kTakariFxEffectTag);
            glow.text = "{\\an" + std::to_string(align) + preservedTypo +
                        "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                        "\\1c" + cGlow + "\\2c" + cBase + "\\3c" + cGlow +
                        "\\bord" + fmtNum(glowBord) + "\\shad0\\blur" + fmtNum(blurAmt) +
                        "\\1a&H60&\\3a&H55&}" + kfBody;
            generated.push_back(std::move(glow));

            // Layer +2: Crisp foreground karaoke sweep
            AssEvent fg = src;
            fg.type = AssEventType::Dialogue;
            fg.layer = baseLayer + 2;
            fg.effect = std::string(kTakariFxEffectTag);
            fg.text = "{\\an" + std::to_string(align) + preservedTypo +
                      "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                      "\\1c" + cHighlight + "\\2c" + cBase + "\\3c" + cGlow +
                      "\\bord" + fmtNum(baseBord) + "\\blur0.6}" + kfBody;
            generated.push_back(std::move(fg));
            continue;
        }

        // Per-syllable animated fansub presets (FansubPopBounce, FloatDriftOpEd, SlideCascade)
        AssStyle effectiveStyle = st ? *st : AssStyle{};
        if (const auto fn = rt.fontName()) effectiveStyle.fontName = *fn;
        if (const auto fs = rt.fontSize()) effectiveStyle.fontSize = *fs;
        if (const auto b = rt.bold()) effectiveStyle.bold = *b;
        if (const auto it = rt.italic()) effectiveStyle.italic = *it;
        if (const auto u = rt.underline()) effectiveStyle.underline = *u;
        if (const auto s = rt.strikeout()) effectiveStyle.strikeOut = *s;
        if (const auto sp = rt.spacing()) effectiveStyle.spacing = *sp;

        std::vector<double> widths;
        widths.reserve(syls.size());
        double totalWidth = 0.0;
        for (const auto& s : syls) {
            double w = 0.0;
            if (textMetrics) {
                w = textMetrics(s.text, effectiveStyle);
            }
            if (w <= 0.0) {
                w = estimateSyllableAdvancePx(s.text, fontSize);
            }
            widths.push_back(w);
            totalWidth += w;
        }

        double curX = centerX - totalWidth * 0.5;
        int64_t sylOffsetMs = 0;
        const int64_t lineStartMs = src.start.milliseconds();
        const int64_t lineEndMs = src.end.milliseconds();

        // Clamp lead-in and lead-out against neighbor karaoke lines so consecutive lyrics NEVER overlap!
        int64_t safeLeadIn = config.leadInMs;
        int64_t safeLeadOut = config.leadOutMs;
        if (snapIdx > 0) {
            const int64_t prevEnd = sourceSnapshots[snapIdx - 1].end.milliseconds();
            const int64_t gapBefore = std::max<int64_t>(0, lineStartMs - prevEnd);
            safeLeadIn = std::min(safeLeadIn, gapBefore / 2);
        }
        if (snapIdx + 1 < sourceSnapshots.size()) {
            const int64_t nextStart = sourceSnapshots[snapIdx + 1].start.milliseconds();
            const int64_t gapAfter = std::max<int64_t>(0, nextStart - lineEndMs);
            safeLeadOut = std::min(safeLeadOut, gapAfter / 2);
        }

        for (size_t k = 0; k < syls.size(); ++k) {
            const double sylW = widths[k];
            const double sylCenterX = curX + sylW * 0.5;
            curX += sylW;

            // Exact centisecond-to-ms duration without accumulating artificial >= 80ms drift
            const int64_t exactSylDurMs = static_cast<int64_t>(std::max(1, syls[k].durationCs)) * 10;
            const int64_t animSylDurMs = std::max<int64_t>(40, exactSylDurMs);
            const int64_t sylAbsStart = lineStartMs + sylOffsetMs;
            const int64_t sylAbsEnd = sylAbsStart + exactSylDurMs;
            sylOffsetMs += exactSylDurMs;

            // Skip whitespace-only syllables from generating empty lines
            if (syls[k].text.find_first_not_of(" \t") == std::string::npos) {
                continue;
            }

            const int64_t stagger = std::min<int64_t>(safeLeadIn, static_cast<int64_t>(k) * 24);
            const int64_t evStart = std::max<int64_t>(0, lineStartMs - safeLeadIn + stagger);
            const int64_t evEnd = std::max(sylAbsEnd, lineEndMs + safeLeadOut);
            const int64_t relActiveStart = std::max<int64_t>(0, sylAbsStart - evStart);
            const int64_t relActivePeak = relActiveStart + std::min<int64_t>(90, animSylDurMs / 2);
            const int64_t relActiveEnd = relActiveStart + animSylDurMs;

            AssEvent sylEv = src;
            sylEv.type = AssEventType::Dialogue;
            sylEv.layer = baseLayer + 2;
            sylEv.start = AssTime(evStart);
            sylEv.end = AssTime(evEnd);
            sylEv.effect = std::string(kTakariFxEffectTag);

            if (config.preset == KaraokeFxPreset::FansubPopBounce) {
                const std::string popStr = fmtNum(config.popScalePct);
                sylEv.text = "{\\an5" + preservedTypo + "\\pos(" + fmtNum(sylCenterX) + "," + fmtNum(baseY) + ")" +
                             "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                             "\\1c" + cBase + "\\3c" + cGlow + "\\bord" + fmtNum(baseBord) + "\\blur0.6" +
                             "\\t(" + std::to_string(relActiveStart) + "," + std::to_string(relActivePeak) +
                             ",0.6,\\fscx" + popStr + "\\fscy" + popStr + "\\1c" + cHighlight +
                             "\\bord" + fmtNum(baseBord + 1.8) + "\\blur" + fmtNum(config.glowBlur) + ")" +
                             "\\t(" + std::to_string(relActivePeak) + "," + std::to_string(relActiveEnd) +
                             ",1.2,\\fscx100\\fscy100\\bord" + fmtNum(baseBord) + "\\blur0.6)}" +
                             syls[k].text;
            } else if (config.preset == KaraokeFxPreset::FloatDriftOpEd) {
                const double startY = baseY + 18.0;
                const int64_t enterEnd = std::min<int64_t>(260, std::max<int64_t>(120, relActiveStart));
                sylEv.text = "{\\an5" + preservedTypo + "\\move(" + fmtNum(sylCenterX) + "," + fmtNum(startY) + "," +
                             fmtNum(sylCenterX) + "," + fmtNum(baseY) + ",0," + std::to_string(enterEnd) + ")" +
                             "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                             "\\1c" + cBase + "\\3c" + cGlow + "\\blur3.5" +
                             "\\t(0," + std::to_string(enterEnd) + ",\\blur0.6)" +
                             "\\t(" + std::to_string(relActiveStart) + "," + std::to_string(relActivePeak) +
                             ",\\1c" + cHighlight + "\\fscx110\\fscy110\\blur" + fmtNum(config.glowBlur) + ")" +
                             "\\t(" + std::to_string(relActivePeak) + "," + std::to_string(relActiveEnd + 120) +
                             ",\\fscx100\\fscy100\\blur0.6)}" +
                             syls[k].text;
            } else { // SlideCascade
                const double startX = sylCenterX - 36.0;
                const int64_t enterEnd = std::min<int64_t>(240, std::max<int64_t>(100, relActiveStart));
                sylEv.text = "{\\an5" + preservedTypo + "\\move(" + fmtNum(startX) + "," + fmtNum(baseY) + "," +
                             fmtNum(sylCenterX) + "," + fmtNum(baseY) + ",0," + std::to_string(enterEnd) + ")" +
                             "\\fad(" + std::to_string(config.fadeInMs) + "," + std::to_string(config.fadeOutMs) + ")" +
                             "\\1c" + cBase + "\\3c" + cGlow + "\\blur4" +
                             "\\t(0," + std::to_string(enterEnd) + ",0.5,\\blur0.5)" +
                             "\\t(" + std::to_string(relActiveStart) + "," + std::to_string(relActivePeak) +
                             ",\\1c" + cHighlight + "\\bord" + fmtNum(baseBord + 1.5) + "\\blur" + fmtNum(config.glowBlur) + ")" +
                             "\\t(" + std::to_string(relActivePeak) + "," + std::to_string(relActiveEnd) +
                             ",\\bord" + fmtNum(baseBord) + "\\blur0.5)}" +
                             syls[k].text;
            }
            generated.push_back(std::move(sylEv));
        }
    }

    for (auto& fx : generated) {
        doc.insertEvent(doc.eventCount(), std::move(fx));
        ++res.fxLinesGenerated;
    }

    res.changed = (res.fxLinesGenerated > 0);
    return res;
}

bool applySignAnimationPreset(
    AssEvent& event,
    SignAnimationPreset preset,
    int playResX,
    int playResY
) {
    if (preset == SignAnimationPreset::None) {
        return false;
    }
    const int64_t durMs = std::max<int64_t>(200, event.durationMs());
    auto rt = event.richText();
    const auto existingPos = rt.pos();
    const double px = existingPos ? existingPos->first : (static_cast<double>(playResX) * 0.5);
    const double py = existingPos ? existingPos->second : (static_cast<double>(playResY) * 0.85);

    // Strip stale \move, \t transforms, and keyframe metadata before applying fresh preset cleanly
    rt.removeTag("move");
    rt.removeTag("t");
    rt.removeCommentMetadata("takari:kf:");

    switch (preset) {
        case SignAnimationPreset::SmoothFade:
            rt.setFade(220, 220);
            rt.setBlur(0.8);
            break;
        case SignAnimationPreset::PopIn: {
            const int64_t t1 = std::min<int64_t>(160, durMs / 3);
            const int64_t t2 = std::min<int64_t>(280, durMs / 2);
            rt.setFade(120, 180);
            rt.setScaleX(72.0);
            rt.setScaleY(72.0);
            rt.appendTag("t", "(0," + std::to_string(t1) + ",0.5,\\fscx108\\fscy108)");
            rt.appendTag("t", "(" + std::to_string(t1) + "," + std::to_string(t2) + ",1.2,\\fscx100\\fscy100)");
            break;
        }
        case SignAnimationPreset::SlideUpFade: {
            const int64_t enterMs = std::min<int64_t>(260, durMs / 2);
            rt.clearPos();
            rt.setFade(180, 200);
            rt.setTag("move", "(" + fmtNum(px) + "," + fmtNum(py + 26.0) + "," +
                              fmtNum(px) + "," + fmtNum(py) + ",0," + std::to_string(enterMs) + ")");
            break;
        }
        case SignAnimationPreset::BlurReveal: {
            const int64_t enterMs = std::min<int64_t>(300, durMs / 2);
            rt.setFade(200, 200);
            rt.setBlur(7.5);
            rt.appendTag("t", "(0," + std::to_string(enterMs) + ",0.6,\\blur0.6)");
            break;
        }
        case SignAnimationPreset::GlowPulse: {
            const int64_t half = std::max<int64_t>(150, durMs / 2);
            rt.setFade(160, 180);
            rt.setBlur(1.2);
            rt.appendTag("t", "(0," + std::to_string(half) + ",\\blur4.0\\bord3.5)");
            rt.appendTag("t", "(" + std::to_string(half) + "," + std::to_string(durMs) + ",\\blur1.2\\bord2)");
            break;
        }
        case SignAnimationPreset::ZoomBreath: {
            rt.setFade(240, 240);
            rt.setScaleX(95.0);
            rt.setScaleY(95.0);
            rt.appendTag("t", "(0," + std::to_string(durMs) + ",\\fscx105\\fscy105)");
            break;
        }
        case SignAnimationPreset::None:
        default:
            return false;
    }

    event.text = rt.serialize();
    return true;
}

} // namespace aegicut::core
