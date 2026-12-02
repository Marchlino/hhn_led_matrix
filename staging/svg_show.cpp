/*
 * Shows an SVG file on the LED display through panel_driver.
 *
 * Supported: the root viewBox (or width/height), <g>, fill and stroke (attribute
 * or style, inherited through <g>), stroke-width, <rect>, <circle>, <ellipse>,
 * <polygon>, <polyline>, and <path> with M L H V Z C Q (absolute and relative).
 * Later shapes paint over earlier ones. Strokes narrower than one LED are
 * widened to one LED so they stay visible. Transforms, arcs (A), smooth curves
 * (S, T), and text are ignored. The viewBox is stretched to fill the display.
 *
 * Build on the Pi:
 *   g++ -std=c++17 -O2 -Wall -Wextra -Ithird_party/crow panel_driver.cpp panel_driver_hw.cpp svg_show.cpp -lpigpio -lpthread -lrt -o svg_show.bin
 * Run: sudo ./svg_show.bin img.svg [--color #rrggbb]
 *   --color paints every covered LED in one colour, ignoring the SVG colours.
 */

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "panel_driver.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

void onSignal(int) {
    g_stop = 1;
}

constexpr int kCurveSteps = 16;
constexpr double kPi = 3.14159265358979323846;

struct Point {
    double x, y;
};
using Polygon = std::vector<Point>;

struct Shape {
    enum class Kind { Rect, Ellipse, Polygons };
    Kind kind = Kind::Rect;
    double x = 0.0, y = 0.0;  // Rect: top-left corner. Ellipse: centre.
    double w = 0.0, h = 0.0;  // Rect: size. Ellipse: radii.
    std::vector<Polygon> polygons;
    bool hasFill = false;
    panel_driver::Rgb fill{0, 0, 0};
    bool hasStroke = false;
    panel_driver::Rgb stroke{0, 0, 0};
    double strokeWidth = 1.0;  // In SVG units.
};

struct Document {
    double minX = 0.0, minY = 0.0, width = 0.0, height = 0.0;  // viewBox, y grows downward.
    std::vector<Shape> shapes;                                  // Paint order.
};

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

