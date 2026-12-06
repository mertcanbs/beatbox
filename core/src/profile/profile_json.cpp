#include "profile/profile_impl.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <optional>

namespace beatbox {

namespace {

void appendFloat(std::string& out, float v) {
    char buf[32];
    const int n = std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(std::isfinite(v) ? v : 0.0f));
    // snprintf follows the C locale's decimal point; JSON needs '.'.
    for (int i = 0; i < n; ++i)
        out += buf[i] == ',' ? '.' : buf[i];
}

void appendInt(std::string& out, std::uint64_t v) {
    char buf[24];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    out.append(buf, r.ptr);
}

// Strict reader for the profile's fixed shape. Any syntax error fails the whole
// document; unknown keys are skipped. Recursion is bounded so hostile nesting cannot overflow the stack.
class Reader {
public:
    explicit Reader(std::string_view text) : p(text.data()), end(text.data() + text.size()) {}

    bool atEnd() {
        ws();
        return p == end;
    }

    bool string(std::string& out) {
        out.clear();
        if (!take('"'))
            return false;
        while (p != end) {
            const char c = *p++;
            if (c == '"')
                return true;
            if (static_cast<unsigned char>(c) < 0x20)
                return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p == end)
                return false;
            switch (*p++) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u':
                // Our keys are ASCII; keep \u escapes as a placeholder rather than decoding.
                for (int i = 0; i < 4; ++i, ++p)
                    if (p == end || !std::isxdigit(static_cast<unsigned char>(*p)))
                        return false;
                out += '?';
                break;
            default:
                return false;
            }
        }
        return false;
    }

    // JSON number grammar; value computed from an integer mantissa and a power of ten, independent of locale.
    bool number(double& out) {
        ws();
        const bool negative = p != end && *p == '-';
        if (negative)
            ++p;
        if (p == end || !isDigit(*p))
            return false;
        std::uint64_t mantissa = 0;
        int digits = 0;
        long exponent = 0;
        const auto digit = [&](bool fraction) {
            if (digits < 19) {
                mantissa = mantissa * 10 + static_cast<std::uint64_t>(*p - '0');
                if (mantissa)
                    ++digits;
                if (fraction)
                    --exponent;
            } else if (!fraction) {
                ++exponent;
            }
            ++p;
        };
        if (*p == '0')
            ++p;
        else
            while (p != end && isDigit(*p))
                digit(false);
        if (p != end && *p == '.') {
            ++p;
            if (p == end || !isDigit(*p))
                return false;
            while (p != end && isDigit(*p))
                digit(true);
        }
        if (p != end && (*p == 'e' || *p == 'E')) {
            ++p;
            const bool negativeExponent = p != end && *p == '-';
            if (p != end && (*p == '+' || *p == '-'))
                ++p;
            if (p == end || !isDigit(*p))
                return false;
            long e = 0;
            while (p != end && isDigit(*p)) {
                e = std::min(e * 10 + (*p - '0'), 100000L);
                ++p;
            }
            exponent += negativeExponent ? -e : e;
        }
        static constexpr double kPow10[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                            1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
        double v = static_cast<double>(mantissa);
        if (mantissa == 0)
            v = 0;
        else if (exponent >= 0 && exponent <= 22)
            v *= kPow10[exponent];
        else if (exponent < 0 && exponent >= -22)
            v /= kPow10[-exponent];
        else
            v *= std::pow(10.0, static_cast<double>(exponent));
        out = negative ? -v : v;
        return true;
    }

    // Calls onKey(key) with the reader positioned at the value; onKey must consume it.
    template <class F> bool object(F&& onKey) {
        if (!enter('{'))
            return false;
        if (take('}'))
            return leave();
        std::string key;
        do {
            if (!string(key) || !take(':') || !onKey(key))
                return false;
        } while (take(','));
        return take('}') && leave();
    }

    template <class F> bool array(F&& onItem) {
        if (!enter('['))
            return false;
        if (take(']'))
            return leave();
        do {
            if (!onItem())
                return false;
        } while (take(','));
        return take(']') && leave();
    }

    bool skip() {
        ws();
        if (p == end)
            return false;
        switch (*p) {
        case '{':
            return object([this](const std::string&) { return skip(); });
        case '[':
            return array([this] { return skip(); });
        case '"': {
            std::string s;
            return string(s);
        }
        case 't':
            return literal("true");
        case 'f':
            return literal("false");
        case 'n':
            return literal("null");
        default: {
            double v;
            return number(v);
        }
        }
    }

private:
    static constexpr int kMaxDepth = 32;

    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    void ws() {
        while (p != end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
            ++p;
    }

    bool take(char c) {
        ws();
        if (p == end || *p != c)
            return false;
        ++p;
        return true;
    }

    bool enter(char c) { return ++depth <= kMaxDepth && take(c); }

    bool leave() {
        --depth;
        return true;
    }

    bool literal(std::string_view word) {
        if (static_cast<size_t>(end - p) < word.size() || std::string_view(p, word.size()) != word)
            return false;
        p += word.size();
        return true;
    }

    const char* p;
    const char* end;
    int depth = 0;
};

bool readFloat(Reader& r, float& out) {
    double v;
    if (!r.number(v))
        return false;
    out = static_cast<float>(v);
    return true;
}

bool readDescriptor(Reader& r, Descriptor& d) {
    return r.object([&](const std::string& key) {
        if (key == "bands") {
            size_t i = 0;
            return r.array([&] {
                float v = 0;
                if (!readFloat(r, v))
                    return false;
                if (i < d.bands.size())
                    d.bands[i] = v;
                ++i;
                return true;
            });
        }
        for (const auto& field : kDescriptorFields)
            if (key == field.name)
                return readFloat(r, d.*field.member);
        return r.skip();
    });
}

// Syntax errors fail the document; an entry with an unknown drum or out-of-range values is dropped on its own.
bool readEntry(Reader& r, std::vector<ProfileEntry>& entries) {
    ProfileEntry e;
    std::optional<Drum> drum;
    double stamp = -1;
    std::string name;
    const bool ok = r.object([&](const std::string& key) {
        if (key == "drum") {
            if (!r.string(name))
                return false;
            const auto it = std::find(std::begin(kDrumNames), std::end(kDrumNames), name);
            if (it != std::end(kDrumNames))
                drum = static_cast<Drum>(it - std::begin(kDrumNames));
            return true;
        }
        if (key == "weight")
            return readFloat(r, e.weight);
        if (key == "stamp")
            return r.number(stamp);
        if (key == "voice")
            return readDescriptor(r, e.voice);
        return r.skip();
    });
    if (!ok)
        return false;
    // 2^53: largest stamp a double holds exactly.
    if (drum && e.weight >= kMinWeight && std::isfinite(e.weight) && stamp >= 0 && stamp <= 9007199254740992.0
        && isFinite(e.voice)) {
        e.drum = *drum;
        e.weight = std::min(e.weight, kMaxWeight);
        e.stamp = static_cast<std::uint64_t>(stamp);
        entries.push_back(e);
    }
    return true;
}

}

