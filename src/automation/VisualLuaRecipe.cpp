#include "automation/VisualLuaRecipe.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace aegicut::automation {

namespace {

constexpr std::string_view kRecipeMarkerPrefix = "-- [[TAKARI_RECIPE_V1:";
constexpr std::string_view kRecipeMarkerSuffix = "]]";

// ---------------- FNV-1a 64-bit Hash & Base64 ----------------

uint64_t fnv1a64(std::string_view sv) noexcept {
    uint64_t h = 14695981039346656037ull;
    for (const char c : sv) {
        h ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        h *= 1099511628211ull;
    }
    return h;
}

std::string toHex64(uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return std::string(buf);
}

std::string base64Encode(std::string_view in) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        const uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(in[i])) << 16) |
                           (static_cast<uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8) |
                           static_cast<uint32_t>(static_cast<unsigned char>(in[i + 2]));
        out.push_back(kTab[(v >> 18) & 0x3Fu]);
        out.push_back(kTab[(v >> 12) & 0x3Fu]);
        out.push_back(kTab[(v >> 6) & 0x3Fu]);
        out.push_back(kTab[v & 0x3Fu]);
        i += 3;
    }
    if (i < in.size()) {
        uint32_t v = static_cast<uint32_t>(static_cast<unsigned char>(in[i])) << 16;
        if (i + 1 < in.size()) {
            v |= static_cast<uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8;
        }
        out.push_back(kTab[(v >> 18) & 0x3Fu]);
        out.push_back(kTab[(v >> 12) & 0x3Fu]);
        out.push_back((i + 1 < in.size()) ? kTab[(v >> 6) & 0x3Fu] : '=');
        out.push_back('=');
    }
    return out;
}

