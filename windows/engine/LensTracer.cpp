#include "LensTracer.h"

#include <QByteArray>
#include <QCryptographicHash>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <tuple>

// Every expression below keeps the Python generator's operations and their
// order (Python evaluates left to right, as written), so the doubles come out
// bit for bit the same. Do not simplify an expression here without making the
// same change in tools/optics/generate.py: x*v is not 0+x*v when x*v is -0.

namespace lenstrace {

// ---------------------------------------------------------------- JSON

Json::Json() = default;
Json::~Json() = default;
Json::Json(const Json &) = default;
Json::Json(Json &&) noexcept = default;
Json &Json::operator=(const Json &) = default;
Json &Json::operator=(Json &&) noexcept = default;

Json Json::fromInt(long long v) { Json j; j.kind = Int; j.integer = v; return j; }
Json Json::fromFloat(double v) { Json j; j.kind = Float; j.number = v; return j; }
Json Json::fromString(std::string v) { Json j; j.kind = String; j.text = std::move(v); return j; }
Json Json::array() { Json j; j.kind = Array; return j; }
Json Json::object() { Json j; j.kind = Object; return j; }

const Json *Json::find(std::string_view key) const
{
    for (const auto &member : members)
        if (member.first == key) return &member.second;
    return nullptr;
}

const Json &Json::at(std::string_view key) const
{
    if (const Json *value = find(key)) return *value;
    throw std::runtime_error("design lacks '" + std::string(key) + "'");
}

void Json::set(const std::string &key, Json value)
{
    for (auto &member : members)
        if (member.first == key) { member.second = std::move(value); return; }
    members.emplace_back(key, std::move(value));
}

bool Json::truthy() const
{
    switch (kind) {
    case Null: return false;
    case Bool: return boolean;
    case Int: return integer != 0;
    case Float: return number != 0;
    case String: return !text.empty();
    case Array: return !items.empty();
    case Object: return !members.empty();
    }
    return false;
}

namespace {
struct Reader {
    std::string_view s;
    size_t i = 0;
    [[noreturn]] void fail(const char *why) const
    {
        throw std::runtime_error(std::string("designs JSON: ") + why + " at byte " + std::to_string(i));
    }
    void space() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool literal(std::string_view word)
    {
        if (s.substr(i, word.size()) != word) return false;
        i += word.size();
        return true;
    }
    static void utf8(std::string &out, unsigned code)
    {
        if (code < 0x80) out += char(code);
        else if (code < 0x800) { out += char(0xC0 | (code >> 6)); out += char(0x80 | (code & 0x3F)); }
        else if (code < 0x10000) {
            out += char(0xE0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
        } else {
            out += char(0xF0 | (code >> 18)); out += char(0x80 | ((code >> 12) & 0x3F));
            out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
        }
    }
    unsigned hex4()
    {
        if (i + 4 > s.size()) fail("short \\u escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }
    std::string string()
    {
        if (s[i] != '"') fail("expected a string");
        ++i;
        std::string out;
        while (true) {
            if (i >= s.size()) fail("unterminated string");
            const char c = s[i++];
            if (c == '"') return out;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) fail("unterminated escape");
            const char e = s[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned code = hex4();
                if (code >= 0xD800 && code < 0xDC00 && s.substr(i, 2) == "\\u") {
                    const size_t back = i;
                    i += 2;
                    const unsigned low = hex4();
                    if (low >= 0xDC00 && low < 0xE000) code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    else i = back;
                }
                utf8(out, code);
                break;
            }
            default: fail("bad escape");
            }
        }
    }
    Json number()
    {
        // Python's NUMBER_RE: an int unless a fraction or an exponent follows.
        const size_t start = i;
        if (s[i] == '-') ++i;
        if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) fail("bad number");
        if (s[i] == '0') ++i;
        else while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
        bool real = false;
        if (i + 1 < s.size() && s[i] == '.' && std::isdigit(static_cast<unsigned char>(s[i+1]))) {
            real = true;
            ++i;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            size_t j = i + 1;
            if (j < s.size() && (s[j] == '+' || s[j] == '-')) ++j;
            if (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) {
                real = true;
                i = j;
                while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
            }
        }
        const char *first = s.data() + start, *last = s.data() + i;
        if (real) {
            double v = 0;
            if (*first == '+') ++first;
            auto r = std::from_chars(first, last, v);
            if (r.ec != std::errc() || r.ptr != last) fail("bad number");
            return Json::fromFloat(v);
        }
        long long v = 0;
        auto r = std::from_chars(first, last, v);
        if (r.ec != std::errc() || r.ptr != last) fail("integer out of range");
        return Json::fromInt(v);
    }
    Json value()
    {
        space();
        if (i >= s.size()) fail("unexpected end");
        const char c = s[i];
        if (c == '{') {
            ++i;
            Json o = Json::object();
            space();
            if (i < s.size() && s[i] == '}') { ++i; return o; }
            while (true) {
                space();
                std::string key = string();
                space();
                if (i >= s.size() || s[i] != ':') fail("expected ':'");
                ++i;
                Json v = value();
                // A repeated key keeps its first place and its last value, as in a Python dict.
                o.set(key, std::move(v));
                space();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return o; }
                fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i;
            Json a = Json::array();
            space();
            if (i < s.size() && s[i] == ']') { ++i; return a; }
            while (true) {
                a.items.push_back(value());
                space();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return a; }
                fail("expected ',' or ']'");
            }
        }
        if (c == '"') return Json::fromString(string());
        if (literal("true")) { Json j; j.kind = Json::Bool; j.boolean = true; return j; }
        if (literal("false")) { Json j; j.kind = Json::Bool; return j; }
        if (literal("null")) return Json();
        return number();
    }
};

void dumpTo(std::string &out, const Json &v)
{
    switch (v.kind) {
    case Json::Null: out += "null"; return;
    case Json::Bool: out += v.boolean ? "true" : "false"; return;
    case Json::Int: out += std::to_string(v.integer); return;
    case Json::Float:
        if (std::isnan(v.number)) out += "NaN";
        else if (std::isinf(v.number)) out += v.number > 0 ? "Infinity" : "-Infinity";
        else out += pythonRepr(v.number);
        return;
    case Json::String:
        out += '"';
        for (const char ch : v.text) {
            const unsigned char c = static_cast<unsigned char>(ch);
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += ch;
                }
            }
        }
        out += '"';
        return;
    case Json::Array:
        out += '[';
        for (size_t k = 0; k < v.items.size(); ++k) {
            if (k) out += ',';
            dumpTo(out, v.items[k]);
        }
        out += ']';
        return;
    case Json::Object:
        out += '{';
        for (size_t k = 0; k < v.members.size(); ++k) {
            if (k) out += ',';
            dumpTo(out, Json::fromString(v.members[k].first));
            out += ':';
            dumpTo(out, v.members[k].second);
        }
        out += '}';
        return;
    }
}
}

Json parse(std::string_view text)
{
    Reader r{text};
    Json v = r.value();
    r.space();
    if (r.i != text.size()) r.fail("trailing data");
    return v;
}