bool isSpace(char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

std::string trim(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const std::size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Reads numbers and path commands from SVG attribute text.
class NumberReader {
public:
    explicit NumberReader(std::string s) : s_(std::move(s)) {}

    bool done() {
        skipSeparators();
        return i_ >= s_.size();
    }

    bool number(double& out) {
        skipSeparators();
        if (i_ >= s_.size()) return false;
        const char c = s_[i_];
        if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.')) return false;
        const char* start = s_.c_str() + i_;
        char* end = nullptr;
        out = std::strtod(start, &end);
        if (end == start) return false;
        i_ += static_cast<std::size_t>(end - start);
        return true;
    }

    bool numbers(double* out, int count) {
        for (int k = 0; k < count; ++k) {
            if (!number(out[k])) return false;
        }
        return true;
    }

    bool command(char& c) {
        skipSeparators();
        if (i_ < s_.size() && std::isalpha(static_cast<unsigned char>(s_[i_]))) {
            c = s_[i_++];
            return true;
        }
        return false;
    }

private:
    void skipSeparators() {
        while (i_ < s_.size() && (isSpace(s_[i_]) || s_[i_] == ',')) ++i_;
    }

    std::string s_;
    std::size_t i_ = 0;
};

// Tags and attributes of a minimal XML reader. Comments and declarations are skipped.
using Attrs = std::map<std::string, std::string>;

struct Tag {
    std::string name;
    Attrs attrs;
    bool closing = false;
    bool selfClosing = false;

    std::string attr(const char* key) const {
        const auto it = attrs.find(key);
        return it == attrs.end() ? std::string() : it->second;
    }

    double number(const char* key, double fallback = 0.0) const {
        const std::string v = attr(key);
        if (v.empty()) return fallback;
        char* end = nullptr;
        const double value = std::strtod(v.c_str(), &end);
        return end == v.c_str() ? fallback : value;
    }
};

bool nextTag(const std::string& s, std::size_t& pos, Tag& tag) {
    while (true) {
        const std::size_t lt = s.find('<', pos);
        if (lt == std::string::npos) return false;
        if (s.compare(lt, 4, "<!--") == 0) {
            const std::size_t end = s.find("-->", lt);
            if (end == std::string::npos) return false;
            pos = end + 3;
            continue;
        }
        if (lt + 1 < s.size() && (s[lt + 1] == '?' || s[lt + 1] == '!')) {
            const std::size_t end = s.find('>', lt);
            if (end == std::string::npos) return false;
            pos = end + 1;
            continue;
        }

        tag = Tag{};
        std::size_t i = lt + 1;
        if (i < s.size() && s[i] == '/') {
            tag.closing = true;
            ++i;
        }
        const std::size_t nameStart = i;
        while (i < s.size() && !isSpace(s[i]) && s[i] != '>' && s[i] != '/') ++i;
        tag.name = s.substr(nameStart, i - nameStart);

        while (i < s.size()) {
            while (i < s.size() && isSpace(s[i])) ++i;
            if (i >= s.size()) break;
            if (s[i] == '>') {
                ++i;
                break;
            }
            if (s[i] == '/') {
                tag.selfClosing = true;
                ++i;
                continue;
            }
            const std::size_t keyStart = i;
            while (i < s.size() && s[i] != '=' && !isSpace(s[i]) && s[i] != '>' && s[i] != '/') ++i;
            const std::string key = s.substr(keyStart, i - keyStart);
            while (i < s.size() && isSpace(s[i])) ++i;
            if (i >= s.size() || s[i] != '=') continue;
            ++i;
            while (i < s.size() && isSpace(s[i])) ++i;
            if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
                const char quote = s[i++];
                const std::size_t valueStart = i;
                while (i < s.size() && s[i] != quote) ++i;
                tag.attrs[key] = s.substr(valueStart, i - valueStart);
                if (i < s.size()) ++i;
            }
        }
        pos = i;
        return true;
    }
}

enum class ColorStatus { Ok, None, Unknown };

ColorStatus parseColor(const std::string& raw, panel_driver::Rgb& out) {
    const std::string v = lower(trim(raw));
    if (v == "none" || v == "transparent") return ColorStatus::None;

    if (!v.empty() && v[0] == '#') {
        std::string hex = v.substr(1);
        if (hex.size() == 3) {
            std::string expanded;
            for (char c : hex) expanded += std::string(2, c);
            hex = expanded;
        }
        if (hex.size() != 6) return ColorStatus::Unknown;
        char* end = nullptr;
        const unsigned long value = std::strtoul(hex.c_str(), &end, 16);
        if (end != hex.c_str() + hex.size()) return ColorStatus::Unknown;
        out = panel_driver::Rgb{static_cast<std::uint8_t>(value >> 16),
                                static_cast<std::uint8_t>((value >> 8) & 0xFF),
                                static_cast<std::uint8_t>(value & 0xFF)};
        return ColorStatus::Ok;
    }

    if (v.rfind("rgb(", 0) == 0) {
        std::size_t p = 4;
        double comp[3] = {0.0, 0.0, 0.0};
        for (int k = 0; k < 3; ++k) {
            char* end = nullptr;
            comp[k] = std::strtod(v.c_str() + p, &end);
            if (end == v.c_str() + p) return ColorStatus::Unknown;
            p = static_cast<std::size_t>(end - v.c_str());
            if (p < v.size() && v[p] == '%') {
                comp[k] *= 2.55;
                ++p;
            }
            while (p < v.size() && (isSpace(v[p]) || v[p] == ',')) ++p;
        }
        auto clampByte = [](double x) {
            return static_cast<std::uint8_t>(x < 0.0 ? 0.0 : (x > 255.0 ? 255.0 : x + 0.5));
        };
        out = panel_driver::Rgb{clampByte(comp[0]), clampByte(comp[1]), clampByte(comp[2])};
        return ColorStatus::Ok;
    }

    static const std::map<std::string, panel_driver::Rgb> named = {
        {"black", {0, 0, 0}},        {"white", {255, 255, 255}}, {"red", {255, 0, 0}},
        {"green", {0, 128, 0}},      {"lime", {0, 255, 0}},      {"blue", {0, 0, 255}},
        {"yellow", {255, 255, 0}},   {"cyan", {0, 255, 255}},    {"aqua", {0, 255, 255}},
        {"magenta", {255, 0, 255}},  {"fuchsia", {255, 0, 255}}, {"gray", {128, 128, 128}},
        {"grey", {128, 128, 128}},   {"orange", {255, 165, 0}},
    };
    const auto it = named.find(v);
    if (it == named.end()) return ColorStatus::Unknown;
    out = it->second;
    return ColorStatus::Ok;
}

// Value of a "name:" declaration inside a style attribute, or empty if absent.
std::string styleProperty(const std::string& style, const std::string& name) {
    std::size_t pos = 0;
    while (pos <= style.size()) {
        std::size_t semi = style.find(';', pos);
        if (semi == std::string::npos) semi = style.size();
        const std::string decl = trim(style.substr(pos, semi - pos));
        const std::size_t colon = decl.find(':');
        if (colon != std::string::npos && lower(trim(decl.substr(0, colon))) == name) {
            return trim(decl.substr(colon + 1));
        }
        pos = semi + 1;
    }
    return "";
}

// Value of a presentation property set on this element itself. Style takes precedence over the attribute.
std::string ownProp(const Tag& t, const std::string& name) {
    const std::string fromStyle = styleProperty(t.attr("style"), name);
    return fromStyle.empty() ? trim(t.attr(name.c_str())) : fromStyle;
}

bool parsePoints(const std::string& text, Polygon& out) {
    NumberReader reader(text);
    while (!reader.done()) {
        double xy[2];
        if (!reader.numbers(xy, 2)) return false;
        out.push_back(Point{xy[0], xy[1]});
    }
    return true;
}

void addCubic(Polygon& poly, Point p0, Point p1, Point p2, Point p3) {
    for (int i = 1; i <= kCurveSteps; ++i) {
        const double t = static_cast<double>(i) / kCurveSteps;
        const double mt = 1.0 - t;
        poly.push_back(Point{mt * mt * mt * p0.x + 3 * mt * mt * t * p1.x + 3 * mt * t * t * p2.x + t * t * t * p3.x,
                             mt * mt * mt * p0.y + 3 * mt * mt * t * p1.y + 3 * mt * t * t * p2.y + t * t * t * p3.y});
    }
}

void addQuadratic(Polygon& poly, Point p0, Point p1, Point p2) {
    for (int i = 1; i <= kCurveSteps; ++i) {
        const double t = static_cast<double>(i) / kCurveSteps;
        const double mt = 1.0 - t;
        poly.push_back(Point{mt * mt * p0.x + 2 * mt * t * p1.x + t * t * p2.x,
                             mt * mt * p0.y + 2 * mt * t * p1.y + t * t * p2.y});
    }
}

// Flattens path data into polygons. Returns false on any unsupported or malformed command.
bool parsePath(const std::string& d, std::vector<Polygon>& out) {
    NumberReader reader(d);
    Polygon cur;
    Point pos{0.0, 0.0};
    Point start{0.0, 0.0};
    char cmd = 0;

    auto finish = [&]() {
        if (cur.size() >= 2) out.push_back(cur);
        cur.clear();
    };

    while (!reader.done()) {
        char c = 0;
        if (reader.command(c)) {
            cmd = c;
        } else if (cmd == 0) {
            return false;
        }

        const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
        const Point base = rel ? pos : Point{0.0, 0.0};
        double a[6] = {0, 0, 0, 0, 0, 0};
        switch (std::toupper(static_cast<unsigned char>(cmd))) {
            case 'M':
                if (!reader.numbers(a, 2)) return false;
                finish();
                pos = Point{base.x + a[0], base.y + a[1]};
                start = pos;
                cur.push_back(pos);
                cmd = rel ? 'l' : 'L';  // Extra coordinate pairs after M are implicit lineto.
                break;
            case 'L':
                if (!reader.numbers(a, 2)) return false;
                pos = Point{base.x + a[0], base.y + a[1]};
                cur.push_back(pos);
                break;
            case 'H':
                if (!reader.numbers(a, 1)) return false;
                pos = Point{base.x + a[0], pos.y};
                cur.push_back(pos);
                break;
            case 'V':
                if (!reader.numbers(a, 1)) return false;
                pos = Point{pos.x, base.y + a[0]};
                cur.push_back(pos);
                break;
            case 'C': {
                if (!reader.numbers(a, 6)) return false;
                const Point p1{base.x + a[0], base.y + a[1]};
                const Point p2{base.x + a[2], base.y + a[3]};
                const Point p3{base.x + a[4], base.y + a[5]};
                addCubic(cur, pos, p1, p2, p3);
                pos = p3;
                break;
            }
            case 'Q': {
                if (!reader.numbers(a, 4)) return false;
                const Point p1{base.x + a[0], base.y + a[1]};
                const Point p2{base.x + a[2], base.y + a[3]};
                addQuadratic(cur, pos, p1, p2);
                pos = p2;
                break;
            }
            case 'Z':
                finish();
                pos = start;
                cur.push_back(start);
                cmd = 0;
                break;
            default:
                return false;
        }
    }
    finish();
    return true;
}

bool isContainer(const std::string& name) {
    return name == "g" || name == "svg" || name == "defs" || name == "clipPath" || name == "mask" ||
           name == "symbol" || name == "pattern";
}

bool isHiddenContainer(const std::string& name) {
    return name == "defs" || name == "clipPath" || name == "mask" || name == "symbol" || name == "pattern";
}

bool isShape(const std::string& name) {
    return name == "rect" || name == "circle" || name == "ellipse" || name == "polygon" ||
           name == "polyline" || name == "path";
}

// Builds a shape's geometry from its tag. Paint is set by the caller. On failure, reason says why.
bool buildShape(const Tag& t, Shape& out, std::string& reason) {
    const std::string& name = t.name;
    if (name == "rect") {
        out.kind = Shape::Kind::Rect;
        out.x = t.number("x");
        out.y = t.number("y");
        out.w = t.number("width");
        out.h = t.number("height");
        if (out.w <= 0.0 || out.h <= 0.0) {
            reason = "empty rect";
            return false;
        }
        return true;
    }
    if (name == "circle" || name == "ellipse") {
        out.kind = Shape::Kind::Ellipse;
        out.x = t.number("cx");
        out.y = t.number("cy");
        out.w = name == "circle" ? t.number("r") : t.number("rx");
        out.h = name == "circle" ? t.number("r") : t.number("ry");
        if (out.w <= 0.0 || out.h <= 0.0) {
            reason = "empty " + name;
            return false;
        }
        return true;
    }
    if (name == "polygon" || name == "polyline") {
        out.kind = Shape::Kind::Polygons;
        Polygon points;
        if (!parsePoints(t.attr("points"), points) || points.size() < 3) {
            reason = "needs at least 3 valid points";
            return false;
        }
        out.polygons.assign(1, points);
        return true;
    }
    if (name == "path") {
        out.kind = Shape::Kind::Polygons;
        if (!parsePath(t.attr("d"), out.polygons) || out.polygons.empty()) {
            reason = "unsupported or malformed path data";
            return false;
        }
        return true;
    }
    reason = "unknown shape";
    return false;
}

bool insidePolygons(const std::vector<Polygon>& polygons, Point p) {
    bool inside = false;  // Even-odd rule across all subpaths.
    for (const Polygon& poly : polygons) {
        for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const Point a = poly[j];
            const Point b = poly[i];
            if ((a.y > p.y) != (b.y > p.y)) {
                const double xCross = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
                if (p.x < xCross) inside = !inside;
            }
        }
    }
    return inside;
}