std::optional<std::string> base64Decode(std::string_view in) {
    auto dec = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    out.reserve((in.size() / 4) * 3);
    uint32_t val = 0;
    int bits = -8;
    for (const char c : in) {
        if (c == '=') break;
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        const int d = dec(c);
        if (d < 0) return std::nullopt;
        val = (val << 6) | static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<char>((val >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return out;
}

// ---------------- Minimal Pure-C++20 JSON Writer & Reader ----------------

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (const char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string luaEscapeString(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (const char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string fmtNum(double v) {
    if (!std::isfinite(v)) return "0";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.4g", v);
    return std::string(buf);
}

void writeExprJson(std::ostringstream& os, const ExprField& f) {
    os << "{\"e\":" << (f.enabled ? "true" : "false")
       << ",\"x\":" << (f.isExpr ? "true" : "false")
       << ",\"v\":" << jsonEscape(f.value) << "}";
}

void writeActionJson(std::ostringstream& os, const LayerAction& a) {
    os << "{\"k\":" << static_cast<int>(a.kind)
       << ",\"en\":" << (a.enabled ? "true" : "false")
       << ",\"ti\":" << jsonEscape(a.title);
    auto wf = [&](const char* key, const ExprField& f) {
        if (f.enabled || !f.value.empty()) {
            os << ",\"" << key << "\":";
            writeExprJson(os, f);
        }
    };
    wf("an", a.alignment); wf("px", a.posX); wf("py", a.posY);
    if (a.useMove) os << ",\"um\":true";
    wf("mx2", a.moveX2); wf("my2", a.moveY2); wf("mt1", a.moveT1); wf("mt2", a.moveT2);
    wf("ox", a.orgX); wf("oy", a.orgY);
    wf("sx", a.scaleX); wf("sy", a.scaleY);
    wf("rz", a.rotZ); wf("rx", a.rotX); wf("ry", a.rotY);
    wf("fx", a.shearX); wf("fy", a.shearY);
    wf("c1", a.primaryColor); wf("c2", a.secondaryColor); wf("c3", a.outlineColor); wf("c4", a.shadowColor);
    wf("al", a.alpha); wf("bd", a.border); wf("sh", a.shadow); wf("bl", a.blur);
    wf("fi", a.fadeIn); wf("fo", a.fadeOut);
    wf("t1", a.t1); wf("t2", a.t2); wf("ac", a.accel);
    if (a.easingId != "lin") os << ",\"es\":" << jsonEscape(a.easingId);
    wf("at", a.animTagsExpr);
    if (a.isVectorShape) os << ",\"vs\":true";
    if (a.clipInverse) os << ",\"ci\":true";
    if (a.vectorShapeKind != "sparkle") os << ",\"vk\":" << jsonEscape(a.vectorShapeKind);
    wf("vr", a.vectorRadius); wf("vp", a.vectorCustomPath);
    wf("cx1", a.clipX1); wf("cy1", a.clipY1); wf("cx2", a.clipX2); wf("cy2", a.clipY2);
    if (a.animateClip) os << ",\"ca\":true";
    wf("cex1", a.clipEndX1); wf("cey1", a.clipEndY1); wf("cex2", a.clipEndX2); wf("cey2", a.clipEndY2);
    wf("ct1", a.clipT1); wf("ct2", a.clipT2);
    if (!a.textPrefix.empty()) os << ",\"tp\":" << jsonEscape(a.textPrefix);
    if (!a.textSuffix.empty()) os << ",\"ts\":" << jsonEscape(a.textSuffix);
    if (!a.regexPattern.empty()) os << ",\"rp\":" << jsonEscape(a.regexPattern);
    if (!a.regexReplacement.empty()) os << ",\"rr\":" << jsonEscape(a.regexReplacement);
    wf("rt", a.rawTagExpr);
    os << "}";
}

void writeBlockJson(std::ostringstream& os, const PipelineBlock& b) {
    os << "{\"k\":" << static_cast<int>(b.kind)
       << ",\"en\":" << (b.enabled ? "true" : "false")
       << ",\"lb\":" << jsonEscape(b.label);
    auto wf = [&](const char* key, const ExprField& f) {
        if (f.enabled || !f.value.empty()) {
            os << ",\"" << key << "\":";
            writeExprJson(os, f);
        }
    };
    wf("cnt", b.countExpr);
    if (b.varName != "j") os << ",\"vn\":" << jsonEscape(b.varName);
    wf("val", b.valueExpr);
    wf("dt", b.stepMsExpr);
    if (!b.conditionExpr.empty()) os << ",\"cond\":" << jsonEscape(b.conditionExpr);
    if (b.kind == PipelineBlockKind::StyleUpsert) {
        os << ",\"sn\":" << jsonEscape(b.styleName);
        wf("sfn", b.styleFontName); wf("sfs", b.styleFontSize);
        wf("sc1", b.stylePrimaryColor); wf("sc3", b.styleOutlineColor);
        wf("sbd", b.styleOutline); wf("ssh", b.styleShadow);
        os << ",\"sb\":" << (b.styleBold ? "true" : "false")
           << ",\"sa\":" << b.styleAlignment;
    }
    wf("lo", b.layerOffset);
    wf("st", b.startTimeExpr);
    wf("et", b.endTimeExpr);
    wf("sy", b.styleExpr);
    wf("tx", b.textExpr);
    if (!b.actions.empty()) {
        os << ",\"acts\":[";
        for (size_t i = 0; i < b.actions.size(); ++i) {
            if (i > 0) os << ",";
            writeActionJson(os, b.actions[i]);
        }
        os << "]";
    }
    if (!b.customLuaCode.empty()) {
        os << ",\"lua\":" << jsonEscape(b.customLuaCode);
    }
    if (!b.children.empty()) {
        os << ",\"ch\":[";
        for (size_t i = 0; i < b.children.size(); ++i) {
            if (i > 0) os << ",";
            writeBlockJson(os, b.children[i]);
        }
        os << "]";
    }
    if (!b.elseChildren.empty()) {
        os << ",\"el\":[";
        for (size_t i = 0; i < b.elseChildren.size(); ++i) {
            if (i > 0) os << ",";
            writeBlockJson(os, b.elseChildren[i]);
        }
        os << "]";
    }
    os << "}";
}

// Lightweight recursive-descent JSON value DOM for recipe round-trip parsing
struct JsonVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind{Kind::Null};
    bool b{false};
    double num{0.0};
    std::string str;
    std::vector<JsonVal> arr;
    std::vector<std::string> objKeys;
    std::vector<JsonVal> objVals;

    const JsonVal* find(std::string_view key) const {
        if (kind != Kind::Object) return nullptr;
        for (size_t i = 0; i < objKeys.size() && i < objVals.size(); ++i) {
            if (objKeys[i] == key) return &objVals[i];
        }
        return nullptr;
    }
    std::string asStr(const std::string& def = {}) const {
        return (kind == Kind::String) ? str : def;
    }
    double asNum(double def = 0.0) const {
        return (kind == Kind::Number && std::isfinite(num)) ? num : def;
    }
    int asInt(int def = 0) const {
        return (kind == Kind::Number && std::isfinite(num)) ? static_cast<int>(std::lround(num)) : def;
    }
    bool asBool(bool def = false) const {
        return (kind == Kind::Bool) ? b : def;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : m_s(src) {}

    std::optional<JsonVal> parse() {
        skipWs();
        auto v = parseValue();
        skipWs();
        return v;
    }

private:
    void skipWs() {
        while (m_pos < m_s.size() &&
               (m_s[m_pos] == ' ' || m_s[m_pos] == '\t' || m_s[m_pos] == '\n' || m_s[m_pos] == '\r')) {
            ++m_pos;
        }
    }

    std::optional<JsonVal> parseValue() {
        skipWs();
        if (m_pos >= m_s.size()) return std::nullopt;
        const char c = m_s[m_pos];
        if (c == '{') return parseObject();
        if (c == '[') return parseArray();
        if (c == '"') {
            auto s = parseString();
            if (!s) return std::nullopt;
            JsonVal v;
            v.kind = JsonVal::Kind::String;
            v.str = std::move(*s);
            return v;
        }
        if (c == 't' && m_s.substr(m_pos, 4) == "true") {
            m_pos += 4;
            JsonVal v;
            v.kind = JsonVal::Kind::Bool;
            v.b = true;
            return v;
        }
        if (c == 'f' && m_s.substr(m_pos, 5) == "false") {
            m_pos += 5;
            JsonVal v;
            v.kind = JsonVal::Kind::Bool;
            v.b = false;
            return v;
        }
        if (c == 'n' && m_s.substr(m_pos, 4) == "null") {
            m_pos += 4;
            return JsonVal{};
        }
        return parseNumber();
    }

    std::optional<std::string> parseString() {
        if (m_pos >= m_s.size() || m_s[m_pos] != '"') return std::nullopt;
        ++m_pos;
        std::string out;
        while (m_pos < m_s.size()) {
            const char c = m_s[m_pos++];
            if (c == '"') return out;
            if (c == '\\') {
                if (m_pos >= m_s.size()) return std::nullopt;
                const char esc = m_s[m_pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (m_pos + 4 > m_s.size()) return std::nullopt;
                        const unsigned int cp = static_cast<unsigned int>(
                            std::strtoul(std::string(m_s.substr(m_pos, 4)).c_str(), nullptr, 16)
                        );
                        m_pos += 4;
                        if (cp < 0x80u) out.push_back(static_cast<char>(cp));
                        break;
                    }
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return std::nullopt;
    }

    std::optional<JsonVal> parseNumber() {
        const size_t start = m_pos;
        if (m_pos < m_s.size() && (m_s[m_pos] == '-' || m_s[m_pos] == '+')) ++m_pos;
        while (m_pos < m_s.size() &&
               (std::isdigit(static_cast<unsigned char>(m_s[m_pos])) ||
                m_s[m_pos] == '.' || m_s[m_pos] == 'e' || m_s[m_pos] == 'E' ||
                m_s[m_pos] == '-' || m_s[m_pos] == '+')) {
            ++m_pos;
        }
        if (m_pos == start) return std::nullopt;
        const std::string token(m_s.substr(start, m_pos - start));
        char* endPtr = nullptr;
        const double val = std::strtod(token.c_str(), &endPtr);
        if (endPtr == token.c_str()) return std::nullopt;
        JsonVal out;
        out.kind = JsonVal::Kind::Number;
        out.num = val;
        return out;
    }

    std::optional<JsonVal> parseArray() {
        ++m_pos; // '['
        JsonVal arr;
        arr.kind = JsonVal::Kind::Array;
        skipWs();
        if (m_pos < m_s.size() && m_s[m_pos] == ']') {
            ++m_pos;
            return arr;
        }
        while (m_pos < m_s.size()) {
            auto item = parseValue();
            if (!item) return std::nullopt;
            arr.arr.push_back(std::move(*item));
            skipWs();
            if (m_pos < m_s.size() && m_s[m_pos] == ',') {
                ++m_pos;
                continue;
            }
            if (m_pos < m_s.size() && m_s[m_pos] == ']') {
                ++m_pos;
                return arr;
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::optional<JsonVal> parseObject() {
        ++m_pos; // '{'
        JsonVal obj;
        obj.kind = JsonVal::Kind::Object;
        skipWs();
        if (m_pos < m_s.size() && m_s[m_pos] == '}') {
            ++m_pos;
            return obj;
        }
        while (m_pos < m_s.size()) {
            skipWs();
            auto key = parseString();
            if (!key) return std::nullopt;
            skipWs();
            if (m_pos >= m_s.size() || m_s[m_pos] != ':') return std::nullopt;
            ++m_pos;
            auto val = parseValue();
            if (!val) return std::nullopt;
            obj.objKeys.push_back(std::move(*key));
            obj.objVals.push_back(std::move(*val));
            skipWs();
            if (m_pos < m_s.size() && m_s[m_pos] == ',') {
                ++m_pos;
                continue;
            }
            if (m_pos < m_s.size() && m_s[m_pos] == '}') {
                ++m_pos;
                return obj;
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::string_view m_s;
    size_t m_pos{0};
};

ExprField readExprJson(const JsonVal* j) {
    ExprField f;
    if (!j || j->kind != JsonVal::Kind::Object) return f;
    if (const auto* e = j->find("e")) f.enabled = e->asBool(false);
    if (const auto* x = j->find("x")) f.isExpr = x->asBool(false);
    if (const auto* v = j->find("v")) f.value = v->asStr();
    return f;
}

LayerAction readActionJson(const JsonVal& j) {
    LayerAction a;
    if (const auto* k = j.find("k")) a.kind = static_cast<LayerActionKind>(std::clamp(k->asInt(0), 0, 5));
    if (const auto* en = j.find("en")) a.enabled = en->asBool(true);
    if (const auto* ti = j.find("ti")) a.title = ti->asStr();
    auto rf = [&](const char* key, ExprField& dst) { dst = readExprJson(j.find(key)); };
    rf("an", a.alignment); rf("px", a.posX); rf("py", a.posY);
    if (const auto* um = j.find("um")) a.useMove = um->asBool(false);
    rf("mx2", a.moveX2); rf("my2", a.moveY2); rf("mt1", a.moveT1); rf("mt2", a.moveT2);
    rf("ox", a.orgX); rf("oy", a.orgY);
    rf("sx", a.scaleX); rf("sy", a.scaleY);
    rf("rz", a.rotZ); rf("rx", a.rotX); rf("ry", a.rotY);
    rf("fx", a.shearX); rf("fy", a.shearY);
    rf("c1", a.primaryColor); rf("c2", a.secondaryColor); rf("c3", a.outlineColor); rf("c4", a.shadowColor);
    rf("al", a.alpha); rf("bd", a.border); rf("sh", a.shadow); rf("bl", a.blur);
    rf("fi", a.fadeIn); rf("fo", a.fadeOut);
    rf("t1", a.t1); rf("t2", a.t2); rf("ac", a.accel);
    if (const auto* es = j.find("es")) a.easingId = es->asStr("lin");
    rf("at", a.animTagsExpr);
    if (const auto* vs = j.find("vs")) a.isVectorShape = vs->asBool(false);
    if (const auto* ci = j.find("ci")) a.clipInverse = ci->asBool(false);
    if (const auto* vk = j.find("vk")) a.vectorShapeKind = vk->asStr("sparkle");
    rf("vr", a.vectorRadius); rf("vp", a.vectorCustomPath);
    rf("cx1", a.clipX1); rf("cy1", a.clipY1); rf("cx2", a.clipX2); rf("cy2", a.clipY2);
    if (const auto* ca = j.find("ca")) a.animateClip = ca->asBool(false);
    rf("cex1", a.clipEndX1); rf("cey1", a.clipEndY1); rf("cex2", a.clipEndX2); rf("cey2", a.clipEndY2);
    rf("ct1", a.clipT1); rf("ct2", a.clipT2);
    if (const auto* tp = j.find("tp")) a.textPrefix = tp->asStr();
    if (const auto* ts = j.find("ts")) a.textSuffix = ts->asStr();
    if (const auto* rp = j.find("rp")) a.regexPattern = rp->asStr();
    if (const auto* rr = j.find("rr")) a.regexReplacement = rr->asStr();
    rf("rt", a.rawTagExpr);
    return a;
}

PipelineBlock readBlockJson(const JsonVal& j) {
    PipelineBlock b;
    if (const auto* k = j.find("k")) b.kind = static_cast<PipelineBlockKind>(std::clamp(k->asInt(9), 0, 10));
    if (const auto* en = j.find("en")) b.enabled = en->asBool(true);
    if (const auto* lb = j.find("lb")) b.label = lb->asStr();
    auto rf = [&](const char* key, ExprField& dst) { dst = readExprJson(j.find(key)); };
    rf("cnt", b.countExpr);
    if (const auto* vn = j.find("vn")) b.varName = vn->asStr("j");
    rf("val", b.valueExpr);
    rf("dt", b.stepMsExpr);
    if (const auto* cd = j.find("cond")) b.conditionExpr = cd->asStr();
    if (const auto* sn = j.find("sn")) b.styleName = sn->asStr("Takari_Style");
    rf("sfn", b.styleFontName); rf("sfs", b.styleFontSize);
    rf("sc1", b.stylePrimaryColor); rf("sc3", b.styleOutlineColor);
    rf("sbd", b.styleOutline); rf("ssh", b.styleShadow);
    if (const auto* sb = j.find("sb")) b.styleBold = sb->asBool(true);
    if (const auto* sa = j.find("sa")) b.styleAlignment = sa->asInt(2);
    rf("lo", b.layerOffset);
    rf("st", b.startTimeExpr);
    rf("et", b.endTimeExpr);
    rf("sy", b.styleExpr);
    rf("tx", b.textExpr);
    if (const auto* acts = j.find("acts"); acts && acts->kind == JsonVal::Kind::Array) {
        for (const auto& aj : acts->arr) b.actions.push_back(readActionJson(aj));
    }
    if (const auto* lua = j.find("lua")) b.customLuaCode = lua->asStr();
    if (const auto* ch = j.find("ch"); ch && ch->kind == JsonVal::Kind::Array) {
        for (const auto& cj : ch->arr) b.children.push_back(readBlockJson(cj));
    }
    if (const auto* el = j.find("el"); el && el->kind == JsonVal::Kind::Array) {
        for (const auto& ej : el->arr) b.elseChildren.push_back(readBlockJson(ej));
    }
    return b;
}

// ---------------- Visual Recipe -> Clean Lua Code Generator ----------------

std::string indentStr(int level) {
    return std::string(static_cast<size_t>(std::max(0, level)) * 4u, ' ');
}

std::string exprToNumLua(const ExprField& f, const std::string& fallback = "0") {
    if (!f.enabled || f.value.empty()) return fallback;
    if (f.isExpr) return "(" + f.value + ")";
    return f.value;
}

std::string exprToStrLua(const ExprField& f, const std::string& fallback = "\"\"") {
    if (!f.enabled || f.value.empty()) return fallback;
    if (f.isExpr) return "tostring(" + f.value + ")";
    return luaEscapeString(f.value);
}

std::string exprToColorTagLua(const ExprField& f) {
    if (!f.enabled || f.value.empty()) return "\"&HFFFFFF&\"";
    if (f.isExpr) return "takari.color(" + f.value + ")";
    return "takari.color(" + luaEscapeString(f.value) + ")";
}

std::string paramTypeLuaName(LuaParamType t) {
    switch (t) {
        case LuaParamType::Float:  return "float";
        case LuaParamType::Int:    return "int";
        case LuaParamType::Bool:   return "bool";
        case LuaParamType::String: return "string";
        case LuaParamType::Color:  return "color";
        case LuaParamType::Font:   return "font";
        case LuaParamType::Enum:   return "enum";
        case LuaParamType::Easing: return "easing";
        case LuaParamType::Pos:    return "pos";
    }
    return "float";
}

double accelForEasingId(std::string_view easingId) {
    if (easingId == "ease_in") return 2.2;
    if (easingId == "ease_out") return 0.45;
    if (easingId == "overshoot") return 0.35;
    return 1.0;
}

bool blocksNeedKaraskel(const std::vector<PipelineBlock>& blocks) {
    for (const auto& b : blocks) {
        if (!b.enabled) continue;
        if (b.kind == PipelineBlockKind::ForEachSyllable ||
            b.kind == PipelineBlockKind::ForEachChar ||
            b.kind == PipelineBlockKind::ForEachWord) {
            return true;
        }
        if (blocksNeedKaraskel(b.children) || blocksNeedKaraskel(b.elseChildren)) {
            return true;
        }
    }
    return false;
}

bool blocksNeedRegex(const std::vector<PipelineBlock>& blocks) {
    for (const auto& b : blocks) {
        if (!b.enabled) continue;
        for (const auto& a : b.actions) {
            if (a.enabled && a.kind == LayerActionKind::TextTransform && !a.regexPattern.empty()) {
                return true;
            }
        }
        if (blocksNeedRegex(b.children) || blocksNeedRegex(b.elseChildren)) {
            return true;
        }
    }
    return false;
}

void emitLayerActionLua(std::ostringstream& os, const LayerAction& a, int ind) {
    if (!a.enabled) return;
    const std::string I = indentStr(ind);

    switch (a.kind) {
        case LayerActionKind::Transform: {
            if (a.alignment.enabled) {
                os << I << "_tags[#_tags + 1] = string.format(\"\\\\an%d\", math.floor(" << exprToNumLua(a.alignment, "5") << "))\n";
            }
            if (a.useMove && a.posX.enabled && a.posY.enabled && a.moveX2.enabled && a.moveY2.enabled) {
                if (a.moveT1.enabled && a.moveT2.enabled) {
                    os << I << "_tags[#_tags + 1] = string.format(\"\\\\move(%.1f,%.1f,%.1f,%.1f,%d,%d)\", "
                       << exprToNumLua(a.posX) << ", " << exprToNumLua(a.posY) << ", "
                       << exprToNumLua(a.moveX2) << ", " << exprToNumLua(a.moveY2) << ", "
                       << "math.floor(" << exprToNumLua(a.moveT1) << "), math.floor(" << exprToNumLua(a.moveT2) << "))\n";
                } else {
                    os << I << "_tags[#_tags + 1] = string.format(\"\\\\move(%.1f,%.1f,%.1f,%.1f)\", "
                       << exprToNumLua(a.posX) << ", " << exprToNumLua(a.posY) << ", "
                       << exprToNumLua(a.moveX2) << ", " << exprToNumLua(a.moveY2) << ")\n";
                }
            } else if (a.posX.enabled && a.posY.enabled) {
                os << I << "_tags[#_tags + 1] = string.format(\"\\\\pos(%.1f,%.1f)\", "
                   << exprToNumLua(a.posX) << ", " << exprToNumLua(a.posY) << ")\n";
            }
            if (a.orgX.enabled && a.orgY.enabled) {
                os << I << "_tags[#_tags + 1] = string.format(\"\\\\org(%.1f,%.1f)\", "
                   << exprToNumLua(a.orgX) << ", " << exprToNumLua(a.orgY) << ")\n";
            }
            if (a.scaleX.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\fscx%.1f\", " << exprToNumLua(a.scaleX, "100") << ")\n";
            if (a.scaleY.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\fscy%.1f\", " << exprToNumLua(a.scaleY, "100") << ")\n";
            if (a.rotZ.enabled)   os << I << "_tags[#_tags + 1] = string.format(\"\\\\frz%.2f\", " << exprToNumLua(a.rotZ, "0") << ")\n";
            if (a.rotX.enabled)   os << I << "_tags[#_tags + 1] = string.format(\"\\\\frx%.2f\", " << exprToNumLua(a.rotX, "0") << ")\n";
            if (a.rotY.enabled)   os << I << "_tags[#_tags + 1] = string.format(\"\\\\fry%.2f\", " << exprToNumLua(a.rotY, "0") << ")\n";
            if (a.shearX.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\fax%.3f\", " << exprToNumLua(a.shearX, "0") << ")\n";
            if (a.shearY.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\fay%.3f\", " << exprToNumLua(a.shearY, "0") << ")\n";
            break;
        }
        case LayerActionKind::Appearance: {
            if (a.primaryColor.enabled)   os << I << "_tags[#_tags + 1] = \"\\\\1c\" .. " << exprToColorTagLua(a.primaryColor) << "\n";
            if (a.secondaryColor.enabled) os << I << "_tags[#_tags + 1] = \"\\\\2c\" .. " << exprToColorTagLua(a.secondaryColor) << "\n";
            if (a.outlineColor.enabled)   os << I << "_tags[#_tags + 1] = \"\\\\3c\" .. " << exprToColorTagLua(a.outlineColor) << "\n";
            if (a.shadowColor.enabled)    os << I << "_tags[#_tags + 1] = \"\\\\4c\" .. " << exprToColorTagLua(a.shadowColor) << "\n";
            if (a.alpha.enabled) {
                os << I << "_tags[#_tags + 1] = string.format(\"\\\\alpha&H%02X&\", math.max(0, math.min(255, math.floor("
                   << exprToNumLua(a.alpha, "0") << "))))\n";
            }
            if (a.border.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\bord%.2f\", " << exprToNumLua(a.border, "2") << ")\n";
            if (a.shadow.enabled) os << I << "_tags[#_tags + 1] = string.format(\"\\\\shad%.2f\", " << exprToNumLua(a.shadow, "0") << ")\n";
            if (a.blur.enabled)   os << I << "_tags[#_tags + 1] = string.format(\"\\\\blur%.2f\", " << exprToNumLua(a.blur, "0") << ")\n";
            if (a.fadeIn.enabled || a.fadeOut.enabled) {
                os << I << "_tags[#_tags + 1] = string.format(\"\\\\fad(%d,%d)\", math.floor("
                   << exprToNumLua(a.fadeIn, "150") << "), math.floor(" << exprToNumLua(a.fadeOut, "150") << "))\n";
            }
            break;
        }
        case LayerActionKind::AnimateT: {
            os << I << "do\n";
            const std::string I2 = indentStr(ind + 1);
            os << I2 << "local _tt = {}\n";
            if (a.primaryColor.enabled) os << I2 << "_tt[#_tt + 1] = \"\\\\1c\" .. " << exprToColorTagLua(a.primaryColor) << "\n";
            if (a.outlineColor.enabled) os << I2 << "_tt[#_tt + 1] = \"\\\\3c\" .. " << exprToColorTagLua(a.outlineColor) << "\n";
            if (a.scaleX.enabled) os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\fscx%.1f\", " << exprToNumLua(a.scaleX, "100") << ")\n";
            if (a.scaleY.enabled) os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\fscy%.1f\", " << exprToNumLua(a.scaleY, "100") << ")\n";
            if (a.rotZ.enabled)   os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\frz%.2f\", " << exprToNumLua(a.rotZ, "0") << ")\n";
            if (a.blur.enabled)   os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\blur%.2f\", " << exprToNumLua(a.blur, "0") << ")\n";
            if (a.border.enabled) os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\bord%.2f\", " << exprToNumLua(a.border, "2") << ")\n";
            if (a.alpha.enabled) {
                os << I2 << "_tt[#_tt + 1] = string.format(\"\\\\alpha&H%02X&\", math.max(0, math.min(255, math.floor("
                   << exprToNumLua(a.alpha, "0") << "))))\n";
            }
            if (a.animTagsExpr.enabled && !a.animTagsExpr.value.empty()) {
                os << I2 << "_tt[#_tt + 1] = " << exprToStrLua(a.animTagsExpr) << "\n";
            }
            const std::string accelExpr = a.accel.enabled
                ? exprToNumLua(a.accel, "1.0")
                : fmtNum(accelForEasingId(a.easingId));
            os << I2 << "if #_tt > 0 then\n"
               << I2 << "    _tags[#_tags + 1] = string.format(\"\\\\t(%d,%d,%.3f,%s)\", math.floor("
               << exprToNumLua(a.t1, "0") << "), math.floor(" << exprToNumLua(a.t2, "300") << "), "
               << accelExpr << ", table.concat(_tt))\n"
               << I2 << "end\n";
            os << I << "end\n";
            break;
        }
        case LayerActionKind::ClipVector: {
            if (a.isVectorShape) {
                os << I << "_tags[#_tags + 1] = \"\\\\p1\"\n";
                if (a.vectorShapeKind == "custom" && a.vectorCustomPath.enabled) {
                    os << I << "_body = " << exprToStrLua(a.vectorCustomPath) << "\n";
                } else {
                    os << I << "_body = takari.vector_shape(" << luaEscapeString(a.vectorShapeKind) << ", "
                       << exprToNumLua(a.vectorRadius, "10") << ")\n";
                }
            } else {
                const char* tagName = a.clipInverse ? "\\\\iclip" : "\\\\clip";
                if (a.clipX1.enabled && a.clipY1.enabled && a.clipX2.enabled && a.clipY2.enabled) {
                    os << I << "_tags[#_tags + 1] = string.format(\"" << tagName << "(%.0f,%.0f,%.0f,%.0f)\", "
                       << exprToNumLua(a.clipX1) << ", " << exprToNumLua(a.clipY1) << ", "
                       << exprToNumLua(a.clipX2) << ", " << exprToNumLua(a.clipY2) << ")\n";
                }
                if (a.animateClip && a.clipEndX1.enabled && a.clipEndY1.enabled && a.clipEndX2.enabled && a.clipEndY2.enabled) {
                    os << I << "_tags[#_tags + 1] = string.format(\"\\\\t(%d,%d," << tagName << "(%.0f,%.0f,%.0f,%.0f))\", "
                       << "math.floor(" << exprToNumLua(a.clipT1, "0") << "), math.floor(" << exprToNumLua(a.clipT2, "300") << "), "
                       << exprToNumLua(a.clipEndX1) << ", " << exprToNumLua(a.clipEndY1) << ", "
                       << exprToNumLua(a.clipEndX2) << ", " << exprToNumLua(a.clipEndY2) << ")\n";
                }
            }
            break;
        }
        case LayerActionKind::TextTransform: {
            if (!a.regexPattern.empty()) {
                os << I << "_body = re.sub(_body, " << luaEscapeString(a.regexPattern) << ", "
                   << luaEscapeString(a.regexReplacement) << ")\n";
            }
            if (!a.textPrefix.empty()) os << I << "_body = " << luaEscapeString(a.textPrefix) << " .. _body\n";
            if (!a.textSuffix.empty()) os << I << "_body = _body .. " << luaEscapeString(a.textSuffix) << "\n";
            break;
        }
        case LayerActionKind::RawTag: {
            if (a.rawTagExpr.enabled && !a.rawTagExpr.value.empty()) {
                os << I << "_tags[#_tags + 1] = " << exprToStrLua(a.rawTagExpr) << "\n";
            }
            break;
        }
    }
}

void emitPipelineBlocksLua(
    std::ostringstream& os,
    const std::vector<PipelineBlock>& blocks,
    const VisualLuaRecipe& recipe,
    int ind,
    bool inSyllableScope,
    bool inCharScope,
    bool inFrameScope
) {
    const std::string I = indentStr(ind);
    for (const auto& b : blocks) {
        if (!b.enabled) continue;

        switch (b.kind) {
            case PipelineBlockKind::ForEachLine: {
                emitPipelineBlocksLua(os, b.children, recipe, ind, inSyllableScope, inCharScope, inFrameScope);
                break;
            }
            case PipelineBlockKind::ForEachSyllable: {
                os << I << "-- Iterator: For Each Syllable\n";
                os << I << "if line.kara and line.kara.n >= 1 then\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "local syl_n = line.kara.n\n";
                os << I2 << "for syl_i = 1, syl_n do\n";
                const std::string I3 = indentStr(ind + 2);
                os << I3 << "local syl = line.kara[syl_i]\n";
                os << I3 << "local syl_x = line.left + syl.center\n";
                os << I3 << "local syl_y = line.middle\n";
                os << I3 << "local syl_left = line.left + syl.left\n";
                os << I3 << "local syl_right = line.left + syl.right\n";
                os << I3 << "local syl_w = syl.width\n";
                os << I3 << "local syl_h = syl.height\n";
                os << I3 << "local syl_start = syl.start_time\n";
                os << I3 << "local syl_end = syl.end_time\n";
                os << I3 << "local syl_dur = syl.duration\n";
                os << I3 << "local syl_text = syl.text_stripped\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 2, true, inCharScope, inFrameScope);
                os << I2 << "end\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::ForEachWord: {
                os << I << "-- Iterator: For Each Word\n";
                os << I << "do\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "local _words = {}\n";
                os << I2 << "for _w in (line.text_stripped or line.plain_text):gmatch(\"%S+\") do _words[#_words + 1] = _w end\n";
                os << I2 << "local word_n = #_words\n";
                os << I2 << "local _wx = line.left\n";
                os << I2 << "local _sp_w = aegisub.text_extents(line.styleref, \" \")\n";
                os << I2 << "for word_i = 1, word_n do\n";
                const std::string I3 = indentStr(ind + 2);
                os << I3 << "local word = _words[word_i]\n";
                os << I3 << "local word_w = aegisub.text_extents(line.styleref, word)\n";
                os << I3 << "local word_x = _wx + word_w * 0.5\n";
                os << I3 << "local word_y = line.middle\n";
                os << I3 << "_wx = _wx + word_w + _sp_w\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 2, inSyllableScope, inCharScope, inFrameScope);
                os << I2 << "end\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::ForEachChar: {
                os << I << "-- Iterator: For Each Character\n";
                os << I << "do\n";
                const std::string I2 = indentStr(ind + 1);
                const char* srcStr = inSyllableScope ? "syl_text" : "(line.text_stripped or line.plain_text)";
                const char* startX = inSyllableScope ? "syl_left" : "line.left";
                os << I2 << "local _chars = {}\n";
                os << I2 << "for _c in unicode.chars(" << srcStr << ") do _chars[#_chars + 1] = _c end\n";
                os << I2 << "local char_n = #_chars\n";
                os << I2 << "local _cx = " << startX << "\n";
                os << I2 << "for char_i = 1, char_n do\n";
                const std::string I3 = indentStr(ind + 2);
                os << I3 << "local ch = _chars[char_i]\n";
                os << I3 << "local char_w = aegisub.text_extents(line.styleref, ch)\n";
                os << I3 << "local char_x = _cx + char_w * 0.5\n";
                os << I3 << "local char_y = line.middle\n";
                os << I3 << "_cx = _cx + char_w\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 2, inSyllableScope, true, inFrameScope);
                os << I2 << "end\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::ForEachFrameStep: {
                os << I << "-- Iterator: For Each Frame / Time Step\n";
                os << I << "do\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "local _dt = math.max(10, math.floor(" << exprToNumLua(b.stepMsExpr, "42") << "))\n";
                os << I2 << "local _f0 = " << (inSyllableScope ? "(line.start_time + syl_start)" : "line.start_time") << "\n";
                os << I2 << "local _f1 = " << (inSyllableScope ? "(line.start_time + syl_end)" : "line.end_time") << "\n";
                os << I2 << "local _span = math.max(_dt, _f1 - _f0)\n";
                os << I2 << "local frame_n = math.max(1, math.ceil(_span / _dt))\n";
                os << I2 << "for frame_i = 1, frame_n do\n";
                const std::string I3 = indentStr(ind + 2);
                os << I3 << "local t_start = _f0 + (frame_i - 1) * _dt\n";
                os << I3 << "local t_end = math.min(_f1, t_start + _dt)\n";
                os << I3 << "local frame_t = (frame_n > 1) and ((frame_i - 1) / (frame_n - 1)) or 0\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 2, inSyllableScope, inCharScope, true);
                os << I2 << "end\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::RepeatN: {
                const std::string vn = b.varName.empty() ? "j" : b.varName;
                os << I << "-- Iterator: Repeat N Times\n";
                os << I << "do\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "local " << vn << "_n = math.max(0, math.floor(" << exprToNumLua(b.countExpr, "4") << "))\n";
                os << I2 << "for " << vn << " = 1, " << vn << "_n do\n";
                const std::string I3 = indentStr(ind + 2);
                os << I3 << "local " << vn << "_norm = (" << vn << "_n > 1) and ((" << vn << " - 1) / (" << vn << "_n - 1)) or 0\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 2, inSyllableScope, inCharScope, inFrameScope);
                os << I2 << "end\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::IfCondition: {
                const std::string cond = b.conditionExpr.empty() ? "true" : b.conditionExpr;
                os << I << "if (" << cond << ") then\n";
                emitPipelineBlocksLua(os, b.children, recipe, ind + 1, inSyllableScope, inCharScope, inFrameScope);
                if (!b.elseChildren.empty()) {
                    os << I << "else\n";
                    emitPipelineBlocksLua(os, b.elseChildren, recipe, ind + 1, inSyllableScope, inCharScope, inFrameScope);
                }
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::SetVariable: {
                const std::string vn = b.varName.empty() ? "v" : b.varName;
                os << I << "local " << vn << " = " << exprToNumLua(b.valueExpr, "0") << "\n";
                break;
            }
            case PipelineBlockKind::StyleUpsert: {
                os << I << "-- Style Upsert: " << b.styleName << "\n";
                os << I << "upsert_style(subs, {\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "class = \"style\",\n"
                   << I2 << "name = " << luaEscapeString(b.styleName) << ",\n"
                   << I2 << "fontname = " << exprToStrLua(b.styleFontName, "\"Arial\"") << ",\n"
                   << I2 << "fontsize = " << exprToNumLua(b.styleFontSize, "52") << ",\n"
                   << I2 << "color1 = takari.style_color(" << (b.stylePrimaryColor.enabled ? exprToStrLua(b.stylePrimaryColor, "\"#FFFFFF\"") : "\"#FFFFFF\"") << ", 0),\n"
                   << I2 << "color2 = takari.style_color(\"#FFC248\", 0),\n"
                   << I2 << "color3 = takari.style_color(" << (b.styleOutlineColor.enabled ? exprToStrLua(b.styleOutlineColor, "\"#101420\"") : "\"#101420\"") << ", 0),\n"
                   << I2 << "color4 = takari.style_color(\"#000000\", 140),\n"
                   << I2 << "bold = " << (b.styleBold ? "true" : "false") << ",\n"
                   << I2 << "italic = false, underline = false, strikeout = false,\n"
                   << I2 << "scale_x = 100, scale_y = 100, spacing = 0, angle = 0, borderstyle = 1,\n"
                   << I2 << "outline = " << exprToNumLua(b.styleOutline, "2.5") << ",\n"
                   << I2 << "shadow = " << exprToNumLua(b.styleShadow, "1.2") << ",\n"
                   << I2 << "align = " << b.styleAlignment << ",\n"
                   << I2 << "margin_l = 36, margin_r = 36, margin_t = 32, margin_b = 32, encoding = 1\n";
                os << I << "})\n";
                break;
            }
            case PipelineBlockKind::EmitLayer: {
                os << I << "-- Emit Layer: " << (b.label.empty() ? "Output Layer" : b.label) << "\n";
                os << I << "do\n";
                const std::string I2 = indentStr(ind + 1);
                os << I2 << "local _out = table.copy(line)\n";
                os << I2 << "_out.comment = false\n";
                os << I2 << "_out.layer = math.max(0, math.floor(line.layer + " << exprToNumLua(b.layerOffset, "0") << "))\n";

                const std::string defStart = inFrameScope ? "t_start" : "line.start_time";
                const std::string defEnd = inFrameScope ? "t_end" : "line.end_time";
                os << I2 << "_out.start_time = math.max(0, math.floor(" << exprToNumLua(b.startTimeExpr, defStart) << "))\n";
                os << I2 << "_out.end_time = math.max(_out.start_time, math.floor(" << exprToNumLua(b.endTimeExpr, defEnd) << "))\n";
                if (b.styleExpr.enabled && !b.styleExpr.value.empty()) {
                    os << I2 << "_out.style = " << exprToStrLua(b.styleExpr, "line.style") << "\n";
                }
                const std::string defText = inCharScope ? "ch" : (inSyllableScope ? "syl_text" : "line.plain_text");
                os << I2 << "local _body = " << (b.textExpr.enabled ? exprToStrLua(b.textExpr, defText) : defText) << "\n";
                os << I2 << "local _tags = {}\n";
                for (const auto& act : b.actions) {
                    emitLayerActionLua(os, act, ind + 1);
                }
                os << I2 << "if #_tags > 0 then\n"
                   << I2 << "    _out.text = \"{\" .. table.concat(_tags) .. \"}\" .. _body\n"
                   << I2 << "else\n"
                   << I2 << "    _out.text = _body\n"
                   << I2 << "end\n";

                if (recipe.target.sourceMode == RecipeSourceMode::ModifyInPlace) {
                    os << I2 << "subs[idx] = _out\n";
                } else if (recipe.target.sourceMode == RecipeSourceMode::NonDestructiveEmitFx) {
                    os << I2 << "if takari and takari.emit_fx then takari.emit_fx(_out, " << luaEscapeString(recipe.id) << ") else _out.effect = \"fx\" end\n";
                    os << I2 << "subs.append(_out)\n";
                } else {
                    os << I2 << "subs.append(_out)\n";
                }
                os << I2 << "_emitted = _emitted + 1\n";
                os << I << "end\n";
                break;
            }
            case PipelineBlockKind::CustomLuaCode: {
                if (!b.customLuaCode.empty()) {
                    os << I << "-- Custom Lua Block: " << b.label << "\n";
                    std::istringstream iss(b.customLuaCode);
                    std::string codeLine;
                    while (std::getline(iss, codeLine)) {
                        os << I << codeLine << "\n";
                    }
                }
                break;
            }
        }
    }
}

} // namespace

std::string serializeVisualRecipeJson(const VisualLuaRecipe& recipe) {
    std::ostringstream os;
    os << "{\"v\":1"
       << ",\"id\":" << jsonEscape(recipe.id)
       << ",\"name\":" << jsonEscape(recipe.name)
       << ",\"desc\":" << jsonEscape(recipe.description)
       << ",\"author\":" << jsonEscape(recipe.author)
       << ",\"ver\":" << jsonEscape(recipe.version)
       << ",\"cat\":" << jsonEscape(recipe.category)
       << ",\"furi\":" << (recipe.generateFurigana ? "true" : "false")
       << ",\"target\":{\"scope\":" << static_cast<int>(recipe.target.scope)
       << ",\"pat\":" << jsonEscape(recipe.target.matchPattern)
       << ",\"skip\":" << (recipe.target.skipComments ? "true" : "false")
       << ",\"mode\":" << static_cast<int>(recipe.target.sourceMode) << "}"
       << ",\"params\":[";
    for (size_t i = 0; i < recipe.params.size(); ++i) {
        if (i > 0) os << ",";
        const auto& p = recipe.params[i];
        os << "{\"id\":" << jsonEscape(p.id)
           << ",\"lb\":" << jsonEscape(p.label)
           << ",\"t\":" << static_cast<int>(p.type)
           << ",\"min\":" << fmtNum(p.minVal)
           << ",\"max\":" << fmtNum(p.maxVal)
           << ",\"step\":" << fmtNum(p.step)
           << ",\"df\":" << fmtNum(p.defaultValue.floatVal)
           << ",\"di\":" << p.defaultValue.intVal
           << ",\"db\":" << (p.defaultValue.boolVal ? "true" : "false")
           << ",\"ds\":" << jsonEscape(p.defaultValue.stringVal)
           << ",\"px\":" << fmtNum(p.defaultValue.posX)
           << ",\"py\":" << fmtNum(p.defaultValue.posY);
        if (!p.items.empty()) {
            os << ",\"it\":[";
            for (size_t k = 0; k < p.items.size(); ++k) {
                if (k > 0) os << ",";
                os << jsonEscape(p.items[k]);
            }
            os << "]";
        }
        os << "}";
    }
    os << "],\"blocks\":[";
    for (size_t i = 0; i < recipe.blocks.size(); ++i) {
        if (i > 0) os << ",";
        writeBlockJson(os, recipe.blocks[i]);
    }
    os << "]}";
    return os.str();
}

std::optional<VisualLuaRecipe> deserializeVisualRecipeJson(std::string_view json) {
    JsonParser parser(json);
    const auto root = parser.parse();
    if (!root || root->kind != JsonVal::Kind::Object) {
        return std::nullopt;
    }

    VisualLuaRecipe r;
    if (const auto* id = root->find("id")) r.id = id->asStr("custom_visual_fx");
    if (const auto* nm = root->find("name")) r.name = nm->asStr("Custom Visual FX");
    if (const auto* ds = root->find("desc")) r.description = ds->asStr();
    if (const auto* au = root->find("author")) r.author = au->asStr("Takari");
    if (const auto* vr = root->find("ver")) r.version = vr->asStr("1.0");
    if (const auto* ct = root->find("cat")) r.category = ct->asStr("general");
    if (const auto* fr = root->find("furi")) r.generateFurigana = fr->asBool(false);

    if (const auto* tgt = root->find("target"); tgt && tgt->kind == JsonVal::Kind::Object) {
        if (const auto* sc = tgt->find("scope")) r.target.scope = static_cast<RecipeTargetScope>(std::clamp(sc->asInt(0), 0, 5));
        if (const auto* pt = tgt->find("pat")) r.target.matchPattern = pt->asStr();
        if (const auto* sk = tgt->find("skip")) r.target.skipComments = sk->asBool(true);
        if (const auto* md = tgt->find("mode")) r.target.sourceMode = static_cast<RecipeSourceMode>(std::clamp(md->asInt(0), 0, 2));
    }

    if (const auto* ps = root->find("params"); ps && ps->kind == JsonVal::Kind::Array) {
        for (const auto& pj : ps->arr) {
            LuaParamDef p;
            if (const auto* id = pj.find("id")) p.id = id->asStr();
            if (p.id.empty()) continue;
            if (const auto* lb = pj.find("lb")) p.label = lb->asStr(p.id);
            if (const auto* t = pj.find("t")) p.type = static_cast<LuaParamType>(std::clamp(t->asInt(0), 0, 8));
            if (const auto* mn = pj.find("min")) p.minVal = mn->asNum(-10000.0);
            if (const auto* mx = pj.find("max")) p.maxVal = mx->asNum(10000.0);
            if (const auto* st = pj.find("step")) p.step = st->asNum(1.0);
            p.defaultValue.type = p.type;
            if (const auto* df = pj.find("df")) p.defaultValue.floatVal = df->asNum(0.0);
            if (const auto* di = pj.find("di")) p.defaultValue.intVal = static_cast<int64_t>(std::llround(di->asNum(0.0)));
            if (const auto* db = pj.find("db")) p.defaultValue.boolVal = db->asBool(false);
            if (const auto* ds = pj.find("ds")) p.defaultValue.stringVal = ds->asStr();
            if (const auto* px = pj.find("px")) p.defaultValue.posX = px->asNum(0.0);
            if (const auto* py = pj.find("py")) p.defaultValue.posY = py->asNum(0.0);
            if (const auto* it = pj.find("it"); it && it->kind == JsonVal::Kind::Array) {
                for (const auto& iv : it->arr) p.items.push_back(iv.asStr());
            }
            r.params.push_back(std::move(p));
        }
    }

    if (const auto* bs = root->find("blocks"); bs && bs->kind == JsonVal::Kind::Array) {
        for (const auto& bj : bs->arr) {
            r.blocks.push_back(readBlockJson(bj));
        }
    }
    return r;
}

std::string compileVisualRecipeToLua(const VisualLuaRecipe& recipe, bool embedMetadata) {
    std::ostringstream os;

    os << "-- Generated by Takari Visual Lua Pipeline Builder (Automation 4 Compatible)\n";
    os << "script_name = " << luaEscapeString(recipe.name) << "\n";
    os << "script_description = " << luaEscapeString(recipe.description) << "\n";
    os << "script_author = " << luaEscapeString(recipe.author) << "\n";
    os << "script_version = " << luaEscapeString(recipe.version) << "\n";
    os << "script_category = " << luaEscapeString(recipe.category.empty() ? "general" : recipe.category) << "\n\n";

    const bool needKaraskel = blocksNeedKaraskel(recipe.blocks) || recipe.generateFurigana;
    const bool needRegex = blocksNeedRegex(recipe.blocks) || (recipe.target.scope == RecipeTargetScope::ByRegex);

    if (needKaraskel) {
        os << "include(\"karaskel.lua\")\n";
    } else {
        os << "include(\"utils.lua\")\n";
    }
    if (needRegex) {
        os << "local re = require(\"aegisub.re\")\n";
    }
    os << "\n";

    // Dual-host parameter declaration: reactive takari.params() in Takari + aegisub.dialog.display fallback in Aegisub
    if (!recipe.params.empty()) {
        os << "local _param_defs = {\n";
        for (const auto& p : recipe.params) {
            os << "    { id = " << luaEscapeString(p.id)
               << ", type = " << luaEscapeString(paramTypeLuaName(p.type))
               << ", label = " << luaEscapeString(p.label.empty() ? p.id : p.label);
            if (p.type == LuaParamType::Float || p.type == LuaParamType::Int) {
                os << ", min = " << fmtNum(p.minVal) << ", max = " << fmtNum(p.maxVal) << ", step = " << fmtNum(p.step);
            }
            if (!p.items.empty()) {
                os << ", items = { ";
                for (size_t k = 0; k < p.items.size(); ++k) {
                    if (k > 0) os << ", ";
                    os << luaEscapeString(p.items[k]);
                }
                os << " }";
            }
            os << ", default = ";
            switch (p.type) {
                case LuaParamType::Float: os << fmtNum(p.defaultValue.floatVal); break;
                case LuaParamType::Int:   os << p.defaultValue.intVal; break;
                case LuaParamType::Bool:  os << (p.defaultValue.boolVal ? "true" : "false"); break;
                case LuaParamType::Pos:   os << "{ x = " << fmtNum(p.defaultValue.posX) << ", y = " << fmtNum(p.defaultValue.posY) << " }"; break;
                default:                  os << luaEscapeString(p.defaultValue.stringVal); break;
            }
            os << " },\n";
        }
        os << "}\n";
        os << "local P = (takari and takari.params) and takari.params(_param_defs) or {}\n";
        os << "if not (takari and takari.params) then\n"
           << "    for _, d in ipairs(_param_defs) do P[d.id] = d.default end\n"
           << "end\n\n";
    } else {
        os << "local P = {}\n\n";
    }

    // Style upsert helper if needed
    bool hasStyleUpsert = false;
    for (const auto& b : recipe.blocks) {
        if (b.enabled && b.kind == PipelineBlockKind::StyleUpsert) {
            hasStyleUpsert = true;
            break;
        }
    }
    if (hasStyleUpsert) {
        os << "local function upsert_style(subs, def)\n"
           << "    for i = 1, #subs do\n"
           << "        local l = subs[i]\n"
           << "        if l.class == \"style\" and l.name == def.name then\n"
           << "            subs[i] = def\n"
           << "            return\n"
           << "        end\n"
           << "    end\n"
           << "    subs.append(def)\n"
           << "end\n\n";
    }

    os << "local function run_visual_recipe(subs, sel)\n";
    if (recipe.target.sourceMode == RecipeSourceMode::NonDestructiveEmitFx) {
        os << "    if takari and takari.cleanup_fx then\n"
           << "        local _, _remapped_sel = takari.cleanup_fx(subs, " << luaEscapeString(recipe.id) << ", sel)\n"
           << "        if _remapped_sel then sel = _remapped_sel end\n"
           << "    end\n";
    }
    if (needKaraskel) {
        os << "    local meta, styles = karaskel.collect_head(subs, "
           << (recipe.generateFurigana ? "true" : "false") << ")\n";
    }

    // Emit top-level StyleUpsert blocks before line iteration
    for (const auto& b : recipe.blocks) {
        if (b.enabled && b.kind == PipelineBlockKind::StyleUpsert) {
            emitPipelineBlocksLua(os, {b}, recipe, 1, false, false, false);
        }
    }

    // Build target line index list
    os << "    local _targets = {}\n";
    if (recipe.target.scope == RecipeTargetScope::SelectedLines) {
        os << "    for _, i in ipairs(sel) do _targets[#_targets + 1] = i end\n";
    } else {
        os << "    for i = 1, #subs do\n"
           << "        local l = subs[i]\n"
           << "        if l.class == \"dialogue\" then\n";
        switch (recipe.target.scope) {
            case RecipeTargetScope::ByStyle:
                os << "            if l.style == " << luaEscapeString(recipe.target.matchPattern) << " then _targets[#_targets + 1] = i end\n";
                break;
            case RecipeTargetScope::ByActor:
                os << "            if l.actor == " << luaEscapeString(recipe.target.matchPattern) << " then _targets[#_targets + 1] = i end\n";
                break;
            case RecipeTargetScope::ByEffect:
                os << "            if l.effect == " << luaEscapeString(recipe.target.matchPattern) << " then _targets[#_targets + 1] = i end\n";
                break;
            case RecipeTargetScope::ByRegex:
                os << "            if re.match(l.text, " << luaEscapeString(recipe.target.matchPattern) << ") then _targets[#_targets + 1] = i end\n";
                break;
            case RecipeTargetScope::AllLines:
            case RecipeTargetScope::SelectedLines:
                os << "            _targets[#_targets + 1] = i\n";
                break;
        }
        os << "        end\n"
           << "    end\n";
    }

    // Main per-line execution loop
    os << "    local _emitted = 0\n";
    os << "    for line_i, idx in ipairs(_targets) do\n";
    os << "        local line = subs[idx]\n";
    os << "        if line and line.class == \"dialogue\""
       << (recipe.target.skipComments ? " and not line.comment" : "") << " then\n";
    if (needKaraskel) {
        os << "            karaskel.preproc_line(subs, meta, styles, line)\n";
    }
    os << "            local line_dur = math.max(0, line.end_time - line.start_time)\n";
    os << "            local _before_emit = _emitted\n";

    // Emit non-StyleUpsert pipeline blocks
    std::vector<PipelineBlock> lineBlocks;
    for (const auto& b : recipe.blocks) {
        if (b.enabled && b.kind != PipelineBlockKind::StyleUpsert) {
            lineBlocks.push_back(b);
        }
    }
    emitPipelineBlocksLua(os, lineBlocks, recipe, 3, false, false, false);

    if (recipe.target.sourceMode == RecipeSourceMode::NonDestructiveEmitFx) {
        os << "            if _emitted > _before_emit then\n"
           << "                local _src = table.copy(line)\n"
           << "                if takari and takari.archive_source then takari.archive_source(_src, "
           << luaEscapeString(recipe.id) << ") else _src.comment = true end\n"
           << "                subs[idx] = _src\n"
           << "            end\n";
    }

    os << "        end\n";
    os << "    end\n";
    os << "    aegisub.set_undo_point(" << luaEscapeString("Lua Visual FX: " + recipe.name) << ")\n";
    os << "    aegisub.debug.out(\"Visual recipe '%s' emitted %d line(s).\", "
       << luaEscapeString(recipe.name) << ", _emitted)\n";
    os << "end\n\n";
    os << "aegisub.register_macro(script_name, script_description, run_visual_recipe)\n";

    std::string body = os.str();
    if (embedMetadata) {
        const std::string json = serializeVisualRecipeJson(recipe);
        const std::string b64 = base64Encode(json);
        const std::string hashHex = toHex64(fnv1a64(body));
        body += "\n";
        body += kRecipeMarkerPrefix;
        body += hashHex;
        body += ":";
        body += b64;
        body += kRecipeMarkerSuffix;
        body += "\n";
    }
    return body;
}

ExtractedRecipeResult extractVisualRecipeFromLua(std::string_view luaSource) {
    ExtractedRecipeResult out;
    const size_t pos = luaSource.rfind(kRecipeMarkerPrefix);
    if (pos == std::string_view::npos) {
        return out;
    }
    const size_t endPos = luaSource.find(kRecipeMarkerSuffix, pos + kRecipeMarkerPrefix.size());
    if (endPos == std::string_view::npos) {
        return out;
    }

    out.embeddedMetadataFound = true;
    const std::string_view payload = luaSource.substr(
        pos + kRecipeMarkerPrefix.size(),
        endPos - (pos + kRecipeMarkerPrefix.size())
    );
    const size_t colon = payload.find(':');
    if (colon == std::string_view::npos) {
        return out;
    }

    const std::string_view expectedHash = payload.substr(0, colon);
    const std::string_view b64 = payload.substr(colon + 1);
    const auto decoded = base64Decode(b64);
    if (!decoded) {
        return out;
    }

    out.recipe = deserializeVisualRecipeJson(*decoded);

    // Compute hash over the Lua code preceding the metadata marker
    std::string_view codeBody = luaSource.substr(0, pos);
    while (!codeBody.empty() && (codeBody.back() == '\n' || codeBody.back() == '\r')) {
        codeBody.remove_suffix(1);
    }
    std::string normalizedBody(codeBody);
    normalizedBody.push_back('\n');
    const std::string actualHash = toHex64(fnv1a64(normalizedBody));
    out.codeModifiedManually = (actualHash != expectedHash);
    return out;
}

std::vector<VisualLuaRecipe> builtinVisualRecipes() {
    std::vector<VisualLuaRecipe> recipes;

    // 1. Neon Dual-Layer Glow (works immediately on ANY plain or karaoke subtitle)
    {
        VisualLuaRecipe r;
        r.id = "visual_neon_glow_dual";
        r.name = "Neon Dual-Layer Glow (Any Subtitle)";
        r.description = "Works on any subtitle line: emits a soft blurred neon underlay + crisp foreground layer.";

        LuaParamDef pGlow{"glow", "Glow Color", "", "Appearance", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#3B8EEA";

        LuaParamDef pCore{"core", "Core Text Color", "", "Appearance", LuaParamType::Color, {}, 0, 0, 1, {}};
        pCore.defaultValue.type = LuaParamType::Color;
        pCore.defaultValue.stringVal = "#FFFFFF";

        LuaParamDef pBlur{"blur", "Glow Blur", "", "Appearance", LuaParamType::Float, {}, 0.5, 24.0, 0.5, {}};
        pBlur.defaultValue.type = LuaParamType::Float;
        pBlur.defaultValue.floatVal = 6.5;

        LuaParamDef pSpread{"spread", "Glow Border", "", "Appearance", LuaParamType::Float, {}, 1.0, 18.0, 0.5, {}};
        pSpread.defaultValue.type = LuaParamType::Float;
        pSpread.defaultValue.floatVal = 5.5;

        r.params = {pGlow, pCore, pBlur, pSpread};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock glowLayer;
        glowLayer.kind = PipelineBlockKind::EmitLayer;
        glowLayer.label = "Neon Glow Underlay";
        glowLayer.layerOffset = ExprField::literal("0");

        LayerAction glowApp;
        glowApp.kind = LayerActionKind::Appearance;
        glowApp.title = "Soft Neon Aura";
        glowApp.primaryColor = ExprField::expr("P.glow");
        glowApp.outlineColor = ExprField::expr("P.glow");
        glowApp.border = ExprField::expr("P.spread");
        glowApp.shadow = ExprField::literal("0");
        glowApp.blur = ExprField::expr("P.blur");
        glowApp.alpha = ExprField::literal("90");
        glowApp.fadeIn = ExprField::literal("140");
        glowApp.fadeOut = ExprField::literal("140");
        glowLayer.actions = {glowApp};

        PipelineBlock coreLayer;
        coreLayer.kind = PipelineBlockKind::EmitLayer;
        coreLayer.label = "Crisp Foreground";
        coreLayer.layerOffset = ExprField::literal("1");

        LayerAction coreApp;
        coreApp.kind = LayerActionKind::Appearance;
        coreApp.title = "Sharp Core Text";
        coreApp.primaryColor = ExprField::expr("P.core");
        coreApp.outlineColor = ExprField::expr("P.glow");
        coreApp.border = ExprField::literal("1.8");
        coreApp.shadow = ExprField::literal("0");
        coreApp.blur = ExprField::literal("0.6");
        coreApp.fadeIn = ExprField::literal("140");
        coreApp.fadeOut = ExprField::literal("140");
        coreLayer.actions = {coreApp};

        r.blocks = {glowLayer, coreLayer};
        recipes.push_back(std::move(r));
    }

    // 2. Cinematic Slide & Pop Title (works immediately on ANY subtitle line)
    {
        VisualLuaRecipe r;
        r.id = "visual_cinematic_pop";
        r.name = "Cinematic Slide & Pop (Any Subtitle)";
        r.description = "Smooth fade + overshoot scale pop entrance on any selected subtitle line.";

        LuaParamDef pPeak{"peak_scale", "Pop Peak (%)", "", "Motion", LuaParamType::Float, {}, 100, 150, 1, {}};
        pPeak.defaultValue.type = LuaParamType::Float;
        pPeak.defaultValue.floatVal = 110.0;

        LuaParamDef pFade{"fade_ms", "Fade In/Out (ms)", "", "Motion", LuaParamType::Int, {}, 0, 1000, 10, {}};
        pFade.defaultValue.type = LuaParamType::Int;
        pFade.defaultValue.intVal = 160;

        r.params = {pPeak, pFade};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock mainLayer;
        mainLayer.kind = PipelineBlockKind::EmitLayer;
        mainLayer.label = "Pop-In Title Layer";
        mainLayer.layerOffset = ExprField::literal("1");

        LayerAction initTf;
        initTf.kind = LayerActionKind::Transform;
        initTf.title = "Start Scale (82%)";
        initTf.scaleX = ExprField::literal("82");
        initTf.scaleY = ExprField::literal("82");

        LayerAction fadeApp;
        fadeApp.kind = LayerActionKind::Appearance;
        fadeApp.title = "Smooth Fade & Soft Edge";
        fadeApp.blur = ExprField::literal("0.8");
        fadeApp.fadeIn = ExprField::expr("P.fade_ms");
        fadeApp.fadeOut = ExprField::expr("P.fade_ms");

        LayerAction popUp;
        popUp.kind = LayerActionKind::AnimateT;
        popUp.title = "Overshoot Pop";
        popUp.t1 = ExprField::literal("0");
        popUp.t2 = ExprField::literal("150");
        popUp.easingId = "ease_out";
        popUp.scaleX = ExprField::expr("P.peak_scale");
        popUp.scaleY = ExprField::expr("P.peak_scale");

        LayerAction settle;
        settle.kind = LayerActionKind::AnimateT;
        settle.title = "Settle to 100%";
        settle.t1 = ExprField::literal("150");
        settle.t2 = ExprField::literal("300");
        settle.easingId = "ease_in";
        settle.scaleX = ExprField::literal("100");
        settle.scaleY = ExprField::literal("100");

        mainLayer.actions = {initTf, fadeApp, popUp, settle};
        r.blocks = {mainLayer};
        recipes.push_back(std::move(r));
    }

    // 3. Karaskel Syllable Pop + Vector Sparkle Particles
    {
        VisualLuaRecipe r;
        r.id = "visual_syl_sparkle_pop";
        r.name = "Syllable Pop + Vector Sparkles";
        r.category = "karaoke";
        r.description = "Nested per-syllable highlight with eased scale pop and orbiting \\p1 sparkle particles.";

        LuaParamDef pAccent{"accent", "Highlight Color", "", "Style", LuaParamType::Color, {}, 0, 0, 1, {}};
        pAccent.defaultValue.type = LuaParamType::Color;
        pAccent.defaultValue.stringVal = "#FFC248";

        LuaParamDef pGlow{"glow", "Glow Color", "", "Style", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#3B8EEA";

        LuaParamDef pPop{"pop_scale", "Pop Scale (%)", "", "Motion", LuaParamType::Float, {}, 100, 180, 1, {}};
        pPop.defaultValue.type = LuaParamType::Float;
        pPop.defaultValue.floatVal = 124.0;

        LuaParamDef pCount{"particles", "Sparkles / Syl", "", "Particles", LuaParamType::Int, {}, 0, 16, 1, {}};
        pCount.defaultValue.type = LuaParamType::Int;
        pCount.defaultValue.intVal = 4;

        r.params = {pAccent, pGlow, pPop, pCount};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock sylLoop;
        sylLoop.kind = PipelineBlockKind::ForEachSyllable;
        sylLoop.label = "For Each Syllable";

        PipelineBlock nonBlank;
        nonBlank.kind = PipelineBlockKind::IfCondition;
        nonBlank.label = "Skip Whitespace Syllables";
        nonBlank.conditionExpr = "syl_text:match(\"%S\") ~= nil";

        PipelineBlock lyricLayer;
        lyricLayer.kind = PipelineBlockKind::EmitLayer;
        lyricLayer.label = "Main Syllable Pop";
        lyricLayer.layerOffset = ExprField::literal("2");

        LayerAction tf;
        tf.kind = LayerActionKind::Transform;
        tf.title = "Position Center";
        tf.alignment = ExprField::literal("5");
        tf.posX = ExprField::expr("syl_x");
        tf.posY = ExprField::expr("syl_y");

        LayerAction app;
        app.kind = LayerActionKind::Appearance;
        app.title = "Base Glow & Fade";
        app.outlineColor = ExprField::expr("P.glow");
        app.blur = ExprField::literal("0.8");
        app.fadeIn = ExprField::literal("140");
        app.fadeOut = ExprField::literal("160");

        LayerAction animPop;
        animPop.kind = LayerActionKind::AnimateT;
        animPop.title = "Active Highlight Pop";
        animPop.t1 = ExprField::expr("syl_start");
        animPop.t2 = ExprField::expr("syl_start + math.max(40, syl_dur * 0.45)");
        animPop.easingId = "ease_out";
        animPop.primaryColor = ExprField::expr("P.accent");
        animPop.scaleX = ExprField::expr("P.pop_scale");
        animPop.scaleY = ExprField::expr("P.pop_scale");
        animPop.blur = ExprField::literal("3.0");

        LayerAction animSettle;
        animSettle.kind = LayerActionKind::AnimateT;
        animSettle.title = "Settle Back";
        animSettle.t1 = ExprField::expr("syl_start + math.max(40, syl_dur * 0.45)");
        animSettle.t2 = ExprField::expr("syl_end");
        animSettle.easingId = "ease_in";
        animSettle.scaleX = ExprField::literal("100");
        animSettle.scaleY = ExprField::literal("100");
        animSettle.blur = ExprField::literal("0.8");

        lyricLayer.actions = {tf, app, animPop, animSettle};

        // Nested RepeatN block spawning \p1 vector sparkle particles
        PipelineBlock repeatPart;
        repeatPart.kind = PipelineBlockKind::RepeatN;
        repeatPart.label = "Spawn Sparkle Particles";
        repeatPart.varName = "j";
        repeatPart.countExpr = ExprField::expr("P.particles");

        PipelineBlock angVar;
        angVar.kind = PipelineBlockKind::SetVariable;
        angVar.label = "Particle Angle";
        angVar.varName = "ang";
        angVar.valueExpr = ExprField::expr("(j / math.max(1, j_n)) * math.pi * 2 + syl_i * 0.7");

        PipelineBlock partLayer;
        partLayer.kind = PipelineBlockKind::EmitLayer;
        partLayer.label = "Sparkle Particle (\\p1)";
        partLayer.layerOffset = ExprField::literal("3");
        partLayer.startTimeExpr = ExprField::expr("line.start_time + syl_start");
        partLayer.endTimeExpr = ExprField::expr("line.start_time + math.max(syl_end + 220, syl_start + 380)");

        LayerAction pMove;
        pMove.kind = LayerActionKind::Transform;
        pMove.title = "Radial Drift Move";
        pMove.alignment = ExprField::literal("5");
        pMove.useMove = true;
        pMove.posX = ExprField::expr("syl_x");
        pMove.posY = ExprField::expr("syl_y");
        pMove.moveX2 = ExprField::expr("syl_x + math.cos(ang) * 32");
        pMove.moveY2 = ExprField::expr("syl_y + math.sin(ang) * 24 - 12");

        LayerAction pApp;
        pApp.kind = LayerActionKind::Appearance;
        pApp.title = "Sparkle Glow";
        pApp.primaryColor = ExprField::expr("P.accent");
        pApp.border = ExprField::literal("0");
        pApp.shadow = ExprField::literal("0");
        pApp.blur = ExprField::literal("1.5");
        pApp.fadeIn = ExprField::literal("40");
        pApp.fadeOut = ExprField::literal("200");

        LayerAction pVec;
        pVec.kind = LayerActionKind::ClipVector;
        pVec.title = "Vector Sparkle Shape";
        pVec.isVectorShape = true;
        pVec.vectorShapeKind = "sparkle";
        pVec.vectorRadius = ExprField::literal("7");

        partLayer.actions = {pMove, pApp, pVec};
        repeatPart.children = {angVar, partLayer};

        nonBlank.children = {lyricLayer, repeatPart};
        sylLoop.children = {nonBlank};
        r.blocks = {sylLoop};
        recipes.push_back(std::move(r));
    }

    // 2. Per-Character Sine Wave Entrance
    {
        VisualLuaRecipe r;
        r.id = "visual_char_wave";
        r.name = "Per-Character Wave Reveal";
        r.description = "Splits each line into UTF-8 characters with staggered sine-wave entrance and scale pop.";

        LuaParamDef pAmp{"wave_amp", "Wave Height (px)", "", "Motion", LuaParamType::Float, {}, 0, 80, 1, {}};
        pAmp.defaultValue.type = LuaParamType::Float;
        pAmp.defaultValue.floatVal = 14.0;

        LuaParamDef pStagger{"stagger_ms", "Char Stagger (ms)", "", "Timing", LuaParamType::Int, {}, 0, 150, 5, {}};
        pStagger.defaultValue.type = LuaParamType::Int;
        pStagger.defaultValue.intVal = 35;

        r.params = {pAmp, pStagger};

        PipelineBlock charLoop;
        charLoop.kind = PipelineBlockKind::ForEachChar;
        charLoop.label = "For Each Character";

        PipelineBlock skipSp;
        skipSp.kind = PipelineBlockKind::IfCondition;
        skipSp.label = "Skip Spaces";
        skipSp.conditionExpr = "ch:match(\"%S\") ~= nil";

        PipelineBlock charLayer;
        charLayer.kind = PipelineBlockKind::EmitLayer;
        charLayer.label = "Animated Character";
        charLayer.layerOffset = ExprField::literal("1");

        LayerAction moveAct;
        moveAct.kind = LayerActionKind::Transform;
        moveAct.title = "Wave Drop-In";
        moveAct.alignment = ExprField::literal("5");
        moveAct.useMove = true;
        moveAct.posX = ExprField::expr("char_x");
        moveAct.posY = ExprField::expr("char_y - P.wave_amp - math.sin(char_i * 0.7) * 6");
        moveAct.moveX2 = ExprField::expr("char_x");
        moveAct.moveY2 = ExprField::expr("char_y");
        moveAct.moveT1 = ExprField::expr("(char_i - 1) * P.stagger_ms");
        moveAct.moveT2 = ExprField::expr("(char_i - 1) * P.stagger_ms + 220");

        LayerAction fadeAct;
        fadeAct.kind = LayerActionKind::Appearance;
        fadeAct.title = "Soft Fade";
        fadeAct.fadeIn = ExprField::literal("160");
        fadeAct.fadeOut = ExprField::literal("160");
        fadeAct.blur = ExprField::literal("0.6");

        charLayer.actions = {moveAct, fadeAct};
        skipSp.children = {charLayer};
        charLoop.children = {skipSp};
        r.blocks = {charLoop};
        recipes.push_back(std::move(r));
    }

    // 3. Frame-by-Frame Kinetic Shake / Glitch
    {
        VisualLuaRecipe r;
        r.id = "visual_frame_shake";
        r.name = "Frame-by-Frame Kinetic Shake";
        r.description = "Slices lines into 42ms frame steps with deterministic high-frequency camera shake.";

        LuaParamDef pAmp{"shake_px", "Shake Radius (px)", "", "Motion", LuaParamType::Float, {}, 1, 40, 0.5, {}};
        pAmp.defaultValue.type = LuaParamType::Float;
        pAmp.defaultValue.floatVal = 6.0;

        r.params = {pAmp};

        PipelineBlock frameLoop;
        frameLoop.kind = PipelineBlockKind::ForEachFrameStep;
        frameLoop.label = "Frame Step (24fps / 42ms)";
        frameLoop.stepMsExpr = ExprField::literal("42");

        PipelineBlock layer;
        layer.kind = PipelineBlockKind::EmitLayer;
        layer.label = "Shaken Frame Slice";
        layer.layerOffset = ExprField::literal("1");

        LayerAction tf;
        tf.kind = LayerActionKind::Transform;
        tf.title = "Deterministic Shake Offset";
        tf.alignment = ExprField::literal("5");
        tf.posX = ExprField::expr("play_res_x * 0.5 + math.sin(frame_i * 19.3) * P.shake_px * (1 - frame_t)");
        tf.posY = ExprField::expr("play_res_y * 0.85 + math.cos(frame_i * 27.1) * P.shake_px * (1 - frame_t)");

        layer.actions = {tf};
        frameLoop.children = {layer};
        r.blocks = {frameLoop};
        recipes.push_back(std::move(r));
    }

    // 6. Smooth Glow Sweep (Karaoke)
    {
        VisualLuaRecipe r;
        r.id = "visual_smooth_glow_sweep";
        r.name = "Smooth Glow Sweep (Karaoke)";
        r.category = "karaoke";
        r.description = "2-layer soft outer glow underlay + crisp foreground preserving smooth \\kf karaoke sweep.";

        LuaParamDef pHi{"highlight", "Highlight Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pHi.defaultValue.type = LuaParamType::Color;
        pHi.defaultValue.stringVal = "#FFC248";

        LuaParamDef pBase{"base", "Base Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pBase.defaultValue.type = LuaParamType::Color;
        pBase.defaultValue.stringVal = "#F0F4FF";

        LuaParamDef pGlow{"glow", "Glow Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#48A8FF";

        LuaParamDef pBlur{"blur", "Glow Blur", "", "Glow", LuaParamType::Float, {}, 0.5, 16.0, 0.5, {}};
        pBlur.defaultValue.type = LuaParamType::Float;
        pBlur.defaultValue.floatVal = 4.5;

        r.params = {pHi, pBase, pGlow, pBlur};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock glowLayer;
        glowLayer.kind = PipelineBlockKind::EmitLayer;
        glowLayer.label = "Glow Underlay (\\kf)";
        glowLayer.layerOffset = ExprField::literal("0");
        glowLayer.textExpr = ExprField::expr("line.text");
        LayerAction gApp;
        gApp.kind = LayerActionKind::Appearance;
        gApp.title = "Outer Glow";
        gApp.primaryColor = ExprField::expr("P.glow");
        gApp.secondaryColor = ExprField::expr("P.glow");
        gApp.outlineColor = ExprField::expr("P.glow");
        gApp.border = ExprField::literal("4.0");
        gApp.shadow = ExprField::literal("0");
        gApp.blur = ExprField::expr("P.blur");
        gApp.alpha = ExprField::literal("110");
        gApp.fadeIn = ExprField::literal("180");
        gApp.fadeOut = ExprField::literal("180");
        glowLayer.actions = {gApp};

        PipelineBlock fgLayer;
        fgLayer.kind = PipelineBlockKind::EmitLayer;
        fgLayer.label = "Foreground Sweep (\\kf)";
        fgLayer.layerOffset = ExprField::literal("1");
        fgLayer.textExpr = ExprField::expr("line.text");
        LayerAction fApp;
        fApp.kind = LayerActionKind::Appearance;
        fApp.title = "Crisp Foreground";
        fApp.primaryColor = ExprField::expr("P.highlight");
        fApp.secondaryColor = ExprField::expr("P.base");
        fApp.outlineColor = ExprField::expr("P.glow");
        fApp.border = ExprField::literal("1.8");
        fApp.shadow = ExprField::literal("0");
        fApp.blur = ExprField::literal("0.6");
        fApp.fadeIn = ExprField::literal("180");
        fApp.fadeOut = ExprField::literal("180");
        fgLayer.actions = {fApp};

        r.blocks = {glowLayer, fgLayer};
        recipes.push_back(std::move(r));
    }

    // 7. Float Drift OP/ED (Karaoke)
    {
        VisualLuaRecipe r;
        r.id = "visual_float_drift_oped";
        r.name = "Float Drift OP/ED (Per-Syllable)";
        r.category = "karaoke";
        r.description = "Staggered per-syllable floating entrance, active color glow, and soft upward drift.";

        LuaParamDef pHi{"highlight", "Active Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pHi.defaultValue.type = LuaParamType::Color;
        pHi.defaultValue.stringVal = "#FFCF5A";

        LuaParamDef pGlow{"glow", "Outline Glow", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#3B8EEA";

        LuaParamDef pDrift{"drift_px", "Float Distance (px)", "", "Motion", LuaParamType::Float, {}, 4, 60, 1, {}};
        pDrift.defaultValue.type = LuaParamType::Float;
        pDrift.defaultValue.floatVal = 16.0;

        r.params = {pHi, pGlow, pDrift};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock sylLoop;
        sylLoop.kind = PipelineBlockKind::ForEachSyllable;
        sylLoop.label = "For Each Syllable";

        PipelineBlock skipBlank;
        skipBlank.kind = PipelineBlockKind::IfCondition;
        skipBlank.label = "Skip Blank Syllables";
        skipBlank.conditionExpr = "syl_text:match(\"%S\") ~= nil";

        PipelineBlock layer;
        layer.kind = PipelineBlockKind::EmitLayer;
        layer.label = "Floating Syllable";
        layer.layerOffset = ExprField::literal("1");

        LayerAction moveIn;
        moveIn.kind = LayerActionKind::Transform;
        moveIn.title = "Float Upward Entrance";
        moveIn.alignment = ExprField::literal("5");
        moveIn.useMove = true;
        moveIn.posX = ExprField::expr("syl_x");
        moveIn.posY = ExprField::expr("syl_y + P.drift_px");
        moveIn.moveX2 = ExprField::expr("syl_x");
        moveIn.moveY2 = ExprField::expr("syl_y");
        moveIn.moveT1 = ExprField::expr("math.max(0, syl_start - 260)");
        moveIn.moveT2 = ExprField::expr("syl_start");

        LayerAction app;
        app.kind = LayerActionKind::Appearance;
        app.title = "Base Style & Fade";
        app.outlineColor = ExprField::expr("P.glow");
        app.blur = ExprField::literal("1.0");
        app.fadeIn = ExprField::literal("180");
        app.fadeOut = ExprField::literal("200");

        LayerAction hiAnim;
        hiAnim.kind = LayerActionKind::AnimateT;
        hiAnim.title = "Active Color Bloom";
        hiAnim.t1 = ExprField::expr("syl_start");
        hiAnim.t2 = ExprField::expr("math.max(syl_start + 40, syl_end)");
        hiAnim.easingId = "ease_out";
        hiAnim.primaryColor = ExprField::expr("P.highlight");
        hiAnim.blur = ExprField::literal("2.6");

        layer.actions = {moveIn, app, hiAnim};
        skipBlank.children = {layer};
        sylLoop.children = {skipBlank};
        r.blocks = {sylLoop};
        recipes.push_back(std::move(r));
    }

    // 8. Clip-Wipe Progress Highlight (Karaoke)
    {
        VisualLuaRecipe r;
        r.id = "visual_clip_wipe_highlight";
        r.name = "Clip-Wipe Progress Highlight";
        r.category = "karaoke";
        r.description = "Crisp base layer with an animated left-to-right \\clip reveal sweeping across each syllable.";

        LuaParamDef pHi{"highlight", "Wipe Fill Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pHi.defaultValue.type = LuaParamType::Color;
        pHi.defaultValue.stringVal = "#FFB224";

        LuaParamDef pGlow{"glow", "Wipe Glow Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#FF6B35";

        r.params = {pHi, pGlow};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock sylLoop;
        sylLoop.kind = PipelineBlockKind::ForEachSyllable;
        sylLoop.label = "For Each Syllable";

        PipelineBlock skipBlank;
        skipBlank.kind = PipelineBlockKind::IfCondition;
        skipBlank.label = "Skip Spaces";
        skipBlank.conditionExpr = "syl_text:match(\"%S\") ~= nil";

        PipelineBlock baseLayer;
        baseLayer.kind = PipelineBlockKind::EmitLayer;
        baseLayer.label = "Unsung Base Syllable";
        baseLayer.layerOffset = ExprField::literal("0");
        LayerAction bTf;
        bTf.kind = LayerActionKind::Transform;
        bTf.alignment = ExprField::literal("5");
        bTf.posX = ExprField::expr("syl_x");
        bTf.posY = ExprField::expr("syl_y");
        LayerAction bApp;
        bApp.kind = LayerActionKind::Appearance;
        bApp.fadeIn = ExprField::literal("120");
        bApp.fadeOut = ExprField::literal("140");
        bApp.blur = ExprField::literal("0.6");
        baseLayer.actions = {bTf, bApp};

        PipelineBlock wipeLayer;
        wipeLayer.kind = PipelineBlockKind::EmitLayer;
        wipeLayer.label = "Clipped Highlight Overlay";
        wipeLayer.layerOffset = ExprField::literal("1");
        LayerAction wTf = bTf;
        LayerAction wApp;
        wApp.kind = LayerActionKind::Appearance;
        wApp.primaryColor = ExprField::expr("P.highlight");
        wApp.outlineColor = ExprField::expr("P.glow");
        wApp.blur = ExprField::literal("1.4");
        wApp.fadeIn = ExprField::literal("120");
        wApp.fadeOut = ExprField::literal("140");

        LayerAction wClip;
        wClip.kind = LayerActionKind::ClipVector;
        wClip.title = "Animated Syllable Clip Wipe";
        wClip.isVectorShape = false;
        wClip.clipX1 = ExprField::expr("syl_left - 8");
        wClip.clipY1 = ExprField::expr("line.top - 16");
        wClip.clipX2 = ExprField::expr("syl_left - 8");
        wClip.clipY2 = ExprField::expr("line.bottom + 16");
        wClip.animateClip = true;
        wClip.clipT1 = ExprField::expr("syl_start");
        wClip.clipT2 = ExprField::expr("math.max(syl_start + 20, syl_end)");
        wClip.clipEndX1 = ExprField::expr("syl_left - 8");
        wClip.clipEndY1 = ExprField::expr("line.top - 16");
        wClip.clipEndX2 = ExprField::expr("syl_right + 8");
        wClip.clipEndY2 = ExprField::expr("line.bottom + 16");

        wipeLayer.actions = {wTf, wApp, wClip};
        skipBlank.children = {baseLayer, wipeLayer};
        sylLoop.children = {skipBlank};
        r.blocks = {sylLoop};
        recipes.push_back(std::move(r));
    }

    // 9. Audio-Reactive Beat Glow (Karaoke + takari.audio.*)
    {
        VisualLuaRecipe r;
        r.id = "visual_audio_reactive_glow";
        r.name = "Audio-Reactive Beat Glow (MV)";
        r.category = "karaoke";
        r.description = "Uses takari.audio.band() to scale pop bounce and neon glow dynamically with song bass/beats.";

        LuaParamDef pHi{"accent", "Beat Accent", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pHi.defaultValue.type = LuaParamType::Color;
        pHi.defaultValue.stringVal = "#FF5EA8";

        LuaParamDef pGlow{"glow", "Beat Glow", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pGlow.defaultValue.type = LuaParamType::Color;
        pGlow.defaultValue.stringVal = "#48C6FF";

        LuaParamDef pReact{"reactivity", "Beat Reactivity", "", "Audio", LuaParamType::Float, {}, 0.0, 2.0, 0.1, {}};
        pReact.defaultValue.type = LuaParamType::Float;
        pReact.defaultValue.floatVal = 1.0;

        r.params = {pHi, pGlow, pReact};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock sylLoop;
        sylLoop.kind = PipelineBlockKind::ForEachSyllable;
        sylLoop.label = "For Each Syllable";

        PipelineBlock skipBlank;
        skipBlank.kind = PipelineBlockKind::IfCondition;
        skipBlank.label = "Skip Spaces";
        skipBlank.conditionExpr = "syl_text:match(\"%S\") ~= nil";

        PipelineBlock bassVar;
        bassVar.kind = PipelineBlockKind::SetVariable;
        bassVar.label = "Sample Bass Energy";
        bassVar.varName = "beat_e";
        bassVar.valueExpr = ExprField::expr(
            "(takari and takari.audio and takari.audio.available()) and "
            "takari.audio.band(line.start_time + syl_start, \"bass\") or 0.5"
        );

        PipelineBlock layer;
        layer.kind = PipelineBlockKind::EmitLayer;
        layer.label = "Audio-Reactive Syllable";
        layer.layerOffset = ExprField::literal("2");

        LayerAction tf;
        tf.kind = LayerActionKind::Transform;
        tf.alignment = ExprField::literal("5");
        tf.posX = ExprField::expr("syl_x");
        tf.posY = ExprField::expr("syl_y");

        LayerAction app;
        app.kind = LayerActionKind::Appearance;
        app.outlineColor = ExprField::expr("P.glow");
        app.blur = ExprField::literal("0.9");
        app.fadeIn = ExprField::literal("140");
        app.fadeOut = ExprField::literal("160");

        LayerAction beatPop;
        beatPop.kind = LayerActionKind::AnimateT;
        beatPop.title = "Beat-Scaled Pop";
        beatPop.t1 = ExprField::expr("syl_start");
        beatPop.t2 = ExprField::expr("syl_start + math.max(35, syl_dur * 0.4)");
        beatPop.easingId = "ease_out";
        beatPop.primaryColor = ExprField::expr("P.accent");
        beatPop.scaleX = ExprField::expr("108 + beat_e * 26 * P.reactivity");
        beatPop.scaleY = ExprField::expr("108 + beat_e * 26 * P.reactivity");
        beatPop.blur = ExprField::expr("1.2 + beat_e * 4.5 * P.reactivity");

        LayerAction settle;
        settle.kind = LayerActionKind::AnimateT;
        settle.title = "Settle Back";
        settle.t1 = ExprField::expr("syl_start + math.max(35, syl_dur * 0.4)");
        settle.t2 = ExprField::expr("math.max(syl_start + 70, syl_end)");
        settle.easingId = "ease_in";
        settle.scaleX = ExprField::literal("100");
        settle.scaleY = ExprField::literal("100");
        settle.blur = ExprField::literal("0.9");

        layer.actions = {tf, app, beatPop, settle};
        skipBlank.children = {bassVar, layer};
        sylLoop.children = {skipBlank};
        r.blocks = {sylLoop};
        recipes.push_back(std::move(r));
    }

    // 10. Active Word Pop Caption (Word Sync / YouTube / Reels / Shorts)
    {
        VisualLuaRecipe r;
        r.id = "visual_active_word_pop";
        r.name = "Active Word Pop Caption (Reels / Shorts)";
        r.category = "word-fx";
        r.description = "Modern YouTube/Reels/Shorts caption highlight: active timed word pops boldly in accent color.";

        LuaParamDef pAccent{"accent", "Active Word Color", "", "Colors", LuaParamType::Color, {}, 0, 0, 1, {}};
        pAccent.defaultValue.type = LuaParamType::Color;
        pAccent.defaultValue.stringVal = "#FFE138";

        LuaParamDef pPop{"pop_scale", "Active Pop (%)", "", "Motion", LuaParamType::Float, {}, 100, 150, 1, {}};
        pPop.defaultValue.type = LuaParamType::Float;
        pPop.defaultValue.floatVal = 116.0;

        r.params = {pAccent, pPop};
        r.target.scope = RecipeTargetScope::SelectedLines;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock sylLoop;
        sylLoop.kind = PipelineBlockKind::ForEachSyllable;
        sylLoop.label = "For Each Timed Word";

        PipelineBlock skipBlank;
        skipBlank.kind = PipelineBlockKind::IfCondition;
        skipBlank.label = "Skip Spaces";
        skipBlank.conditionExpr = "syl_text:match(\"%S\") ~= nil";

        PipelineBlock layer;
        layer.kind = PipelineBlockKind::EmitLayer;
        layer.label = "Caption Word";
        layer.layerOffset = ExprField::literal("1");

        LayerAction tf;
        tf.kind = LayerActionKind::Transform;
        tf.alignment = ExprField::literal("5");
        tf.posX = ExprField::expr("syl_x");
        tf.posY = ExprField::expr("syl_y");

        LayerAction app;
        app.kind = LayerActionKind::Appearance;
        app.border = ExprField::literal("3.2");
        app.shadow = ExprField::literal("1.5");
        app.blur = ExprField::literal("0.5");
        app.fadeIn = ExprField::literal("60");
        app.fadeOut = ExprField::literal("80");

        LayerAction popIn;
        popIn.kind = LayerActionKind::AnimateT;
        popIn.title = "Word Active Pop";
        popIn.t1 = ExprField::expr("syl_start");
        popIn.t2 = ExprField::expr("syl_start + math.min(90, math.max(20, syl_dur * 0.4))");
        popIn.easingId = "ease_out";
        popIn.primaryColor = ExprField::expr("P.accent");
        popIn.scaleX = ExprField::expr("P.pop_scale");
        popIn.scaleY = ExprField::expr("P.pop_scale");

        LayerAction popOut;
        popOut.kind = LayerActionKind::AnimateT;
        popOut.title = "Word Settle";
        popOut.t1 = ExprField::expr("math.max(syl_start + 30, syl_end - 40)");
        popOut.t2 = ExprField::expr("math.max(syl_start + 50, syl_end)");
        popOut.easingId = "ease_in";
        popOut.scaleX = ExprField::literal("100");
        popOut.scaleY = ExprField::literal("100");

        layer.actions = {tf, app, popIn, popOut};
        skipBlank.children = {layer};
        sylLoop.children = {skipBlank};
        r.blocks = {sylLoop};
        recipes.push_back(std::move(r));
    }

    return recipes;
}

} // namespace aegicut::automation