std::string dump(const Json &value)
{
    std::string out;
    dumpTo(out, value);
    return out;
}

std::string pythonRepr(double value)
{
    // The shortest digits that read back as the same double (as Python's
    // repr), laid out as Python does: plain from 1e-4 up to 1e16, else with
    // an exponent of at least two digits.
    if (value == 0) return std::signbit(value) ? "-0.0" : "0.0";
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::scientific);
    std::string sci(buf, r.ptr);
    std::string sign;
    if (sci[0] == '-') { sign = "-"; sci.erase(0, 1); }
    const size_t e = sci.find('e');
    std::string digits = sci.substr(0, e);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    const int exponent = std::stoi(sci.substr(e + 1));
    const int decpt = exponent + 1; // value = 0.digits x 10^decpt
    const int n = int(digits.size());
    std::string out;
    if (decpt <= -4 || decpt > 16) {
        out = digits.substr(0, 1);
        if (n > 1) out += "." + digits.substr(1);
        const int x = decpt - 1;
        char exp[16];
        std::snprintf(exp, sizeof exp, "e%c%02d", x < 0 ? '-' : '+', std::abs(x));
        out += exp;
    } else if (decpt <= 0) {
        out = "0." + std::string(size_t(-decpt), '0') + digits;
    } else if (decpt >= n) {
        out = digits + std::string(size_t(decpt - n), '0') + ".0";
    } else {
        out = digits.substr(0, size_t(decpt)) + "." + digits.substr(size_t(decpt));
    }
    return sign + out;
}

double pythonRound(double value, int digits)
{
    // Python rounds the exact binary value to `digits` decimals (half to
    // even) and reads the decimal back; to_chars rounds exactly as well.
    if (!std::isfinite(value)) return value;
    char buf[512];
    auto r = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::fixed, digits);
    if (r.ec != std::errc()) throw std::runtime_error("cannot round");
    double out = 0;
    std::from_chars(buf, r.ptr, out);
    return out;
}

std::vector<std::pair<std::string, Json>> designs(std::string_view designsJson)
{
    Json all = parse(designsJson);
    if (all.kind != Json::Object) throw std::runtime_error("designs.json is not an object");
    return all.members;
}

// ---------------------------------------------------------------- optics

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;  // as Python's math.radians
const double WAVES[3] = {486.13, 587.56, 656.27};
constexpr int TAPS = 64;

double radians(double degrees) { return degrees * kDegToRad; }

// Python's math.hypot (CPython's vector_norm for two values), which is
// correctly rounded where the C library's hypot may be one unit off.
double pyHypot(double a, double b)
{
    a = std::fabs(a); b = std::fabs(b);
    if (std::isinf(a) || std::isinf(b)) return INFINITY;
    if (std::isnan(a) || std::isnan(b)) return NAN;
    const double max = a > b ? a : b;
    if (max == 0.0) return max;
    int maxE = 0;
    std::frexp(max, &maxE);
    if (maxE < -1023) return DBL_MIN * pyHypot(a / DBL_MIN, b / DBL_MIN);
    const double scale = std::ldexp(1.0, -maxE);
    double csum = 1.0, frac1 = 0.0, frac2 = 0.0;
    auto mul = [](double x, double y, double &lo) { const double z = x * y; lo = std::fma(x, y, -z); return z; };
    auto fastSum = [](double p, double q, double &lo) { const double s = p + q; lo = (p - s) + q; return s; };
    for (double x : {a, b}) {
        x *= scale;
        double prLo, smLo;
        const double prHi = mul(x, x, prLo);
        csum = fastSum(csum, prHi, smLo);
        frac1 += prLo;
        frac2 += smLo;
    }
    double h = std::sqrt(csum - 1.0 + (frac1 + frac2));
    double prLo, smLo;
    const double prHi = mul(-h, h, prLo);
    csum = fastSum(csum, prHi, smLo);
    frac1 += prLo;
    frac2 += smLo;
    const double x = csum - 1.0 + (frac1 + frac2);
    h += x / (2.0 * h);
    return h / scale;
}

double index(double nd, double abbe, double wave)
{
    if (nd == 1) return 1;
    const double b = (nd - 1) / (abbe * (std::pow(WAVES[0], -2.0) - std::pow(WAVES[2], -2.0)));
    return nd + b * (std::pow(wave, -2.0) - std::pow(WAVES[1], -2.0));
}

// One surface row: [radius, gap, nd, abbe, clear semi-diameter, options].
struct Row {
    double r = 0, gap = 0, nd = 1, abbe = 0;
    bool hasClear = false;
    double clear = 0;
    bool clearIsInt = false;   // an integer from designs.json (round() keeps it one)
    bool mirror = false;
    bool hasInner = false;     // 'inner' in the options
    double inner = 0;
    int innerFrom = -1;
    bool sag = false;          // 'conic' or 'aspheric' in the options
    double conic = 0;
    std::vector<double> aspheric;
    bool hasApodization = false;
    double apodization = 0;
};
using Rows = std::vector<Row>;

// Options without 'inner', and no clear diameter: the rows real ray aiming
// uses (generate.py's `free` inside real_chief and aim_at_stop).
Rows aimingRows(const Rows &rows)
{
    Rows out = rows;
    for (auto &row : out) { row.hasClear = false; row.hasInner = false; }
    return out;
}

std::pair<double, double> paraxial(const Rows &rows, size_t stop, double height, double slope, double wave)
{
    double n = 1;
    for (size_t j = 0; j < stop && j < rows.size(); ++j) {
        const Row &row = rows[j];
        double after;
        if (row.mirror) after = -n;
        else after = std::copysign(index(row.nd, row.abbe, wave), n);
        slope = (n*slope - (row.r ? (after-n)/row.r : 0.0)*height)/after;
        height += row.gap*slope;
        n = after;
    }
    return {height, slope};
}

struct Normal { double x, y, z; };

std::optional<std::pair<double, Normal>> sagPoint(double x, double y, double z, double dx, double dy, double dz,
                                                   double vertex, double r, const Row &row)
{
    const double k = row.conic;
    const double c = r ? 1/r : 0.0;
    double t = (vertex-z)/dz;
    for (int iteration = 0; iteration < 30; ++iteration) {
        const double px = x+t*dx, py = y+t*dy, pz = z+t*dz;
        const double h2 = px*px+py*py;
        const double root = 1-(1+k)*c*c*h2;
        if (root <= 0) return std::nullopt;
        double poly = 0, dpoly = 0;
        for (size_t i = 0; i < row.aspheric.size(); ++i) poly += row.aspheric[i]*std::pow(h2, double(i+2));
        for (size_t i = 0; i < row.aspheric.size(); ++i) dpoly += double(i+2)*row.aspheric[i]*std::pow(h2, double(i+1));
        const double sag = c*h2/(1+std::sqrt(root)) + poly;
        const double slope = c/(2*std::sqrt(root)) + dpoly;
        const double f = pz-vertex-sag;
        const double df = dz - 2*slope*(px*dx+py*dy);
        const double step = f/df;
        t -= step;
        if (std::fabs(step) < 1e-12) {
            const double qx = x+t*dx, qy = y+t*dy;
            const double g = -2*slope;
            const double nx = g*qx, ny = g*qy, nz = 1;
            const double norm = std::sqrt(nx*nx+ny*ny+1);
            return std::make_pair(t, Normal{-nx/norm, -ny/norm, -nz/norm});
        }
    }
    return std::nullopt;
}

