#include "core/ResampleEngine.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace aegicut::core {

namespace {

struct ResampleTransform {
    double scaleX{1.0};
    double scaleY{1.0};
    double scaleUniform{1.0};
    double offsetX{0.0};
    double offsetY{0.0};
    bool scaleGeometry{false};
    bool convertColors{false};
    YCbCrMatrix srcMatrix{YCbCrMatrix::None};
    YCbCrMatrix dstMatrix{YCbCrMatrix::None};
};

struct MatrixCoeffs {
    double kr{0.299};
    double kg{0.587};
    double kb{0.114};
    bool limitedRange{true};
};

MatrixCoeffs coeffsForMatrix(YCbCrMatrix m) noexcept {
    switch (m) {
        case YCbCrMatrix::Tv601:
            return MatrixCoeffs{0.299, 0.587, 0.114, true};
        case YCbCrMatrix::Tv709:
            return MatrixCoeffs{0.2126, 0.7152, 0.0722, true};
        case YCbCrMatrix::Pc601:
            return MatrixCoeffs{0.299, 0.587, 0.114, false};
        case YCbCrMatrix::Pc709:
            return MatrixCoeffs{0.2126, 0.7152, 0.0722, false};
        case YCbCrMatrix::None:
            break;
    }
    return MatrixCoeffs{0.299, 0.587, 0.114, true};
}

const char* matrixHeaderName(YCbCrMatrix m) noexcept {
    switch (m) {
        case YCbCrMatrix::Tv601: return "TV.601";
        case YCbCrMatrix::Tv709: return "TV.709";
        case YCbCrMatrix::Pc601: return "PC.601";
        case YCbCrMatrix::Pc709: return "PC.709";
        case YCbCrMatrix::None:  return "";
    }
    return "";
}

uint8_t clampByte(double v) noexcept {
    if (v <= 0.0) return 0;
    if (v >= 255.0) return 255;
    return static_cast<uint8_t>(std::lround(v));
}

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

// Scales coordinates in an ASS vector drawing command string (m/n/l/b/s/p/c commands).
std::string scaleVectorDrawingPath(
    std::string_view path,
    double scaleX,
    double scaleY,
    double offsetX,
    double offsetY,
    bool& changed
) {
    std::string out;
    out.reserve(path.size() + 32);

    size_t i = 0;
    int coordIndex = 0; // 0 = next number is X, 1 = next number is Y
    bool hasPending = false;

    while (i < path.size()) {
        const char ch = path[i];
        if (std::isspace(static_cast<unsigned char>(ch))) {
            out.push_back(ch);
            ++i;
            continue;
        }
        // Drawing command letters: m, n, l, b, s, p, c
        if (ch == 'm' || ch == 'n' || ch == 'l' || ch == 'b' || ch == 's' || ch == 'p' || ch == 'c') {
            out.push_back(ch);
            coordIndex = 0;
            hasPending = false;
            ++i;
            continue;
        }
        // Try parsing a signed numeric token
        if (ch == '-' || ch == '+' || (ch >= '0' && ch <= '9') || ch == '.') {
            size_t end = i;
            if (path[end] == '-' || path[end] == '+') ++end;
            bool sawDigit = false;
            bool sawDot = false;
            while (end < path.size()) {
                const char c = path[end];
                if (c >= '0' && c <= '9') {
                    sawDigit = true;
                    ++end;
                } else if (c == '.' && !sawDot) {
                    sawDot = true;
                    ++end;
                } else {
                    break;
                }
            }
            if (sawDigit) {
                const auto val = parseDoubleInvariant(path.substr(i, end - i));
                if (val) {
                    const double scaled = (coordIndex % 2 == 0)
                                              ? (*val * scaleX + offsetX)
                                              : (*val * scaleY + offsetY);
                    out += formatCoord(scaled);
                    changed = true;
                    ++coordIndex;
                    hasPending = true;
                    i = end;
                    continue;
                }
            }
        }
        (void)hasPending;
        out.push_back(ch);
        ++i;
    }
    return out;
}

std::vector<std::string_view> splitTopLevelArgs(std::string_view inner) {
    std::vector<std::string_view> args;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < inner.size(); ++i) {
        if (inner[i] == '(') ++depth;
        else if (inner[i] == ')' && depth > 0) --depth;
        else if (inner[i] == ',' && depth == 0) {
            args.push_back(inner.substr(start, i - start));
            start = i + 1;
        }
    }
    args.push_back(inner.substr(start));
    return args;
}

// Forward declaration for recursive \t(...) handling
std::string resampleTagSequence(
    std::string_view tagsText,
    const ResampleTransform& xf,
    int& drawingScale,
    bool& changed
);