bool contains(const Shape& s, Point p) {
    switch (s.kind) {
        case Shape::Kind::Rect:
            return p.x >= s.x && p.x <= s.x + s.w && p.y >= s.y && p.y <= s.y + s.h;
        case Shape::Kind::Ellipse: {
            const double dx = (p.x - s.x) / s.w;
            const double dy = (p.y - s.y) / s.h;
            return dx * dx + dy * dy <= 1.0;
        }
        case Shape::Kind::Polygons:
            return insidePolygons(s.polygons, p);
    }
    return false;
}

// Closed loops that trace the outline of a shape, used for stroke distance.
std::vector<Polygon> outlineLoops(const Shape& s) {
    switch (s.kind) {
        case Shape::Kind::Rect:
            return {Polygon{{s.x, s.y}, {s.x + s.w, s.y}, {s.x + s.w, s.y + s.h}, {s.x, s.y + s.h}}};
        case Shape::Kind::Ellipse: {
            Polygon loop;
            const int steps = 4 * kCurveSteps;
            for (int i = 0; i < steps; ++i) {
                const double t = 2.0 * kPi * i / steps;
                loop.push_back(Point{s.x + s.w * std::cos(t), s.y + s.h * std::sin(t)});
            }
            return {loop};
        }
        case Shape::Kind::Polygons:
            return s.polygons;
    }
    return {};
}