struct Hit { double x, y, weight; bool weighted; };

std::optional<Hit> trace(const Rows &surfaces, size_t stop, double stopRadius, double h, double k, double dx, double dy,
                         double wave, double imageZ, std::vector<double> *heights = nullptr,
                         std::optional<std::pair<double, double>> *atStop = nullptr)
{
    // Begin ahead of all spherical caps. The incoming ray crosses z=0 at h,k.
    const double iz = -50;
    const double length = std::sqrt(1+dx*dx+dy*dy);
    double x = h+iz*dx, y = k+iz*dy, z = iz;
    double dz;
    dx = dx/length; dy = dy/length; dz = 1/length;
    double vertex = 0, n = 1, weight = 1;
    for (size_t j = 0; j < surfaces.size(); ++j) {
        const Row &row = surfaces[j];
        const double r = row.r, gap = row.gap;
        std::optional<Normal> normal;
        double t;
        if (row.sag) {
            auto hit = sagPoint(x, y, z, dx, dy, dz, vertex, r, row);
            if (!hit) return std::nullopt;
            t = hit->first;
            normal = hit->second;
        } else if (r) {
            const double oz = z-vertex-r;
            const double b = x*dx+y*dy+oz*dz;
            const double disc = b*b - (x*x+y*y+oz*oz-r*r);
            if (disc <= 0) return std::nullopt;
            if (dz > 0) {
                t = -b-std::copysign(std::sqrt(disc), r);
            } else {
                // Travelling back towards the object: take the root on the
                // cap next to the vertex.
                const double r0 = -b-std::sqrt(disc), r1 = -b+std::sqrt(disc);
                t = std::fabs(z+r1*dz-vertex) < std::fabs(z+r0*dz-vertex) ? r1 : r0;
            }
        } else {
            t = (vertex-z)/dz;
        }
        if (t < -1e-7) return std::nullopt;
        x = x+t*dx; y = y+t*dy; z = z+t*dz;
        const double rho2 = x*x+y*y;
        if (heights) (*heights)[j] = std::max((*heights)[j], std::sqrt(rho2));
        if (atStop && j == stop && !*atStop) *atStop = std::make_pair(x, y);
        if (row.hasClear) {
            const double limit = j == stop ? std::min(row.clear, stopRadius) : row.clear;
            if (rho2 > limit*limit) return std::nullopt;
        }
        if (j == stop && !row.hasClear && rho2 > stopRadius*stopRadius) return std::nullopt;
        if (row.hasInner && row.inner != 0 && rho2 < row.inner*row.inner) return std::nullopt;
        if (j == stop && row.hasApodization) {
            // Radial amplitude transmission of an apodizing element at the stop.
            const double s = stopRadius*row.apodization;
            weight *= std::exp(-rho2/(s*s));
        }
        if (row.mirror) {
            if (!normal) normal = r ? Normal{x/r, y/r, (z-vertex-r)/r} : Normal{0, 0, -1};
            const double dot = dx*normal->x+dy*normal->y+dz*normal->z;
            dx = dx-2*dot*normal->x; dy = dy-2*dot*normal->y; dz = dz-2*dot*normal->z;
            vertex += gap;
            continue;
        }
        const double after = index(row.nd, row.abbe, wave);
        if (n != after) {
            if (!normal) normal = r ? Normal{x/r, y/r, (z-vertex-r)/r} : Normal{0, 0, -1};
            double nx = normal->x, ny = normal->y, nz = normal->z;
            double cosine = -(dx*nx+dy*ny+dz*nz);
            if (dz < 0 && cosine < 0) { nx = -nx; ny = -ny; nz = -nz; cosine = -cosine; }
            const double ratio = n/after;
            const double discr = 1-ratio*ratio*(1-cosine*cosine);
            if (discr <= 0 || cosine <= 0) return std::nullopt;
            const double bend = ratio*cosine-std::sqrt(discr);
            dx = ratio*dx+bend*nx; dy = ratio*dy+bend*ny; dz = ratio*dz+bend*nz;
        }
        vertex += gap;
        n = after;
    }
    const double travel = (imageZ-z)/dz;
    return Hit{x+travel*dx, y+travel*dy, weight, weight != 1};
}

double realChief(const Rows &rows, size_t stop, double slope, double vergence, double wave, double rs)
{
    // Entrance height of the real chief ray, which crosses the centre of the
    // stop. Paraxial aiming misses it in fast wide lenses.
    const Rows free = aimingRows(rows);
    const double ah = paraxial(free, stop, 1, vergence, wave).first;
    const double x0 = -paraxial(free, stop, 0, slope, wave).first/ah;
    auto miss = [&](double x) -> std::optional<double> {
        std::optional<std::pair<double, double>> hit;
        trace(free, stop, 1e9, x, 0, slope+x*vergence, 0, wave, 1e9, nullptr, &hit);
        if (hit) return hit->first;
        return std::nullopt;
    };
    double a = x0;
    std::optional<double> fa = miss(x0);
    double b = x0+.01*rs;
    std::optional<double> fb = miss(b);
    for (int iteration = 0; iteration < 20; ++iteration) {
        if (!fa || !fb || *fb == *fa) return x0;
        const double nb = b-*fb*(b-a)/(*fb-*fa);
        a = b; fa = fb; b = nb;
        fb = miss(b);
        if (fb && std::fabs(*fb) < 1e-9*rs) return b;
    }
    return fb ? b : x0;
}

std::pair<double, double> aimAtStop(const Rows &rows, size_t stop, double slope, double vergence, double wave,
                                    double x0, double tx, double ty, double gain)
{
    // Entrance point of the ray that crosses the stop at (tx, ty).
    const Rows free = aimingRows(rows);
    auto at = [&](double x, double y) {
        std::optional<std::pair<double, double>> hit;
        trace(free, stop, 1e9, x, y, slope+x*vergence, y*vergence, wave, 1e9, nullptr, &hit);
        return hit;
    };
    double x = x0+tx*(gain ? 1/gain : 0.0), y = ty*(gain ? 1/gain : 0.0);
    for (int iteration = 0; iteration < 12; ++iteration) {
        auto p = at(x, y);
        if (!p) return {x, y};
        const double ex = p->first-tx, ey = p->second-ty;
        if (std::fabs(ex)+std::fabs(ey) < 1e-9*(std::fabs(tx)+std::fabs(ty)+1)) break;
        const double e = 1e-6*(std::fabs(x)+std::fabs(y)+1);
        auto px = at(x+e, y), py = at(x, y+e);
        if (!px || !py) break;
        const double a = (px->first-p->first)/e, b = (py->first-p->first)/e;
        const double c = (px->second-p->second)/e, d = (py->second-p->second)/e;
        const double det = a*d-b*c;
        if (!det) break;
        const double nx = x-(d*ex-b*ey)/det, ny = y-(-c*ex+a*ey)/det;
        x = nx; y = ny;
    }
    return {x, y};
}

