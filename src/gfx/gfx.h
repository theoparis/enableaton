// Batched 2D renderer on OpenGL ES 2. Coordinates are logical pixels; `scale`
// maps them to device pixels. Everything on screen is drawn from primitives,
// there are no bitmap assets.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float r() const { return x + w; }
    float b() const { return y + h; }
    float cx() const { return x + w / 2; }
    float cy() const { return y + h / 2; }
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    Rect in(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    Rect in(float dx, float dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    Rect cut(const Rect& o) const;
};

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    constexpr Color() = default;
    constexpr Color(uint32_t rgb, float alpha = 1)
        : r(uint8_t(rgb >> 16)), g(uint8_t(rgb >> 8)), b(uint8_t(rgb)), a(uint8_t(alpha * 255 + .5f)) {}
    Color fade(float k) const { Color c = *this; c.a = uint8_t(float(a) * k); return c; }
};
Color mix(Color a, Color b, float t);
inline Color light(Color c, float t) { Color w(0xffffff); w.a = c.a; return mix(c, w, t); }
inline Color dark(Color c, float t) { Color k(0x000000); k.a = c.a; return mix(c, k, t); }

enum class Font { Sans, Bold, Italic, Narrow, Count };

class Gfx {
public:
    Gfx();
    ~Gfx();
    void begin(int pxW, int pxH, float scale);
    void end();

    void push(Rect clip); // intersected with the current clip
    void pop();
    Rect clip() const { return clips.back(); }

    void rect(Rect r, Color c) { quad(r, c, c, c, c); }
    void vgrad(Rect r, Color top, Color bot) { quad(r, top, top, bot, bot); }
    void hgrad(Rect r, Color left, Color right) { quad(r, left, right, right, left); }
    void quad(Rect r, Color tl, Color tr, Color br, Color bl);
    void frame(Rect r, Color c, float w = 1);          // hard-edged outline, inside r
    void bevel(Rect r, Color tl, Color br);            // 1px light/dark edges
    void round(Rect r, float rad, Color top, Color bot, float border = 0); // border>0: outline only
    void round(Rect r, float rad, Color c) { round(r, rad, c, c); }
    void circle(float x, float y, float rad, Color c) { round({x - rad, y - rad, rad * 2, rad * 2}, rad, c); }
    void circle(float x, float y, float rad, Color top, Color bot) { round({x - rad, y - rad, rad * 2, rad * 2}, rad, top, bot); }
    void ring(float x, float y, float rad, float w, Color c) { round({x - rad, y - rad, rad * 2, rad * 2}, rad, c, c, w); }
    void line(float x0, float y0, float x1, float y1, float w, Color c);
    void arc(float x, float y, float rad, float a0, float a1, float w, Color c); // radians, 0 = up, clockwise
    void tri(float x0, float y0, float x1, float y1, float x2, float y2, Color c);

    // Text is vertically centred on `cy` by cap height.
    float text(Font f, float size, float x, float cy, std::string_view s, Color c);
    float textUp(Font f, float size, float cx, float y, std::string_view s, Color c); // rotated 90° CCW, starts at y
    float width(Font f, float size, std::string_view s);
    std::string fit(Font f, float size, std::string s, float w); // ellipsise

    // Built-in stroke fonts.
    float tech(float x, float cy, float h, std::string_view s, Color c, float w = 1.2f, float slant = 0); // squarish caps
    static float techW(float h, std::string_view s);
    float lcd(float x, float cy, float h, std::string_view s, Color on, Color ghost); // 7-segment, italic
    static float lcdW(float h, std::string_view s);
    void icon(std::string_view name, float cx, float cy, float size, Color c, float w = 1.2f);

    std::vector<uint8_t> grab(int& w, int& h); // RGBA, top row first
    float scale = 1;

private:
    struct V { float x, y, u, v; Color c; float lx, ly, hx, hy, rad, border; };
    struct Glyph { float u0, v0, u1, v1; int w, h, l, t; float adv; };
    struct Impl;
    void flush();
    void applyClip();
    const Glyph* glyph(Font f, int px64, uint32_t cp);
    void sdf(float cx, float cy, float ux, float uy, float hx, float hy, float rad, float border, Color c0, Color c1);
    void strokes(std::string_view s, float x, float y, float ux, float uy, float w, Color c, float slant);
    std::vector<V> verts;
    std::vector<Rect> clips;
    std::unique_ptr<Impl> d;
    int pw = 0, ph = 0;
};