double distanceToSegment(Point p, Point a, Point b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0.0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.0;
    t = std::max(0.0, std::min(1.0, t));
    const double ex = a.x + t * dx - p.x;
    const double ey = a.y + t * dy - p.y;
    return std::sqrt(ex * ex + ey * ey);
}

double distanceToOutline(const Shape& s, Point p) {
    double best = INFINITY;
    for (const Polygon& loop : outlineLoops(s)) {
        if (loop.size() < 2) continue;
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Point a = loop[i];
            const Point b = loop[(i + 1) % loop.size()];
            best = std::min(best, distanceToSegment(p, a, b));
        }
    }
    return best;
}

// Fills in the viewBox from the root <svg>, falling back to width and height.
bool readViewBox(const Tag& root, Document& doc, std::string* error) {
    NumberReader reader(root.attr("viewBox"));
    double vb[4] = {0, 0, 0, 0};
    if (!root.attr("viewBox").empty() && reader.numbers(vb, 4) && vb[2] > 0.0 && vb[3] > 0.0) {
        doc.minX = vb[0];
        doc.minY = vb[1];
        doc.width = vb[2];
        doc.height = vb[3];
        return true;
    }
    doc.minX = 0.0;
    doc.minY = 0.0;
    doc.width = root.number("width");
    doc.height = root.number("height");
    if (doc.width <= 0.0 || doc.height <= 0.0) {
        return fail(error, "svg needs a viewBox or positive width and height");
    }
    return true;
}