struct Design {
    const Json *json = nullptr;
    std::vector<double> apertures;
    bool realAim = false, bestFocus = false;
    double fieldDegrees = 0;
};

// The app's colour channels (psf::sample mixes each from the two traced
// wavelengths around it) with their shares of the luminance, and the
// frequencies, in cycles per mm, at which half() of LensSharpness.h looks for
// the MTF's fall to one half.
constexpr double kChannels[3][2] = {{630., 0.2126}, {550., 0.7152}, {460., 0.0722}};
constexpr double kSharpnessLimit = 2000;
const std::vector<double> &sharpnessScan()
{
    static const std::vector<double> scan = [] {
        std::vector<double> out;
        for (double nu = 0.5; nu < kSharpnessLimit; nu *= 1.06) out.push_back(nu);
        return out;
    }();
    return scan;
}

double bestFocus(const Design &design, const Rows &surfaces, const Rows &free, size_t stop, double focal, double v,
                 double sensor, const std::vector<std::pair<double, double>> &pupil, double fno = 0,
                 bool coreOnly = false)
{
    // Image plane where the centre of the picture is sharpest at f/fno (wide
    // open by default), where the photographer focuses: sharpest by the
    // measure the app shows (LensSharpness), the MTF50 of the luminance with
    // the iris's diffraction. See best_focus in generate.py.
    //
    // The result is one of a fixed ladder of planes. The MTF values below
    // only choose among them, so a cosine that differs from Python's in the
    // last bit still gives the same plane, and the same bytes.
    //
    // With coreOnly the first guess, the tightest core of the 587.56 nm rays,
    // is the answer: a soft-focus position is focused on the core of its spot.
    if (!fno) fno = design.apertures[0];
    const double rs = std::fabs(paraxial(surfaces, stop, 1, 0, WAVES[1]).first)*focal/(2*fno);
    // The axial bundle at each traced wavelength. Recording a ray at two
    // planes gives its line near the image.
    struct Line { double x, y, dx, dy, m; bool live; };
    std::vector<Line> lines[3];
    for (int wi = 0; wi < 3; ++wi) {
        const double wave = WAVES[wi];
        const double ah = paraxial(surfaces, stop, 1, v, wave).first;
        const double x0 = design.realAim ? realChief(free, stop, 0, v, wave, rs) : 0.0;
        lines[wi].reserve(pupil.size());
        for (const auto &[u, w] : pupil) {
            double x, y;
            if (design.realAim) std::tie(x, y) = aimAtStop(free, stop, 0, v, wave, x0, rs*u, rs*w, ah);
            else { x = rs*u/ah; y = rs*w/ah; }
            auto a = trace(surfaces, stop, rs, x, y, x*v, y*v, wave, sensor);
            auto b = trace(surfaces, stop, rs, x, y, x*v, y*v, wave, sensor+1);
            if (a && b) lines[wi].push_back({a->x, a->y, b->x-a->x, b->y-a->y, a->weight, true});
            else lines[wi].push_back({0, 0, 0, 0, 0, false});
        }
    }
    std::vector<Line> green;
    for (const Line &ray : lines[1]) if (ray.live) green.push_back(ray);
    if (green.empty()) throw std::runtime_error("best focus: no ray reaches the image");
    std::vector<double> dist(green.size());
    auto core = [&](double dz) {
        // Median distance of the green rays from the on-axis point.
        for (size_t i = 0; i < green.size(); ++i) dist[i] = pyHypot(green[i].x+green[i].dx*dz, green[i].y+green[i].dy*dz);
        std::nth_element(dist.begin(), dist.begin()+dist.size()/2, dist.end());
        return dist[dist.size()/2];
    };
    const double span = 0.05*focal;
    double lo = -span, hi = span;
    for (int iteration = 0; iteration < 80; ++iteration) {
        const double m1 = lo+(hi-lo)/3, m2 = hi-(hi-lo)/3;
        if (core(m1) < core(m2)) hi = m2;
        else lo = m1;
    }
    const double guess = (lo+hi)/2;
    if (coreOnly) return sensor+guess;
    // The channels' rays, mixed tap by tap as psf::sample mixes them, each
    // ray carrying its share of the luminance.
    std::vector<Line> rays;
    double weight = 0;
    for (const auto &channel : kChannels) {
        const double colour = channel[0], share = channel[1];
        size_t below, above;
        double t;
        if (colour <= WAVES[0]) { below = above = 0; t = 0.0; }
        else if (colour >= WAVES[2]) { below = above = 2; t = 0.0; }
        else {
            above = 0;
            while (WAVES[above] < colour) ++above;
            below = above-1;
            t = (colour-WAVES[below])/(WAVES[above]-WAVES[below]);
        }
        std::vector<Line> mixed;
        double mass = 0;
        for (size_t i = 0; i < pupil.size(); ++i) {
            Line a = lines[below][i], b = lines[above][i];
            const double ma = a.live ? (1-t)*a.m : 0.0, mb = b.live ? t*b.m : 0.0;
            const double m = ma+mb;
            if (m <= 0) continue;
            if (!a.live) a = b;
            if (!b.live) b = a;
            mixed.push_back({(ma*a.x+mb*b.x)/m, (ma*a.y+mb*b.y)/m, (ma*a.dx+mb*b.dx)/m, (ma*a.dy+mb*b.dy)/m, m, true});
            mass += m;
        }
        if (mass <= 0) continue;
        for (Line &ray : mixed) { ray.m = share*ray.m/mass; rays.push_back(ray); }
        weight += share;
    }
    // Diffraction at the working f-number of this focus distance.
    const double working = focal*v < 0.9 ? fno/(1-focal*v) : fno;
    const double tau = 2*kPi;
    const double directions[4][2] = {{1., 0.}, {std::sqrt(.5), std::sqrt(.5)}, {0., 1.}, {-std::sqrt(.5), std::sqrt(.5)}};
    std::vector<double> phases(4*rays.size());
    auto spot = [&](double dz) {
        // The rays' positions along each direction at this plane, times 2 pi.
        for (size_t k = 0; k < 4; ++k)
            for (size_t i = 0; i < rays.size(); ++i)
                phases[k*rays.size()+i] = tau*((rays[i].x+rays[i].dx*dz)*directions[k][0]+(rays[i].y+rays[i].dy*dz)*directions[k][1]);
    };
    auto mtf = [&](double nu) {
        // On the axis the spot is point-symmetric, so its transform is real.
        const double cut = nu*0.000588*working;
        if (cut >= 1) return 0.0;
        double total = 0;
        for (size_t k = 0; k < 4; ++k) {
            double sum = 0;
            for (size_t i = 0; i < rays.size(); ++i) sum += rays[i].m*std::cos(nu*phases[k*rays.size()+i]);
            total += std::fabs(sum);
        }
        return 2/kPi*(std::acos(cut)-cut*std::sqrt(1-cut*cut))*total/(4*weight);
    };
    const std::vector<double> &scan = sharpnessScan();
    auto half = [&]() {
        // MTF50 as half() of LensSharpness.h finds it.
        double below = 0, nu = 0;
        bool fell = false;
        for (double at : scan) {
            nu = at;
            if (mtf(nu) <= 0.5) { fell = true; break; }
            below = nu;
        }
        if (!fell) return kSharpnessLimit;
        for (int i = 0; i < 6; ++i) {
            const double mid = (below+nu)/2;
            if (mtf(mid) > 0.5) below = mid;
            else nu = mid;
        }
        return (below+nu)/2;
    };
    auto sharper = [&](double dz, double than) -> std::optional<double> {
        // MTF50 at this plane, or nothing when it cannot exceed `than`: the
        // MTF is already down to half at a scanned frequency below it.
        spot(dz);
        const auto at = std::upper_bound(scan.begin(), scan.end(), than);
        if (at != scan.begin() && mtf(*(at-1)) <= 0.5) return std::nullopt;
        return half();
    };
    // A ladder of planes over the same range around the paraxial focus as
    // the first guess: 201 planes, then two finer rounds about the best.
    double step = span/100;
    const int first = std::min(std::max(int(std::floor((guess+span)/step+0.5)), 0), 200);
    double best = -span+step*first;
    spot(best);
    double value = half();
    for (int i = 0; i < 201; ++i) {
        if (i == first) continue;
        const auto candidate = sharper(-span+step*i, value);
        if (candidate && *candidate > value) { best = -span+step*i; value = *candidate; }
    }
    for (int round = 0; round < 2; ++round) {
        step = step/6;
        const double centre = best;
        for (int i = -5; i < 6; ++i) {
            if (i == 0) continue;
            const auto candidate = sharper(centre+step*i, value);
            if (candidate && *candidate > value) { best = centre+step*i; value = *candidate; }
        }
    }
    return sensor+best;
}