std::string resampleSingleTag(
    const OverrideTag& tag,
    const ResampleTransform& xf,
    int& drawingScale,
    bool& changed
) {
    if (tag.isComment) {
        return tag.raw;
    }

    if (tag.name == "p") {
        if (const auto v = parseIntInvariant(tag.value)) {
            drawingScale = std::max(0, *v);
        }
        return tag.serialize();
    }

    // Recursive \t(...) transform block
    if (tag.name == "t" && tag.value.size() >= 2 && tag.value.front() == '(' && tag.value.back() == ')') {
        const std::string_view inner = std::string_view(tag.value).substr(1, tag.value.size() - 2);
        const auto args = splitTopLevelArgs(inner);
        if (!args.empty()) {
            bool innerChanged = false;
            int localDrawing = drawingScale;
            const std::string resampledLast = resampleTagSequence(args.back(), xf, localDrawing, innerChanged);
            if (innerChanged) {
                changed = true;
                std::string out = "\\t(";
                for (size_t k = 0; k + 1 < args.size(); ++k) {
                    out += args[k];
                    out.push_back(',');
                }
                out += resampledLast;
                out.push_back(')');
                return out;
            }
        }
        return tag.serialize();
    }

    // Color matrix conversion for \c, \1c, \2c, \3c, \4c
    if (xf.convertColors &&
        (tag.name == "c" || tag.name == "1c" || tag.name == "2c" || tag.name == "3c" || tag.name == "4c")) {
        if (const auto parsed = AssColor::parse(tag.value)) {
            const AssColor converted = convertColorMatrix(*parsed, xf.srcMatrix, xf.dstMatrix);
            changed = true;
            return "\\" + tag.name + converted.toAssOverrideColor();
        }
        return tag.serialize();
    }

    if (!xf.scaleGeometry) {
        return tag.serialize();
    }

    std::vector<double> nums;
    if ((tag.name == "pos" || tag.name == "org") && parseDoubleList(tag.value, nums) && nums.size() == 2) {
        changed = true;
        return "\\" + tag.name + "(" +
               formatCoord(nums[0] * xf.scaleX + xf.offsetX) + "," +
               formatCoord(nums[1] * xf.scaleY + xf.offsetY) + ")";
    }
    if (tag.name == "move" && parseDoubleList(tag.value, nums) && (nums.size() == 4 || nums.size() == 6)) {
        changed = true;
        std::string out = "\\move(" +
                          formatCoord(nums[0] * xf.scaleX + xf.offsetX) + "," +
                          formatCoord(nums[1] * xf.scaleY + xf.offsetY) + "," +
                          formatCoord(nums[2] * xf.scaleX + xf.offsetX) + "," +
                          formatCoord(nums[3] * xf.scaleY + xf.offsetY);
        if (nums.size() == 6) {
            out += "," + formatCoord(nums[4]) + "," + formatCoord(nums[5]);
        }
        out.push_back(')');
        return out;
    }
    if (tag.name == "clip" || tag.name == "iclip") {
        if (parseDoubleList(tag.value, nums) && nums.size() == 4) {
            changed = true;
            return "\\" + tag.name + "(" +
                   formatCoord(nums[0] * xf.scaleX + xf.offsetX) + "," +
                   formatCoord(nums[1] * xf.scaleY + xf.offsetY) + "," +
                   formatCoord(nums[2] * xf.scaleX + xf.offsetX) + "," +
                   formatCoord(nums[3] * xf.scaleY + xf.offsetY) + ")";
        }
        // Vector \clip([scale,]drawing)
        if (tag.value.size() >= 2 && tag.value.front() == '(' && tag.value.back() == ')') {
            const std::string_view inner = std::string_view(tag.value).substr(1, tag.value.size() - 2);
            const auto args = splitTopLevelArgs(inner);
            if (args.size() == 1 || args.size() == 2) {
                bool pathChanged = false;
                const std::string scaledPath = scaleVectorDrawingPath(
                    args.back(), xf.scaleX, xf.scaleY, xf.offsetX, xf.offsetY, pathChanged
                );
                if (pathChanged) {
                    changed = true;
                    std::string out = "\\" + tag.name + "(";
                    if (args.size() == 2) {
                        out += args[0];
                        out.push_back(',');
                    }
                    out += scaledPath;
                    out.push_back(')');
                    return out;
                }
            }
        }
        return tag.serialize();
    }
    if (tag.name == "fs" || tag.name == "bord" || tag.name == "shad" ||
        tag.name == "fsp" || tag.name == "blur" || tag.name == "be") {
        if (const auto v = parseDoubleInvariant(tag.value)) {
            changed = true;
            return "\\" + tag.name + formatCoord(*v * xf.scaleUniform);
        }
        return tag.serialize();
    }
    if (tag.name == "xbord" || tag.name == "xshad") {
        if (const auto v = parseDoubleInvariant(tag.value)) {
            changed = true;
            return "\\" + tag.name + formatCoord(*v * xf.scaleX);
        }
        return tag.serialize();
    }
    if (tag.name == "ybord" || tag.name == "yshad") {
        if (const auto v = parseDoubleInvariant(tag.value)) {
            changed = true;
            return "\\" + tag.name + formatCoord(*v * xf.scaleY);
        }
        return tag.serialize();
    }

    return tag.serialize();
}