struct Frame {
    std::string name;
    std::string fill;
    std::string stroke;
    std::string strokeWidth;
    bool hidden;
};

// Nearest value of a presentation property set on an open container, or empty if none.
std::string inheritedProp(const std::vector<Frame>& stack, std::string Frame::*field) {
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        if (!((*it).*field).empty()) return (*it).*field;
    }
    return "";
}

// Parses a stroke-width. Falls back to the SVG default of 1 when missing or invalid.
double parseStrokeWidth(const std::string& text) {
    if (text.empty()) return 1.0;
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    return end == text.c_str() || value < 0.0 ? 1.0 : value;
}

bool parseSvg(const std::string& text, Document& doc, std::string* error) {
    std::vector<Frame> stack;
    bool sawRoot = false;
    std::size_t pos = 0;
    Tag tag;
    while (nextTag(text, pos, tag)) {
        if (tag.closing) {
            if (!stack.empty() && stack.back().name == tag.name) stack.pop_back();
            continue;
        }
        if (tag.name == "svg" && !sawRoot) {
            if (!readViewBox(tag, doc, error)) return false;
            sawRoot = true;
        }

        bool hidden = false;
        for (const Frame& f : stack) hidden = hidden || f.hidden;
        if (isContainer(tag.name) && !tag.selfClosing) {
            stack.push_back(Frame{tag.name, ownProp(tag, "fill"), ownProp(tag, "stroke"),
                                  ownProp(tag, "stroke-width"), isHiddenContainer(tag.name)});
        }
        if (!isShape(tag.name) || hidden) continue;

        std::string fillText = ownProp(tag, "fill");
        if (fillText.empty()) fillText = inheritedProp(stack, &Frame::fill);
        if (fillText.empty()) fillText = "black";
        std::string strokeText = ownProp(tag, "stroke");
        if (strokeText.empty()) strokeText = inheritedProp(stack, &Frame::stroke);
        if (strokeText.empty()) strokeText = "none";
        std::string widthText = ownProp(tag, "stroke-width");
        if (widthText.empty()) widthText = inheritedProp(stack, &Frame::strokeWidth);

        panel_driver::Rgb fill{0, 0, 0};
        ColorStatus fillStatus = parseColor(fillText, fill);
        if (fillStatus == ColorStatus::Unknown) {
            std::fprintf(stderr, "svg_show: ignoring <%s> fill '%s'\n", tag.name.c_str(), fillText.c_str());
            fillStatus = ColorStatus::None;
        }
        panel_driver::Rgb stroke{0, 0, 0};
        ColorStatus strokeStatus = parseColor(strokeText, stroke);
        if (strokeStatus == ColorStatus::Unknown) {
            std::fprintf(stderr, "svg_show: ignoring <%s> stroke '%s'\n", tag.name.c_str(), strokeText.c_str());
            strokeStatus = ColorStatus::None;
        }
        if (fillStatus == ColorStatus::None && strokeStatus == ColorStatus::None) continue;

        Shape shape;
        std::string reason;
        if (!buildShape(tag, shape, reason)) {
            std::fprintf(stderr, "svg_show: skipping <%s>, %s\n", tag.name.c_str(), reason.c_str());
            continue;
        }
        shape.hasFill = fillStatus == ColorStatus::Ok;
        shape.fill = fill;
        shape.hasStroke = strokeStatus == ColorStatus::Ok;
        shape.stroke = stroke;
        shape.strokeWidth = parseStrokeWidth(widthText);
        doc.shapes.push_back(shape);
    }
    if (!sawRoot) return fail(error, "no <svg> element found");
    return true;
}