std::vector<double> autoClear(const Rows &surfaces, size_t stop, double rs, double slopeMax, double fraction,
                              double wave, double stopped)
{
    // Clear semi-diameters that pass the whole widest-aperture bundle out to
    // the given fraction of the field, as a designer sizes the elements.
    Rows open = surfaces;
    for (auto &row : open) row.hasClear = false;
    std::vector<double> heights(surfaces.size(), 0.0);
    std::vector<std::pair<double, double>> grid;
    for (int u = -8; u <= 8; ++u)
        for (int w = -8; w <= 8; ++w)
            if (u*u+w*w <= 64) grid.emplace_back(u/8.0, w/8.0);
    double slope = 0;
    for (int step = 0; step <= 10; ++step) {
        slope = slopeMax*fraction*step/10;
        const double ah = paraxial(open, stop, 1, 0, wave).first;
        const double x0 = realChief(open, stop, slope, 0, wave, rs);
        for (const auto &[u, w] : grid) {
            const auto [x, y] = aimAtStop(open, stop, slope, 0, wave, x0, rs*u, rs*w, ah);
            trace(open, stop, rs, x, y, slope, 0, wave, 1e9, &heights);
        }
    }
    // Stopped down, the whole bundle reaches the corner of the frame.
    if (stopped) {
        const double ah = paraxial(open, stop, 1, 0, wave).first;
        const double x0 = realChief(open, stop, slopeMax, 0, wave, rs);
        for (const auto &[u, w] : grid) {
            const auto [x, y] = aimAtStop(open, stop, slopeMax, 0, wave, x0, stopped*u, stopped*w, ah);
            trace(open, stop, rs, x, y, slopeMax, 0, wave, 1e9, &heights);
        }
    }
    // The chief ray reaches the corner of the frame.
    for (int step = 0; step <= 10; ++step) {
        slope = slopeMax*step/10;
        trace(open, stop, rs, realChief(open, stop, slope, 0, wave, rs), 0, slope, 0, wave, 1e9, &heights);
    }
    return heights;
}

// Veiling glare and colour cast from the air-glass surfaces (lens_character
// in generate.py). glareIsInt: no pair of reflecting surfaces, so Python's
// sum is the integer 0.
void lensCharacter(const std::string &coating, const Rows &surfaces, double &glare, bool &glareIsInt, double cast[3])
{
    std::optional<double> coated;
    if (coating == "single") coated = .015;
    else if (coating == "multi") coated = .004;
    double transmit[3];
    glare = 0; glareIsInt = true;
    for (int wi = 0; wi < 3; ++wi) {
        const double wave = WAVES[wi];
        double before = 1;
        std::vector<double> reflect;
        for (const Row &row : surfaces) {
            if (row.mirror) continue;
            const double after = index(row.nd, row.abbe, wave);
            if ((before == 1) != (after == 1)) {
                const double n = std::max(before, after);
                const double fresnel = (n-1)/(n+1);
                reflect.push_back(coated ? *coated : fresnel*fresnel);
            }
            before = after;
        }
        if (wi == 1) {
            // Neumaier-compensated, as Python's sum() of floats (3.12 and
            // later): with 14 coated surfaces the exact sum lies on a rounding
            // boundary (91 x 0.015^2 = 0.020475) and a plain sum rounds down.
            double sum = 0, compensation = 0;
            bool any = false;
            for (size_t i = 0; i < reflect.size(); ++i)
                for (size_t j = i+1; j < reflect.size(); ++j) {
                    const double term = reflect[i]*reflect[j], total = sum+term;
                    compensation += std::fabs(sum) >= std::fabs(term) ? (sum-total)+term : (term-total)+sum;
                    sum = total;
                    any = true;
                }
            glare = sum+compensation; glareIsInt = !any;
        }
        double product = 1;
        for (double r : reflect) product *= 1-r;
        transmit[wi] = product;
    }
    glare = pythonRound(glare, 5);
    const double order[3] = {transmit[2], transmit[1], transmit[0]};
    for (int i = 0; i < 3; ++i) cast[i] = pythonRound(order[i]/transmit[1], 5);
}

std::vector<Json> list(const Json &v)
{
    if (v.kind != Json::Array) throw std::runtime_error("expected a list in the design");
    return v.items;
}

std::vector<double> numbers(const Json &v)
{
    std::vector<double> out;
    for (const auto &item : list(v)) out.push_back(item.toDouble());
    return out;
}

Json floats(const std::vector<double> &values)
{
    Json out = Json::array();
    for (double v : values) out.items.push_back(Json::fromFloat(v));
    return out;
}

// Runs f(0..count-1) on `threads` threads; rethrows the first failure.
void parallelFor(size_t count, int threads, const std::function<void(size_t)> &f)
{
    if (threads <= 0) threads = int(std::max(1u, std::thread::hardware_concurrency()));
    threads = int(std::min<size_t>(size_t(threads), count));
    if (threads <= 1) { for (size_t i = 0; i < count; ++i) f(i); return; }
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    std::mutex guard;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < count;) {
                try { f(i); }
                catch (...) { std::lock_guard lock(guard); if (!error) error = std::current_exception(); }
            }
        });
    for (auto &thread : pool) thread.join();
    if (error) std::rethrow_exception(error);
}
}

