#include "automation/LuaScriptEngine.hpp"
#include "core/AssDocument.hpp"
#include "core/LocaleSafeText.hpp"
#include "core/QcAnalyzer.hpp"
#include "core/ResampleEngine.hpp"
#include "core/SubtitleFormats.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace aegicut::core;

std::string lowerExtensionNoDot(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(0, 1);
    }
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::optional<AssDocument> loadDocumentAuto(const std::string& path, std::string& errOut) {
    const std::string ext = lowerExtensionNoDot(path);
    if (ext == "ass" || ext == "ssa") {
        return AssDocument::loadFromFile(path, &errOut);
    }
    const auto text = readUtf8TextFile(path, &errOut);
    if (!text) {
        return std::nullopt;
    }
    return importSubtitleByExtension(*text, ext);
}

bool saveDocumentAuto(const AssDocument& doc, const std::string& path, std::string& errOut) {
    const std::string ext = lowerExtensionNoDot(path);
    if (ext == "ass" || ext == "ssa") {
        return doc.saveToFile(path, &errOut);
    }
    std::string content;
    if (ext == "srt") {
        content = exportToSrt(doc);
    } else if (ext == "vtt") {
        content = exportToVtt(doc);
    } else if (ext == "sbv") {
        content = exportToSbv(doc);
    } else if (ext == "lrc") {
        content = exportToLrc(doc, true);
    } else if (ext == "ttml" || ext == "dfxp") {
        content = exportToTtml(doc);
    } else if (ext == "ytt" || ext == "srv3") {
        content = exportToYouTubeYtt(doc);
    } else if (ext == "txt") {
        content = exportToPlainText(doc, false);
    } else {
        errOut = "Unsupported output format extension: ." + ext;
        return false;
    }
    return writeUtf8TextFile(path, content, &errOut);
}

const char* severityName(QcSeverity s) noexcept {
    switch (s) {
        case QcSeverity::Error:   return "error";
        case QcSeverity::Warning: return "warning";
        case QcSeverity::Info:    return "info";
    }
    return "info";
}

const char* categoryName(QcCategory c) noexcept {
    switch (c) {
        case QcCategory::UnclosedBrace:       return "unclosed_brace";
        case QcCategory::InvalidTiming:       return "invalid_timing";
        case QcCategory::UndefinedStyle:      return "undefined_style";
        case QcCategory::EmptyDialogue:       return "empty_dialogue";
        case QcCategory::HighCps:             return "high_cps";
        case QcCategory::TooShort:            return "too_short";
        case QcCategory::TooLong:             return "too_long";
        case QcCategory::SameLayerOverlap:    return "same_layer_overlap";
        case QcCategory::TooManyLines:        return "too_many_lines";
        case QcCategory::OuterWhitespace:     return "outer_whitespace";
        case QcCategory::HighCpl:             return "high_cpl";
        case QcCategory::ShortGap:            return "short_gap";
        case QcCategory::HighWpm:             return "high_wpm";
        case QcCategory::LineWidthPxExceeded: return "line_width_px_exceeded";
    }
    return "unknown";
}

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char ch : s) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(ch); break;
        }
    }
    return out;
}

std::optional<YCbCrMatrix> parseMatrix(std::string_view s) {
    const std::string low = toLowerAscii(s);
    if (low == "tv.601" || low == "tv601") return YCbCrMatrix::Tv601;
    if (low == "tv.709" || low == "tv709") return YCbCrMatrix::Tv709;
    if (low == "pc.601" || low == "pc601") return YCbCrMatrix::Pc601;
    if (low == "pc.709" || low == "pc709") return YCbCrMatrix::Pc709;
    if (low == "none") return YCbCrMatrix::None;
    return std::nullopt;
}

void printUsage() {
    std::cout
        << "takari-cli — Headless Takari Subtitle & Automation CLI\n"
        << "\n"
        << "Usage:\n"
        << "  takari-cli --help\n"
        << "  takari-cli convert <in> <out>\n"
        << "  takari-cli qc <in> [--json] [--profile fansub|netflix|broadcast|karaoke]\n"
        << "  takari-cli resample <in> <out> --width W --height H [--borders stretch|add|remove]\n"
        << "             [--from-matrix TV.601|TV.709|PC.601|PC.709] [--to-matrix TV.601|TV.709|PC.601|PC.709]\n"
        << "  takari-cli lua <script.lua> <in> <out>\n";
}