// Colour of the top-most shape painted at the SVG point. A stroke sits on top of its own fill.
// Strokes are at least minStroke wide, so thin lines do not vanish between LEDs.
bool paintAt(const Document& doc, Point p, double minStroke, panel_driver::Rgb& out) {
    for (auto it = doc.shapes.rbegin(); it != doc.shapes.rend(); ++it) {
        if (it->hasStroke && distanceToOutline(*it, p) <= std::max(it->strokeWidth, minStroke) / 2.0) {
            out = it->stroke;
            return true;
        }
        if (it->hasFill && contains(*it, p)) {
            out = it->fill;
            return true;
        }
    }
    return false;
}

// Samples every LED's centre at its normalized (u, v) and draws the SVG colour there.
// If override is set, every painted LED uses that colour instead.
void render(const Document& doc, const panel_driver::Rgb* override) {
    const double width = panel_driver::width_cm();
    const double height = panel_driver::height_cm();
    double pitchCm = 0.0;
    for (const panel_driver::Panel& p : panel_driver::panels()) {
        pitchCm = std::max(pitchCm, std::max(p.w_cm / p.pixel_w, p.h_cm / p.pixel_h));
    }
    const double minStroke = std::max(doc.width * pitchCm / width, doc.height * pitchCm / height);

    for (const panel_driver::Panel& p : panel_driver::panels()) {
        for (int row = 0; row < p.pixel_h; ++row) {
            for (int col = 0; col < p.pixel_w; ++col) {
                const double x = p.x_cm + (col + 0.5) * p.w_cm / p.pixel_w;
                const double y = p.y_cm + (p.pixel_h - row - 0.5) * p.h_cm / p.pixel_h;
                const double u = x / width;
                const double v = y / height;
                panel_driver::Rgb c{0, 0, 0};
                const Point svgPoint{doc.minX + u * doc.width, doc.minY + (1.0 - v) * doc.height};
                if (paintAt(doc, svgPoint, minStroke, c) && override) c = *override;
                panel_driver::draw(u, v, c.r, c.g, c.b);
            }
        }
    }
}

bool loadSvg(const std::string& path, Document& doc, std::string* error) {
    std::ifstream file(path);
    if (!file) return fail(error, "cannot open " + path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return parseSvg(buffer.str(), doc, error);
}

}  // namespace

int main(int argc, char** argv) {
    const char* usage = "Usage: sudo %s file.svg [--color #rrggbb]\n";
    if (argc != 2 && argc != 4) {
        std::fprintf(stderr, usage, argv[0]);
        return 2;
    }
    bool hasOverride = false;
    panel_driver::Rgb override{0, 0, 0};
    if (argc == 4) {
        if (std::string(argv[2]) != "--color") {
            std::fprintf(stderr, usage, argv[0]);
            return 2;
        }
        if (parseColor(argv[3], override) != ColorStatus::Ok) {
            std::fprintf(stderr, "svg_show: invalid --color '%s'\n", argv[3]);
            return 2;
        }
        hasOverride = true;
    }

    std::string error;
    if (!panel_driver::load("panels.json", &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }
    Document doc;
    if (!loadSvg(argv[1], doc, &error)) {
        std::fprintf(stderr, "svg failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("Loaded %zu shapes from %s\n", doc.shapes.size(), argv[1]);

    render(doc, hasOverride ? &override : nullptr);
    if (!panel_driver::start(&error)) {
        std::fprintf(stderr, "start failed: %s\n", error.c_str());
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    while (!g_stop) {
        panel_driver::present();
    }
    panel_driver::stop();
    return 0;
}