std::string generate(const Json &designJson, int threads)
{
    Design design;
    design.json = &designJson;
    design.apertures = numbers(designJson.at("apertures"));
    design.realAim = designJson.has("realAim") && designJson.at("realAim").truthy();
    design.bestFocus = designJson.has("bestFocus") && designJson.at("bestFocus").truthy();
    design.fieldDegrees = designJson.at("fieldDegrees").toDouble();
    const double scale = designJson.at("scale").toDouble();
    Rows surfaces;
    for (const Json &item : list(designJson.at("surfaces"))) {
        const auto row = list(item);
        if (row.size() < 5) throw std::runtime_error("a surface row needs five values");
        Row s;
        s.r = row[0].toDouble()*scale;
        s.gap = row[1].toDouble()*scale;
        s.nd = row[2].toDouble();
        s.abbe = row[3].toDouble();
        if (row[4].kind != Json::Null) { s.hasClear = true; s.clear = row[4].toDouble(); s.clearIsInt = row[4].kind == Json::Int; }
        if (row.size() > 5) {
            const Json &opt = row[5];
            if (const Json *m = opt.find("mirror")) s.mirror = m->truthy();
            if (const Json *v = opt.find("inner")) { s.hasInner = true; s.inner = v->toDouble(); }
            if (const Json *v = opt.find("innerFrom")) s.innerFrom = int(v->toDouble());
            if (const Json *v = opt.find("conic")) { s.sag = true; s.conic = v->toDouble(); }
            if (const Json *v = opt.find("aspheric")) { s.sag = true; s.aspheric = numbers(*v); }
            if (const Json *v = opt.find("apodization")) { s.hasApodization = true; s.apodization = v->toDouble(); }
        }
        surfaces.push_back(s);
    }
    const size_t stop = size_t(designJson.at("stop").toDouble());
    const int taps = designJson.has("taps") ? int(designJson.at("taps").toDouble()) : TAPS;
    auto withDefault = [&](const char *key, std::vector<Json> fallback) {
        if (const Json *v = designJson.find(key)) return *v;
        Json out = Json::array();
        out.items = std::move(fallback);
        return out;
    };
    const Json fieldsJson = withDefault("field", {Json::fromInt(0), Json::fromFloat(0.5), Json::fromInt(1)});
    const Json defocusJson = withDefault("signedDefocus", {Json::fromInt(-1), Json::fromFloat(-0.5), Json::fromInt(0),
                                                           Json::fromFloat(0.5), Json::fromInt(1)});
    const Json focusJson = withDefault("focusM", {Json::fromFloat(1.5), Json::fromInt(4)});
    const std::vector<double> fields = numbers(fieldsJson), defocus = numbers(defocusJson), focus = numbers(focusJson);

    auto [a0, c0] = paraxial(surfaces, surfaces.size(), 1, 0, WAVES[1]);
    double focal = -1/c0;
    const double bfl = -a0/c0;
    const double tolerance = designJson.has("nominalFocalTolerance") ? designJson.at("nominalFocalTolerance").toDouble() : .005;
    if (std::fabs(focal/designJson.at("focalMm").toDouble()-1) > tolerance)
        throw std::runtime_error("Unexpected paraxial focal length " + pythonRepr(focal));
    if (designJson.has("backFocalMm") && std::fabs(bfl/designJson.at("backFocalMm").toDouble()-1) > .006)
        throw std::runtime_error("Unexpected back focal length " + pythonRepr(bfl));
    if (std::any_of(surfaces.begin(), surfaces.end(), [](const Row &r) { return !r.hasClear; })) {
        const double rs = std::fabs(paraxial(surfaces, stop, 1, 0, WAVES[1]).first)*focal/(2*design.apertures[0]);
        const double clearStopF = designJson.has("clearStopF") ? designJson.at("clearStopF").toDouble() : 8;
        const auto heights = autoClear(surfaces, stop, rs, std::tan(radians(design.fieldDegrees)),
                                       designJson.at("clearField").toDouble(), WAVES[1],
                                       rs*design.apertures[0]/clearStopF);
        for (size_t j = 0; j < surfaces.size(); ++j)
            if (!surfaces[j].hasClear) { surfaces[j].hasClear = true; surfaces[j].clear = heights[j]*1.0001; surfaces[j].clearIsInt = false; }
        // A rim that blocks the centre takes its size from the surface that sets it.
        const Rows resolved = surfaces;
        for (auto &row : surfaces)
            if (row.innerFrom >= 0) { row.hasInner = true; row.inner = resolved.at(size_t(row.innerFrom)).clear; }
    }
    // The chief ray sets the shared origin; a central obstruction must not block it.
    auto unobstructedOf = [](Rows rows) { for (auto &row : rows) row.hasInner = false; return rows; };
    Rows unobstructed = unobstructedOf(surfaces);
    // Profiles with character data keep only the blur in the PSF.
    const bool centred = designJson.has("coating");
    // Fixed antipodal pupil labels retain correspondence between all nodes.
    std::vector<std::pair<double, double>> pupil;
    for (int i = 0; i < taps/2; ++i) {
        const double r = std::sqrt((i+.5)/(taps/2));
        const double t = i*kPi*(3-std::sqrt(5.0));
        const double x = r*std::cos(t), y = r*std::sin(t);
        pupil.emplace_back(x, y);
        pupil.emplace_back(-x, -y);
    }
    // A variable air space (the soft-focus ring) adds an atlas axis.
    const Json *soft = designJson.find("softFocus");
    std::vector<std::optional<double>> variants;
    size_t softSurface = 0;
    if (soft) {
        for (double t : numbers(soft->at("thicknesses"))) variants.emplace_back(t);
        softSurface = size_t(soft->at("surface").toDouble());
    } else {
        variants.emplace_back(std::nullopt);
    }
    // A ring position that softens the picture is focused on the core of its spot (best_focus in generate.py).
    const std::vector<double> softValues = soft ? numbers(soft->at("values")) : std::vector<double>{};
    auto softPosition = [&](size_t variant) { return soft && softValues[variant] > 0; };
    // the soft-focus air space as the prescription gives it (generate.py's axial_gate checks there)
    const double ownSpacing = soft ? designJson.at("surfaces").items[softSurface].items[1].toDouble() : 0;
    const Rows baseSurfaces = surfaces, baseUnobstructed = unobstructed;
    struct Variant { Rows surfaces, unobstructed; double vertex, focal; };
    std::vector<Variant> variantRows;
    for (const auto &thickness : variants) {
        Variant v{baseSurfaces, baseUnobstructed, 0, 0};
        if (thickness) {
            v.surfaces[softSurface].gap = *thickness*scale;
            v.unobstructed[softSurface].gap = *thickness*scale;
        }
        for (const Row &row : v.surfaces) v.vertex += row.gap;
        v.focal = -1/paraxial(v.surfaces, v.surfaces.size(), 1, 0, WAVES[1]).second;
        variantRows.push_back(std::move(v));
    }

    // Each node (ring position, focus distance, f-number) traces on its own;
    // the results join in generate.py's loop order.
    struct Packed { double x, y, w; };
    struct Node {
        size_t variant, focus, aperture;
        std::vector<Packed> raw;
        double support = 0;
        int least = 0;
        std::vector<std::array<double, 3>> rim;
        std::vector<double> lost; // pupil radii of axial rays lost at the widest aperture (generate.py axial_gate)
    };
    std::vector<Node> nodes;
    for (size_t vi = 0; vi < variants.size(); ++vi)
        for (size_t fi = 0; fi < focus.size(); ++fi)
            for (size_t ai = 0; ai < design.apertures.size(); ++ai) nodes.push_back({vi, fi, ai, {}, 0, taps, {}, {}});

    parallelFor(nodes.size(), threads, [&](size_t nodeIndex) {
        Node &node = nodes[nodeIndex];
        const Variant &variant = variantRows[node.variant];
        const Rows &rows = variant.surfaces, &free = variant.surfaces;
        const double distance = focus[node.focus], fno = design.apertures[node.aperture];
        const double v = 1/(1000*distance);
        const auto [hp, sp] = paraxial(rows, rows.size(), 1, v, WAVES[1]);
        const double paraxialSensor = variant.vertex-hp/sp;
        double sensor = paraxialSensor;
        if (design.bestFocus)
            sensor = bestFocus(design, rows, free, stop, variant.focal, v, paraxialSensor, pupil, fno, softPosition(node.variant));
        const double astop = paraxial(rows, stop, 1, 0, WAVES[1]).first;
        const double rs = std::fabs(astop)*variant.focal/(2*fno);
        for (size_t fieldIndex = 0; fieldIndex < fields.size(); ++fieldIndex) {
            const double slope = std::tan(radians(design.fieldDegrees*fields[fieldIndex]));
            for (double signed_ : defocus) {
                const double vergence = (1+signed_)*v;
                std::map<int, double> shift;
                auto aim = [&](double u, double w, int wi, const Rows &aimRows) {
                    const double wave = WAVES[wi];
                    const double ah = paraxial(aimRows, stop, 1, vergence, wave).first;
                    const double offset = paraxial(aimRows, stop, 0, slope, wave).first;
                    double x, y;
                    if (design.realAim) {
                        if (!shift.count(wi)) shift[wi] = realChief(free, stop, slope, vergence, wave, rs);
                        std::tie(x, y) = aimAtStop(free, stop, slope, vergence, wave, shift[wi], rs*u, rs*w, ah);
                    } else {
                        x = (rs*u-offset)/ah;
                        y = rs*w/ah;
                    }
                    return trace(aimRows, stop, rs, x, y, slope+x*vergence, y*vergence, wave, sensor);
                };
                auto green = aim(0, 0, 1, variant.unobstructed);
                if (!green) throw std::runtime_error("Green chief ray misses the sensor");
                Hit chiefs[3];
                for (int wi = 0; wi < 3; ++wi) {
                    auto hit = aim(0, 0, wi, variant.unobstructed);
                    chiefs[wi] = hit ? *hit : *green;
                }
                if (centred && signed_ == 0 && fno == design.apertures[0] && distance == focus.back() &&
                    variants[node.variant] == variants.back())
                    node.rim.push_back({chiefs[0].x, chiefs[1].x, chiefs[2].x});
                Hit chief = *green;
                for (int wi = 0; wi < 3; ++wi) {
                    // Lateral colour moves to the warp; each wavelength's PSF
                    // sits on its own chief ray.
                    if (centred) chief = chiefs[wi];
                    int live = 0;
                    // at the prescription's own spacing (generate.py)
                    const bool gate = fno == design.apertures[0] && fields[fieldIndex] == 0 && signed_ == 0 && wi == 1 &&
                                      (!variants[node.variant] || *variants[node.variant] == ownSpacing);
                    for (const auto &[u, w] : pupil) {
                        auto point = aim(u, w, wi, rows);
                        if (!point) {
                            node.raw.push_back({0, 0, 0});
                            // a ray the central obstruction alone blocks is no loss
                            if (gate && !aim(u, w, wi, variant.unobstructed)) node.lost.push_back(std::hypot(u, w));
                            continue;
                        }
                        const double x = point->x-chief.x, y = point->y-chief.y;
                        node.support = std::max(node.support, pyHypot(x, y));
                        node.raw.push_back({x, y, point->weighted ? point->weight : 1.0});
                        ++live;
                    }
                    node.least = std::min(node.least, live);
                }
            }
        }
    });

    double support = 0;
    int least = taps;
    std::vector<std::array<double, 3>> rim;
    size_t total = 0;
    for (const Node &node : nodes) {
        support = std::max(support, node.support);
        least = std::min(least, node.least);
        rim.insert(rim.end(), node.rim.begin(), node.rim.end());
        total += node.raw.size();
    }
    // The prescription gate, as generate.py's axial_gate: the whole axial
    // bundle reaches the image at the widest aperture (2 % for rounding),
    // or designs.json declares the speed the lens reaches (axialLimit).
    {
        double innermost = 2;
        for (const Node &node : nodes)
            for (double r : node.lost) innermost = std::min(innermost, r);
        const double widest = design.apertures[0], reach = innermost <= 1 ? widest/innermost : widest;
        const Json *declared = designJson.find("axialLimit");
        const std::string name = designJson.at("name").text;
        char text[64];
        std::snprintf(text, sizeof text, "%.2f", reach);
        if (reach <= widest*1.02) {
            if (declared) throw std::runtime_error(name + ": declares axialLimit but reaches f/" + text + " on the axis");
        } else {
            const std::string message = name + ": at f/" + pythonRepr(widest) + " some axial rays (green) miss the image; "
                                        "the prescription reaches about f/" + text + " on the axis";
            if (!declared) throw std::runtime_error(message + ". Check it against the patent, or declare axialLimit {fNumber, reason}.");
            const Json *reason = declared->find("reason");
            const Json *limit = declared->find("fNumber");
            bool blank = !reason || reason->kind != Json::String;
            if (!blank) { blank = true; for (char c : reason->text) if (!std::isspace((unsigned char)c)) blank = false; }
            if (blank || !limit || std::fabs(limit->toDouble()/reach-1) > .05)
                throw std::runtime_error(message + "; declared axialLimit needs a reason and must lie within 5 %.");
        }
        if (const Json *m = designJson.find("minRays"); m && m->toDouble() < taps/4) {
            const Json *why = designJson.find("minRaysReason");
            bool blank = !why || why->kind != Json::String;
            if (!blank) { blank = true; for (char c : why->text) if (!std::isspace((unsigned char)c)) blank = false; }
            if (blank) throw std::runtime_error(name + ": minRays below " + std::to_string(taps/4) + " needs a minRaysReason");
        }
    }
    const int minRays = designJson.has("minRays") ? int(designJson.at("minRays").toDouble()) : taps/4;
    if (least < minRays || support <= 0)
        throw std::runtime_error(designJson.at("name").text + ": insufficient pupil coverage (" +
                                 std::to_string(least) + "/" + std::to_string(taps) + ")");
    QByteArray packed;
    packed.reserve(qsizetype(total*6));
    auto put16 = [&](unsigned v) { packed.append(char(v & 0xFF)); packed.append(char((v >> 8) & 0xFF)); };
    for (const Node &node : nodes)
        for (const Packed &p : node.raw) {
            // Python's round(): to the nearest integer, halves to even.
            const double qx = std::nearbyint(32767*p.x/support), qy = std::nearbyint(32767*p.y/support);
            const double qw = std::nearbyint(65535*p.w/taps);
            if (qx < -32768 || qx > 32767 || qy < -32768 || qy > 32767 || qw < 0 || qw > 65535)
                throw std::runtime_error("packed ray out of range");
            put16(unsigned(int(qx)) & 0xFFFF);
            put16(unsigned(int(qy)) & 0xFFFF);
            put16(unsigned(qw));
        }

    const Variant &last = variantRows.back();
    focal = last.focal;
    Json profile = Json::object();
    auto put = [&](const char *key, Json value) { profile.members.emplace_back(key, std::move(value)); };
    put("format", Json::fromString("flx-psf-atlas"));
    put("version", Json::fromInt(1));
    for (const char *key : {"name", "category", "source", "attribution"}) put(key, designJson.at(key));
    put("license", Json::fromString("GPL-3.0-only (FLX-generated atlas)"));
    put("assumptions", designJson.at("assumptions"));
    put("opticalDesign", designJson);
    put("fieldDegrees", designJson.at("fieldDegrees"));
    put("focalLengthMm", Json::fromFloat(pythonRound(focal, 8)));
    put("backFocalMm", Json::fromFloat(pythonRound(bfl, 8)));
    put("supportMm", Json::fromFloat(pythonRound(support, 8)));
    put("field", fieldsJson);
    put("signedDefocus", defocusJson);
    put("aperture", designJson.at("apertures"));
    put("focusM", focusJson);
    put("wavelengthNm", floats({WAVES[0], WAVES[1], WAVES[2]}));
    put("taps", Json::fromInt(taps));
    if (soft) put("softFocus", soft->at("values"));
    put("minRays", Json::fromInt(least));
    put("payloadSha256", Json::fromString(QCryptographicHash::hash(packed, QCryptographicHash::Sha256).toHex().toStdString()));
    put("payload", Json::fromString(packed.toBase64().toStdString()));
    if (designJson.has("description")) put("description", designJson.at("description"));
    if (centred) {
        // Ideal image height grows with tan(field angle); the real green chief
        // at a small angle fixes the scale, including finite focus.
        const Rows &rows = last.surfaces;
        const double slope = std::tan(radians(design.fieldDegrees*1e-3));
        const double v = 1/(1000*focus.back());
        const auto [hp, sp] = paraxial(rows, rows.size(), 1, v, WAVES[1]);
        double sensor = last.vertex-hp/sp;
        if (design.bestFocus) sensor = bestFocus(design, rows, rows, stop, focal, v, sensor, pupil, 0, softPosition(variants.size()-1));
        const double rs = std::fabs(paraxial(rows, stop, 1, 0, WAVES[1]).first)*focal/(2*design.apertures[0]);
        double x0;
        if (design.realAim) x0 = realChief(rows, stop, slope, v, WAVES[1], rs);
        else x0 = -paraxial(last.unobstructed, stop, 0, slope, WAVES[1]).first/paraxial(last.unobstructed, stop, 1, v, WAVES[1]).first;
        auto small = trace(last.unobstructed, stop, rs, x0, 0, slope+x0*v, 0, WAVES[1], sensor);
        if (!small) throw std::runtime_error("the scale ray misses the sensor");
        const double imageScale = small->x/slope;
        const double diagonal = imageScale*std::tan(radians(design.fieldDegrees));
        double glare, cast[3];
        bool glareIsInt;
        lensCharacter(designJson.at("coating").text, rows, glare, glareIsInt, cast);
        Json character = Json::object();
        Json distortion = Json::array(), lateral = Json::array();
        for (size_t i = 0; i < fields.size() && i < rim.size(); ++i) {
            const double f = fields[i];
            const auto &r = rim[i];
            if (!fieldsJson.items[i].truthy()) distortion.items.push_back(Json::fromInt(0));
            else distortion.items.push_back(Json::fromFloat(pythonRound(r[1]/(imageScale*std::tan(radians(design.fieldDegrees*f)))-1, 6)));
            lateral.items.push_back(floats({pythonRound((r[2]-r[1])/diagonal, 7), pythonRound((r[0]-r[1])/diagonal, 7)}));
        }
        character.members.emplace_back("distortion", std::move(distortion));
        character.members.emplace_back("lateralColour", std::move(lateral));
        character.members.emplace_back("veilingGlare", glareIsInt ? Json::fromInt(0) : Json::fromFloat(glare));
        character.members.emplace_back("colourCast", floats({cast[0], cast[1], cast[2]}));
        character.members.emplace_back("coating", designJson.at("coating"));
        Json pupilJson = designJson.at("pupil");
        if (rows[0].hasInner && rows[0].inner != 0)
            pupilJson.set("obstruction", Json::fromFloat(pythonRound(rows[0].inner/rows[0].clear, 4)));
        character.members.emplace_back("pupil", std::move(pupilJson));
        character.members.emplace_back("method", Json::fromString(
            "Distortion and lateral colour (red, blue) from real chief rays at the widest aperture and farthest focus, "
            "as fractions of the ideal image height and of the half diagonal; veiling glare and colour cast from "
            "the reflectances of the air-glass surfaces (see docs/optical-profiles.md)."));
        put("character", std::move(character));
    }
    if (designJson.has("clearField")) {
        Json clear = Json::array();
        for (const Row &row : last.surfaces)
            clear.items.push_back(row.clearIsInt ? Json::fromInt((long long)row.clear) : Json::fromFloat(pythonRound(row.clear, 4)));
        put("clearSemiDiametersMm", std::move(clear));
    }
    return dump(profile) + "\n";
}


double focalLengthMm(const Json &designJson)
{
    const double scale = designJson.at("scale").toDouble();
    Rows rows;
    for (const Json &item : list(designJson.at("surfaces"))) {
        const auto row = list(item);
        if (row.size() < 4) throw std::runtime_error("a surface row needs five values");
        Row s;
        s.r = row[0].toDouble()*scale;
        s.gap = row[1].toDouble()*scale;
        s.nd = row[2].toDouble();
        s.abbe = row[3].toDouble();
        if (row.size() > 5)
            if (const Json *m = row[5].find("mirror")) s.mirror = m->truthy();
        rows.push_back(s);
    }
    if (const Json *soft = designJson.find("softFocus")) {
        const auto thicknesses = numbers(soft->at("thicknesses"));
        const size_t surface = size_t(soft->at("surface").toDouble());
        if (!thicknesses.empty() && surface < rows.size()) rows[surface].gap = thicknesses.back()*scale;
    }
    return pythonRound(-1/paraxial(rows, rows.size(), 1, 0, WAVES[1]).second, 8);
}

}