int cmdConvert(int argc, char* argv[]) {
    if (argc < 4) {
        std::cerr << "Usage: takari-cli convert <in> <out>\n";
        return 1;
    }
    const std::string inPath = argv[2];
    const std::string outPath = argv[3];
    std::string err;
    const auto doc = loadDocumentAuto(inPath, err);
    if (!doc) {
        std::cerr << "Failed to load '" << inPath << "': " << err << "\n";
        return 1;
    }
    if (!saveDocumentAuto(*doc, outPath, err)) {
        std::cerr << "Failed to save '" << outPath << "': " << err << "\n";
        return 1;
    }
    return 0;
}

int cmdQc(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: takari-cli qc <in> [--json] [--profile fansub|netflix|broadcast|karaoke]\n";
        return 1;
    }
    const std::string inPath = argv[2];
    bool json = false;
    QcProfile profile = QcProfile::Fansub;

    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--json") {
            json = true;
        } else if (arg == "--profile" && i + 1 < argc) {
            const std::string p = toLowerAscii(argv[++i]);
            if (p == "fansub") profile = QcProfile::Fansub;
            else if (p == "netflix") profile = QcProfile::Netflix;
            else if (p == "broadcast") profile = QcProfile::Broadcast;
            else if (p == "karaoke") profile = QcProfile::Karaoke;
            else {
                std::cerr << "Unknown QC profile: " << p << "\n";
                return 1;
            }
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 1;
        }
    }

    std::string err;
    const auto doc = loadDocumentAuto(inPath, err);
    if (!doc) {
        std::cerr << "Failed to load '" << inPath << "': " << err << "\n";
        return 1;
    }

    const QcReport report = analyzeDocumentQc(*doc, qcThresholdsForProfile(profile));
    if (json) {
        std::cout << "{\n";
        std::cout << "  \"dialogueLines\": " << report.dialogueLines << ",\n";
        std::cout << "  \"commentLines\": " << report.commentLines << ",\n";
        std::cout << "  \"errorCount\": " << report.errorCount << ",\n";
        std::cout << "  \"warningCount\": " << report.warningCount << ",\n";
        std::cout << "  \"infoCount\": " << report.infoCount << ",\n";
        std::cout << "  \"averageCps\": " << formatDoubleInvariant(report.averageCps, 2, false) << ",\n";
        std::cout << "  \"peakCps\": " << formatDoubleInvariant(report.peakCps, 2, false) << ",\n";
        std::cout << "  \"averageWpm\": " << formatDoubleInvariant(report.averageWpm, 2, false) << ",\n";
        std::cout << "  \"peakWpm\": " << formatDoubleInvariant(report.peakWpm, 2, false) << ",\n";
        std::cout << "  \"issues\": [\n";
        for (size_t i = 0; i < report.issues.size(); ++i) {
            const auto& iss = report.issues[i];
            std::cout << "    {\"row\": " << iss.row
                      << ", \"timestampMs\": " << iss.timestampMs
                      << ", \"severity\": \"" << severityName(iss.severity) << "\""
                      << ", \"category\": \"" << categoryName(iss.category) << "\""
                      << ", \"summary\": \"" << jsonEscape(iss.summary) << "\""
                      << ", \"detail\": \"" << jsonEscape(iss.detail) << "\"}";
            if (i + 1 < report.issues.size()) std::cout << ",";
            std::cout << "\n";
        }
        std::cout << "  ]\n";
        std::cout << "}\n";
    } else {
        std::cout << "QC Report: " << inPath << "\n"
                  << "  Dialogue lines: " << report.dialogueLines
                  << ", Comments: " << report.commentLines << "\n"
                  << "  Errors: " << report.errorCount
                  << ", Warnings: " << report.warningCount
                  << ", Info: " << report.infoCount << "\n"
                  << "  Avg/Peak CPS: " << formatDoubleInvariant(report.averageCps, 1, false)
                  << " / " << formatDoubleInvariant(report.peakCps, 1, false) << "\n"
                  << "  Avg/Peak WPM: " << formatDoubleInvariant(report.averageWpm, 1, false)
                  << " / " << formatDoubleInvariant(report.peakWpm, 1, false) << "\n";
        for (const auto& iss : report.issues) {
            std::cout << "  [" << severityName(iss.severity) << "] row " << (iss.row + 1)
                      << " (" << iss.timestampMs << " ms) " << categoryName(iss.category)
                      << ": " << iss.summary << "\n";
        }
    }
    return 0;
}

