#pragma once
// The optical profile generator (tools/optics/generate.py) in C++: traces a
// lens prescription from tools/optics/designs.json into a .flxpsf atlas.
//
// It follows the Python generator operation for operation, in the same
// order, so both write the same bytes; flxlens-trace --check proves it for
// every traced lens in designs.json. Python stays the reference: a change to
// the tracer goes into both, and the check must pass.
//
// Covers the traced designs of designs.json (surfaces, stop, focus and
// aperture axes, real ray aiming, best focus, automatic clear diameters,
// mirrors, the soft-focus air space and the lens character). The look
// models and fitted pupils of tools/optics/basis.py are not ported; their
// atlases stay files.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lenstrace {

// A JSON value as Python's json module sees it: object keys keep their
// order, and an integer stays apart from a float, so a value read from
// designs.json is written back as Python writes it.
struct Json {
    enum Kind { Null, Bool, Int, Float, String, Array, Object } kind = Null;
    bool boolean = false;
    long long integer = 0;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;

    // Out of line, where Json is complete: members holds Json inside a pair.
    Json();
    ~Json();
    Json(const Json &);
    Json(Json &&) noexcept;
    Json &operator=(const Json &);
    Json &operator=(Json &&) noexcept;

    static Json fromInt(long long v);
    static Json fromFloat(double v);
    static Json fromString(std::string v);
    static Json array();
    static Json object();

    bool isNumber() const { return kind == Int || kind == Float; }
    double toDouble() const { return kind == Int ? double(integer) : number; }
    const Json *find(std::string_view key) const;
    bool has(std::string_view key) const { return find(key) != nullptr; }
    const Json &at(std::string_view key) const; // throws when missing
    void set(const std::string &key, Json value); // replaces in place, or appends
    // Python truthiness: None, False, 0, 0.0, "" and empty containers are false.
    bool truthy() const;
};

Json parse(std::string_view text);           // throws std::runtime_error
std::string dump(const Json &value);         // json.dumps(separators=(',',':'), ensure_ascii=False)
std::string pythonRepr(double value);        // repr(float)
double pythonRound(double value, int digits); // round(float, digits)

// The designs of designs.json, in file order.
std::vector<std::pair<std::string, Json>> designs(std::string_view designsJson);

// The design's paraxial focal length as its profile states it
// (focalLengthMm): at the last soft-focus position, rounded to 8 decimals.
// Cheap: no ray is traced.
double focalLengthMm(const Json &design);

// The .flxpsf file generate.py writes for one design (with its final
// newline). threads <= 0 uses every core; the bytes do not depend on it.
std::string generate(const Json &design, int threads = 0);

}