std::string resampleTagSequence(
    std::string_view tagsText,
    const ResampleTransform& xf,
    int& drawingScale,
    bool& changed
) {
    // Wrap in braces so AssRichText parses it identically to a real override block
    const std::string wrapped = "{" + std::string(tagsText) + "}";
    const AssRichText rt = AssRichText::parse(wrapped);
    if (rt.segments().empty() || !rt.segments()[0].isOverrideBlock) {
        return std::string(tagsText);
    }
    std::string out;
    out.reserve(tagsText.size() + 16);
    for (const auto& tag : rt.segments()[0].tags) {
        out += resampleSingleTag(tag, xf, drawingScale, changed);
    }
    return out;
}

std::string resampleEventText(std::string_view rawText, const ResampleTransform& xf, bool& changed) {
    const AssRichText rt = AssRichText::parse(rawText);
    std::string out;
    out.reserve(rawText.size() + 32);

    int drawingScale = 0;
    for (const auto& seg : rt.segments()) {
        if (!seg.isOverrideBlock) {
            if (xf.scaleGeometry && drawingScale > 0) {
                bool pathChanged = false;
                out += scaleVectorDrawingPath(seg.text, xf.scaleX, xf.scaleY, 0.0, 0.0, pathChanged);
                if (pathChanged) {
                    changed = true;
                }
            } else {
                out += seg.text;
            }
            continue;
        }
        bool blockChanged = false;
        std::string blockOut = "{";
        for (const auto& tag : seg.tags) {
            blockOut += resampleSingleTag(tag, xf, drawingScale, blockChanged);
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

AssColor convertColorMatrix(
    const AssColor& color,
    YCbCrMatrix sourceMatrix,
    YCbCrMatrix targetMatrix
) noexcept {
    if (sourceMatrix == YCbCrMatrix::None || targetMatrix == YCbCrMatrix::None || sourceMatrix == targetMatrix) {
        return color;
    }

    const MatrixCoeffs src = coeffsForMatrix(sourceMatrix);
    const MatrixCoeffs dst = coeffsForMatrix(targetMatrix);

    // Normalized RGB [0..1]
    const double r = static_cast<double>(color.r) / 255.0;
    const double g = static_cast<double>(color.g) / 255.0;
    const double b = static_cast<double>(color.b) / 255.0;

    // Encode with source matrix -> Y, Cb, Cr
    double y = src.kr * r + src.kg * g + src.kb * b;
    double cb = (b - y) / (2.0 * (1.0 - src.kb));
    double cr = (r - y) / (2.0 * (1.0 - src.kr));

    if (src.limitedRange) {
        y = (y * 219.0 + 16.0) / 255.0;
        cb = (cb * 224.0 + 128.0) / 255.0;
        cr = (cr * 224.0 + 128.0) / 255.0;
    } else {
        cb += 0.5;
        cr += 0.5;
    }

    // Decode with target matrix -> R', G', B'
    if (dst.limitedRange) {
        y = (y * 255.0 - 16.0) / 219.0;
        cb = (cb * 255.0 - 128.0) / 224.0;
        cr = (cr * 255.0 - 128.0) / 224.0;
    } else {
        cb -= 0.5;
        cr -= 0.5;
    }

    const double rOut = y + 2.0 * (1.0 - dst.kr) * cr;
    const double bOut = y + 2.0 * (1.0 - dst.kb) * cb;
    const double gOut = (y - dst.kr * rOut - dst.kb * bOut) / dst.kg;

    AssColor out = color;
    out.r = clampByte(rOut * 255.0);
    out.g = clampByte(gOut * 255.0);
    out.b = clampByte(bOut * 255.0);
    return out;
}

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

    const bool scaleGeom = (srcW != options.targetWidth || srcH != options.targetHeight);
    const bool convertCol = (options.sourceMatrix != YCbCrMatrix::None &&
                             options.targetMatrix != YCbCrMatrix::None &&
                             options.sourceMatrix != options.targetMatrix);

    if (!scaleGeom && !convertCol) {
        return res;
    }

    ResampleTransform xf;
    xf.scaleGeometry = scaleGeom;
    xf.convertColors = convertCol;
    xf.srcMatrix = options.sourceMatrix;
    xf.dstMatrix = options.targetMatrix;

    if (scaleGeom) {
        const double sx = static_cast<double>(options.targetWidth) / static_cast<double>(srcW);
        const double sy = static_cast<double>(options.targetHeight) / static_cast<double>(srcH);
        switch (options.borderMode) {
            case BorderHandlingMode::Stretch:
                xf.scaleX = sx;
                xf.scaleY = sy;
                xf.scaleUniform = sy;
                xf.offsetX = 0.0;
                xf.offsetY = 0.0;
                break;
            case BorderHandlingMode::AddBorders: {
                const double s = std::min(sx, sy);
                xf.scaleX = s;
                xf.scaleY = s;
                xf.scaleUniform = s;
                xf.offsetX = (static_cast<double>(options.targetWidth) - static_cast<double>(srcW) * s) * 0.5;
                xf.offsetY = (static_cast<double>(options.targetHeight) - static_cast<double>(srcH) * s) * 0.5;
                break;
            }
            case BorderHandlingMode::RemoveBorders: {
                const double s = std::max(sx, sy);
                xf.scaleX = s;
                xf.scaleY = s;
                xf.scaleUniform = s;
                xf.offsetX = (static_cast<double>(options.targetWidth) - static_cast<double>(srcW) * s) * 0.5;
                xf.offsetY = (static_cast<double>(options.targetHeight) - static_cast<double>(srcH) * s) * 0.5;
                break;
            }
        }

        doc.setScriptInfo("PlayResX", std::to_string(options.targetWidth));
        doc.setScriptInfo("PlayResY", std::to_string(options.targetHeight));
        if (options.setScaledBorderAndShadow) {
            doc.setScriptInfo("ScaledBorderAndShadow", "yes");
        }
    }

    if (convertCol) {
        doc.setScriptInfo("YCbCr Matrix", matrixHeaderName(options.targetMatrix));
    }

    if (options.resampleStyles) {
        for (size_t i = 0; i < doc.styles().size(); ++i) {
            AssStyle st = doc.styles()[i];
            if (xf.scaleGeometry) {
                st.fontSize = std::max(1.0, std::round(st.fontSize * xf.scaleUniform * 10.0) / 10.0);
                st.outline = std::max(0.0, std::round(st.outline * xf.scaleUniform * 100.0) / 100.0);
                st.shadow = std::max(0.0, std::round(st.shadow * xf.scaleUniform * 100.0) / 100.0);
                st.spacing = std::round(st.spacing * xf.scaleUniform * 100.0) / 100.0;
                st.marginL = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginL) * xf.scaleX + xf.offsetX)));
                st.marginR = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginR) * xf.scaleX + xf.offsetX)));
                st.marginV = std::max(0, static_cast<int>(std::lround(static_cast<double>(st.marginV) * xf.scaleY + xf.offsetY)));
            }
            if (xf.convertColors) {
                st.primaryColor = convertColorMatrix(st.primaryColor, xf.srcMatrix, xf.dstMatrix);
                st.secondaryColor = convertColorMatrix(st.secondaryColor, xf.srcMatrix, xf.dstMatrix);
                st.outlineColor = convertColorMatrix(st.outlineColor, xf.srcMatrix, xf.dstMatrix);
                st.backColor = convertColorMatrix(st.backColor, xf.srcMatrix, xf.dstMatrix);
            }
            doc.setStyle(i, std::move(st));
            ++res.stylesResampled;
        }
    }

    if (options.resampleEvents) {
        for (size_t i = 0; i < doc.eventCount(); ++i) {
            AssEvent ev = doc.eventAt(i);
            bool evChanged = false;
            if (xf.scaleGeometry) {
                if (ev.marginL > 0) {
                    ev.marginL = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginL) * xf.scaleX + xf.offsetX)));
                    evChanged = true;
                }
                if (ev.marginR > 0) {
                    ev.marginR = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginR) * xf.scaleX + xf.offsetX)));
                    evChanged = true;
                }
                if (ev.marginV > 0) {
                    ev.marginV = std::max(0, static_cast<int>(std::lround(static_cast<double>(ev.marginV) * xf.scaleY + xf.offsetY)));
                    evChanged = true;
                }
            }
            if (ev.text.find('{') != std::string::npos) {
                bool textChanged = false;
                std::string nextText = resampleEventText(ev.text, xf, textChanged);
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