std::string Profile::toJson() const {
    std::string out;
    const size_t n = impl ? impl->entries.size() : 0;
    out.reserve(32 + n * 480);
    out += "{\"version\":";
    appendInt(out, kProfileVersion);
    out += ",\"entries\":[";
    for (size_t i = 0; i < n; ++i) {
        const auto& e = impl->entries[i];
        if (i)
            out += ',';
        out += "\n{\"drum\":\"";
        out += kDrumNames[static_cast<size_t>(e.drum)];
        out += "\",\"weight\":";
        appendFloat(out, e.weight);
        out += ",\"stamp\":";
        appendInt(out, e.stamp);
        out += ",\"voice\":{";
        for (const auto& field : kDescriptorFields) {
            out += '"';
            out += field.name;
            out += "\":";
            appendFloat(out, e.voice.*field.member);
            out += ',';
        }
        out += "\"bands\":[";
        for (size_t b = 0; b < e.voice.bands.size(); ++b) {
            if (b)
                out += ',';
            appendFloat(out, e.voice.bands[b]);
        }
        out += "]}}";
    }
    out += "]}\n";
    return out;
}

Profile Profile::fromJson(std::string_view json) {
    Reader r(json);
    double version = 0;
    std::vector<ProfileEntry> entries;
    const bool ok = r.object([&](const std::string& key) {
        if (key == "version")
            return r.number(version);
        if (key == "entries") {
            entries.clear();
            return r.array([&] { return readEntry(r, entries); });
        }
        return r.skip();
    });
    Profile profile;
    if (!ok || !r.atEnd() || version != kProfileVersion || entries.empty())
        return profile;
    profile.impl = std::make_unique<Impl>();
    profile.impl->clock = std::max_element(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                              return a.stamp < b.stamp;
                          })->stamp;
    profile.impl->entries = std::move(entries);
    profile.impl->evictToCap();
    return profile;
}

}
