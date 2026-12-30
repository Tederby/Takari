#include "core/ResampleEngine.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aegicut::core {

namespace {

std::string formatCoord(double v) {
    return formatDoubleInvariant(v, 2);
}

bool parseDoubleList(std::string_view parenValue, std::vector<double>& out) {
    out.clear();
    if (parenValue.size() < 2 || parenValue.front() != '(' || parenValue.back() != ')') {
        return false;
    }
    std::string_view inner = parenValue.substr(1, parenValue.size() - 2);
    size_t pos = 0;
    while (pos <= inner.size()) {
        const size_t comma = inner.find(',', pos);
        const std::string_view tok = (comma == std::string_view::npos) ? inner.substr(pos) : inner.substr(pos, comma - pos);
        const auto val = parseDoubleInvariant(tok);
        if (!val) {
            return false;
        }
        out.push_back(*val);
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return !out.empty();
}

std::string resampleEventText(std::string_view rawText, double scaleX, double scaleY, double scaleUniform, bool& changed) {
    AssRichText rt = AssRichText::parse(rawText);
    std::string out;
    out.reserve(rawText.size() + 32);

    for (const auto& seg : rt.segments()) {
        if (!seg.isOverrideBlock) {
            out += seg.text;
            continue;
        }
        bool blockChanged = false;
        std::string blockOut = "{";
        for (const auto& tag : seg.tags) {
            if (tag.isComment) {
                blockOut += tag.raw;
                continue;
            }
            std::vector<double> nums;
            if ((tag.name == "pos" || tag.name == "org") && parseDoubleList(tag.value, nums) && nums.size() == 2) {
                blockOut += "\\" + tag.name + "(" + formatCoord(nums[0] * scaleX) + "," + formatCoord(nums[1] * scaleY) + ")";
                blockChanged = true;
            } else if (tag.name == "move" && parseDoubleList(tag.value, nums) && (nums.size() == 4 || nums.size() == 6)) {
                blockOut += "\\move(" + formatCoord(nums[0] * scaleX) + "," + formatCoord(nums[1] * scaleY) + "," +
                            formatCoord(nums[2] * scaleX) + "," + formatCoord(nums[3] * scaleY);
                if (nums.size() == 6) {
                    blockOut += "," + formatCoord(nums[4]) + "," + formatCoord(nums[5]);
                }
                blockOut += ")";
                blockChanged = true;
            } else if ((tag.name == "clip" || tag.name == "iclip") && parseDoubleList(tag.value, nums) && nums.size() == 4) {
                blockOut += "\\" + tag.name + "(" + formatCoord(nums[0] * scaleX) + "," + formatCoord(nums[1] * scaleY) + "," +
                            formatCoord(nums[2] * scaleX) + "," + formatCoord(nums[3] * scaleY) + ")";
                blockChanged = true;
            } else if (tag.name == "fs" || tag.name == "bord" || tag.name == "shad" || tag.name == "fsp" || tag.name == "blur") {
                if (const auto v = parseDoubleInvariant(tag.value)) {
                    blockOut += "\\" + tag.name + formatCoord(*v * scaleUniform);
                    blockChanged = true;
                } else {
                    blockOut += tag.serialize();
                }
            } else {
                blockOut += tag.serialize();
            }
        }
        blockOut += "}";
        if (blockChanged) {
            out += blockOut;
            changed = true;
        } else {
            out += seg.serialize();
        }
    }
    return out;
}

} // namespace

ResampleResult resampleDocumentResolution(AssDocument& doc, const ResampleOptions& options) {
    ResampleResult res;
    if (options.targetWidth <= 0 || options.targetHeight <= 0) {
        return res;
    }

    int srcW = 384;
    int srcH = 288;
    if (const auto rx = doc.scriptInfo("PlayResX")) {
        const int parsed = parseIntInvariant(*rx).value_or(0);
        if (parsed > 0) srcW = parsed;
    }
    if (const auto ry = doc.scriptInfo("PlayResY")) {
        const int parsed = parseIntInvariant(*ry).value_or(0);
        if (parsed > 0) srcH = parsed;
    }
    res.sourceWidth = srcW;
    res.sourceHeight = srcH;

    if (srcW == options.targetWidth && srcH == options.targetHeight) {
        return res;
    }

    const double scaleX = static_cast<double>(options.targetWidth) / static_cast<double>(srcW);
    const double scaleY = static_cast<double>(options.targetHeight) / static_cast<double>(srcH);
    const double scaleUniform = scaleY;

    doc.setScriptInfo("PlayResX", std::to_string(options.targetWidth));
    doc.setScriptInfo("PlayResY", std::to_string(options.targetHeight));
    if (options.setScaledBorderAndShadow) {
        doc.setScriptInfo("ScaledBorderAndShadow", "yes");
    }

    if (options.resampleStyles) {
        for (size_t i = 0; i < doc.styles().size(); ++i) {
            AssStyle st = doc.styles()[i];
            st.fontSize = std::max(1.0, std::round(st.fontSize * scaleUniform * 10.0) / 10.0);
            st.outline = std::max(0.0, std::round(st.outline * scaleUniform * 100.0) / 100.0);
            st.shadow = std::max(0.0, std::round(st.shadow * scaleUniform * 100.0) / 100.0);
            st.spacing = std::round(st.spacing * scaleUniform * 100.0) / 100.0;
            st.marginL = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginL) * scaleX)));
            st.marginR = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginR) * scaleX)));
            st.marginV = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginV) * scaleY)));
            doc.setStyle(i, std::move(st));
            ++res.stylesResampled;
        }
    }

    if (options.resampleEvents) {
        for (size_t i = 0; i < doc.eventCount(); ++i) {
            AssEvent ev = doc.eventAt(i);
            bool evChanged = false;
            if (ev.marginL > 0) {
                ev.marginL = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginL) * scaleX)));
                evChanged = true;
            }
            if (ev.marginR > 0) {
                ev.marginR = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginR) * scaleX)));
                evChanged = true;
            }
            if (ev.marginV > 0) {
                ev.marginV = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginV) * scaleY)));
                evChanged = true;
            }
            if (ev.text.find('{') != std::string::npos) {
                bool textChanged = false;
                std::string nextText = resampleEventText(ev.text, scaleX, scaleY, scaleUniform, textChanged);
                if (textChanged) {
                    ev.text = std::move(nextText);
                    evChanged = true;
                }
            }
            if (evChanged) {
                doc.setEvent(i, std::move(ev));
                ++res.eventsResampled;
            }
        }
    }

    res.changed = true;
    return res;
}

} // namespace aegicut::core