int cmdResample(int argc, char* argv[]) {
    if (argc < 4) {
        std::cerr << "Usage: takari-cli resample <in> <out> --width W --height H [--borders stretch|add|remove]\n";
        return 1;
    }
    const std::string inPath = argv[2];
    const std::string outPath = argv[3];
    ResampleOptions opts;
    opts.targetWidth = 0;
    opts.targetHeight = 0;

    for (int i = 4; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--width" && i + 1 < argc) {
            opts.targetWidth = parseIntInvariant(argv[++i]).value_or(0);
        } else if (arg == "--height" && i + 1 < argc) {
            opts.targetHeight = parseIntInvariant(argv[++i]).value_or(0);
        } else if (arg == "--borders" && i + 1 < argc) {
            const std::string b = toLowerAscii(argv[++i]);
            if (b == "stretch") opts.borderMode = BorderHandlingMode::Stretch;
            else if (b == "add") opts.borderMode = BorderHandlingMode::AddBorders;
            else if (b == "remove") opts.borderMode = BorderHandlingMode::RemoveBorders;
            else {
                std::cerr << "Unknown border mode: " << b << "\n";
                return 1;
            }
        } else if (arg == "--from-matrix" && i + 1 < argc) {
            const auto m = parseMatrix(argv[++i]);
            if (!m) {
                std::cerr << "Unknown source matrix\n";
                return 1;
            }
            opts.sourceMatrix = *m;
        } else if (arg == "--to-matrix" && i + 1 < argc) {
            const auto m = parseMatrix(argv[++i]);
            if (!m) {
                std::cerr << "Unknown target matrix\n";
                return 1;
            }
            opts.targetMatrix = *m;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            return 1;
        }
    }

    if (opts.targetWidth <= 0 || opts.targetHeight <= 0) {
        std::cerr << "Valid --width and --height (> 0) are required.\n";
        return 1;
    }

    std::string err;
    auto doc = loadDocumentAuto(inPath, err);
    if (!doc) {
        std::cerr << "Failed to load '" << inPath << "': " << err << "\n";
        return 1;
    }
    (void)resampleDocumentResolution(*doc, opts);
    if (!saveDocumentAuto(*doc, outPath, err)) {
        std::cerr << "Failed to save '" << outPath << "': " << err << "\n";
        return 1;
    }
    return 0;
}

int cmdLua(int argc, char* argv[]) {
    if (argc < 5) {
        std::cerr << "Usage: takari-cli lua <script.lua> <in> <out>\n";
        return 1;
    }
    const std::string scriptPath = argv[2];
    const std::string inPath = argv[3];
    const std::string outPath = argv[4];

    std::string err;
    const auto scriptSrc = readUtf8TextFile(scriptPath, &err);
    if (!scriptSrc) {
        std::cerr << "Failed to read Lua script '" << scriptPath << "': " << err << "\n";
        return 1;
    }
    auto doc = loadDocumentAuto(inPath, err);
    if (!doc) {
        std::cerr << "Failed to load '" << inPath << "': " << err << "\n";
        return 1;
    }

    std::vector<size_t> allRows;
    allRows.reserve(doc->eventCount());
    for (size_t i = 0; i < doc->eventCount(); ++i) {
        allRows.push_back(i);
    }

    const auto res = aegicut::automation::runLuaScript(*doc, allRows, allRows.empty() ? -1 : 0, *scriptSrc);
    if (!res.outputLog.empty()) {
        std::cout << res.outputLog;
        if (res.outputLog.back() != '\n') std::cout << "\n";
    }
    if (!res.ok) {
        std::cerr << "Lua execution failed: " << res.errorMessage << "\n";
        return 1;
    }
    if (!saveDocumentAuto(*doc, outPath, err)) {
        std::cerr << "Failed to save '" << outPath << "': " << err << "\n";
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printUsage();
        return 0;
    }
    const std::string cmd = argv[1];
    if (cmd == "--help" || cmd == "-h" || cmd == "help") {
        printUsage();
        return 0;
    }
    if (cmd == "convert") {
        return cmdConvert(argc, argv);
    }
    if (cmd == "qc") {
        return cmdQc(argc, argv);
    }
    if (cmd == "resample") {
        return cmdResample(argc, argv);
    }
    if (cmd == "lua") {
        return cmdLua(argc, argv);
    }
    std::cerr << "Unknown command: " << cmd << "\n";
    printUsage();
    return 1;
}
