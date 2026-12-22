#include "gfx/gfx.h"
#include <GLES2/gl2.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fontconfig/fontconfig.h>
#include <map>
#include <numbers>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <ft2build.h>
#include FT_FREETYPE_H

namespace {
constexpr int kAtlas = 1024;

constexpr const char* kVert = R"(
attribute vec2 aPos; attribute vec2 aUV; attribute vec4 aCol; attribute vec4 aLoc; attribute vec2 aRad;
uniform vec2 uView;
varying vec2 vUV; varying vec4 vCol; varying vec4 vLoc; varying vec2 vRad;
void main() {
  vUV = aUV; vCol = aCol; vLoc = aLoc; vRad = aRad;
  gl_Position = vec4(aPos.x * uView.x - 1.0, 1.0 - aPos.y * uView.y, 0.0, 1.0);
})";

// vRad.x < 0: textured/solid. Otherwise a rounded box in device pixels.
constexpr const char* kFrag = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D uTex;
varying vec2 vUV; varying vec4 vCol; varying vec4 vLoc; varying vec2 vRad;
void main() {
  float a;
  if (vRad.x < 0.0) a = texture2D(uTex, vUV).a;
  else {
    vec2 q = abs(vLoc.xy) - vLoc.zw + vRad.x;
    float d = min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - vRad.x;
    a = clamp(0.5 - d, 0.0, 1.0);
    if (vRad.y > 0.0) a *= clamp(0.5 + d + vRad.y, 0.0, 1.0);
  }
  gl_FragColor = vec4(vCol.rgb, vCol.a * a);
})";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]{};
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("shader: ") + log);
    }
    return s;
}

std::string fontFile(const char* pattern) {
    FcPattern* p = FcNameParse(reinterpret_cast<const FcChar8*>(pattern));
    FcConfigSubstitute(nullptr, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult r;
    FcPattern* m = FcFontMatch(nullptr, p, &r);
    FcChar8* file = nullptr;
    std::string out;
    if (m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch) out = reinterpret_cast<const char*>(file);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(p);
    return out;
}

uint32_t utf8(std::string_view s, size_t& i) {
    auto b = uint8_t(s[i++]);
    if (b < 0x80) return b;
    int n = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : b >= 0xc0 ? 1 : 0;
    if (!n) return 0xfffd;
    uint32_t c = b & (0x3f >> n);
    while (n-- && i < s.size() && (uint8_t(s[i]) & 0xc0) == 0x80) c = c << 6 | (uint8_t(s[i++]) & 0x3f);
    return c;
}

// Stroke glyphs: "xyxy..." hex coordinate pairs, '|' lifts the pen.
// Letters use a 4x6 cell.
std::string_view techGlyph(char c) {
    if (c >= 'a' && c <= 'z') c = char(c - 32);
    switch (c) {
    case 'A': return "060110304146|0444";
    case 'B': return "00304142334445360600|0333";
    case 'C': return "4130100105163645";
    case 'D': return "00304145360600";
    case 'E': return "40000646|0333";
    case 'F': return "400006|0333";
    case 'G': return "41301001051636454323";
    case 'H': return "0006|4046|0343";
    case 'I': return "2026";
    case 'J': return "4045361605";
    case 'K': return "0006|400346";
    case 'L': return "000646";
    case 'M': return "0600304146|2026";
    case 'N': return "0600304146";
    case 'O': case '0': return "100105163645413010";
    case 'P': return "06003041423303";
    case 'Q': return "100105163645413010|3446";
    case 'R': return "06003041423303|2346";
    case 'S': case '5': return c == 'S' ? "413010010213334445361605" : "4000033344453606";
    case 'T': return "0040|2026";
    case 'U': return "000516364540";
    case 'V': return "0004264440";
    case 'W': return "000516364540|2026";
    case 'X': return "0046|4006";
    case 'Y': return "0002234240|2326";
    case 'Z': return "00400646";
    case '1': return "112026";
    case '2': return "01103041420646";
    case '3': return "003041423344453606|1333";
    case '4': return "300444|3236";
    case '6': return "4130100105163645443303";
    case '7': return "004026";
    case '8': return "13020110304142334445361605041333";
    case '9': return "0516364541301001021343";
    case '-': return "1333";
    case '+': return "1333|2224";
    case '.': return "2526";
    case ',': return "2516";
    case ':': return "2122|2425";
    case '/': return "0640";
    case '#': return "1006|4036|0242|0444";
    case '(': return "301236";
    case ')': return "103216";
    case '!': return "2024|2526";
    default: return "";
    }
}

// Icons use a 16x16 cell (coordinates 0..f).
std::string_view iconGlyph(std::string_view n) {
    static const std::unordered_map<std::string_view, std::string_view> t = {
        {"menu", "46c68a46|5797|6898"},
        {"pencil", "2e3ac1f46d2e|a3d6"},
        {"brush", "e18a|68ab7e2e5a68"},
        {"delete", "52a2e6eaae5e1a1652|4cc4"},
        {"mute", "1646828e4a1a16|b6fa|f6ba"},
        {"speaker", "1646828e4a1a16|b5c8bb|d3f8dd"},
        {"slip", "63286d63|a3e8ada3"},
        {"slice", "22eeae22|a2f7"},
        {"select", "2252|92e2e5|e9eebe|7e2e2b|2825"},
        {"zoom", "5292c5c99c5c292552|aaee"},
        {"magnet", "1e17437292c3f7febeb89676585e1e|1b5b|bbfb"},
        {"wrench", "1c7673c1a4c6f4d9983e1c"},
        {"playlist", "13f3fd1d13|18f8|636d|a1af"},
        {"rack", "13535d1d13|63a3ad6d63|b3f3fdbdb3|3536|8586|d5d6"},
        {"piano", "13f3fd1d13|636d|b3bd|5358|7378|a3a8|c3c8"},
        {"browser", "3292|65f5|68c8|6bfb|3ede"},
        {"mixer", "13f3fd1d13|4c49|7c75|acaa|dcd6"},
        {"undo", "73a3d6daad6d3a37|917395"},
        {"save", "22c2e4ee2e22|4e49c9ce|5255a5a2"},
        {"wave", "1838446c83abc5d8f8"},
        {"cut", "42ab|c25b|5b7c6e4e3c5b|abccbe9e8cab"},
        {"mic", "a1d1f4f7d9a97774a1|792e|992e"},
        {"note", "32b2e5ee3e32|5696|59c9|5ccc"},
        {"help", "547292b4b6898b|8d8e"},
        {"kbd", "14f4fc1c14|3637|6667|9697|c6c7|4aba"},
        {"metro", "6292de2e62|7bc3|4bcb"},
        {"scroll", "18c8|94c89c|e3ed"},
        {"blend", "1868|444c|a3e3eeaea3"},
        {"quant", "232d|737d|c3cd|18f8"},
        {"labels", "2e62ae|4a8a|d6de"},
        {"ghost", "2e2552a2d5deac8e6c2e|6567|9597"},
        {"link", "7545284b7b|95c5e8cb9b|58b8"},
        {"loop", "3a3653c3|a1c3a5|d6dabd4d|6b4d6f"},
        {"preview", "1646828e4a1a16|b5c8bb"},
        {"drum", "2543c3e5c74725|252c4eceece5|2153|e1b3"},
        {"guitar", "e198|5797a9ac8e4e2c2957"},
        {"robot", "44c4cc4c44|8481|6667|a6a7|69a9|262a|e6ea|4fcf"},
        {"keys", "13535d1d13|63a3ad6d63|b3f3fdbdb3|3538|8588|d5d8"},
        {"fx", "2d2373|2868|95ed|e59d"},
        {"stand", "1482f48614|868e|4f8ecf"},
        {"clip", "1828|353b|525e|757b|939d|b6ba|d8f8"},
        {"up", "8e82|3782d7"},
        {"back", "73287d|28b8dbde"},
        {"x", "44cc|c44c"},
        {"max", "13f3fd1d13|14f4"},
        {"plus", "838d|38d8"},
        {"swap", "25e5b2|eb2b5e"},
        {"pattern", "323dadada3"},
    };
    auto it = t.find(n);
    return it == t.end() ? std::string_view{} : it->second;
}
int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
} // namespace

struct Gfx::Impl {
    GLuint prog = 0, vbo = 0, tex = 0;
    GLint uView = -1;
    FT_Library ft = nullptr;
    FT_Face face[int(Font::Count)]{};
    int size[int(Font::Count)]{};
    std::map<std::tuple<int, int, uint32_t>, Glyph> glyphs;
    int sx = 4, sy = 0, sh = 4;
    void resetAtlas() {
        glyphs.clear();
        std::vector<uint8_t> z(size_t(kAtlas) * kAtlas, 0);
        for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) z[size_t(y * kAtlas + x)] = 255; // solid texel
        glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, kAtlas, kAtlas, 0, GL_ALPHA, GL_UNSIGNED_BYTE, z.data());
        sx = 4; sy = 0; sh = 4;
    }
};

Rect Rect::cut(const Rect& o) const {
    float x0 = std::max(x, o.x), y0 = std::max(y, o.y), x1 = std::min(r(), o.r()), y1 = std::min(b(), o.b());
    return {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
}
Color mix(Color a, Color b, float t) {
    auto m = [&](uint8_t p, uint8_t q) { return uint8_t(std::clamp(float(p) + (float(q) - float(p)) * t, 0.f, 255.f)); };
    Color c;
    c.r = m(a.r, b.r); c.g = m(a.g, b.g); c.b = m(a.b, b.b); c.a = m(a.a, b.a);
    return c;
}

Gfx::Gfx() : d(std::make_unique<Impl>()) {
    d->prog = glCreateProgram();
    glAttachShader(d->prog, compile(GL_VERTEX_SHADER, kVert));
    glAttachShader(d->prog, compile(GL_FRAGMENT_SHADER, kFrag));
    const char* names[] = {"aPos", "aUV", "aCol", "aLoc", "aRad"};
    for (GLuint i = 0; i < 5; ++i) glBindAttribLocation(d->prog, i, names[i]);
    glLinkProgram(d->prog);
    GLint ok = 0;
    glGetProgramiv(d->prog, GL_LINK_STATUS, &ok);
    if (!ok) throw std::runtime_error("shader program failed to link");
    d->uView = glGetUniformLocation(d->prog, "uView");
    glGenBuffers(1, &d->vbo);
    glGenTextures(1, &d->tex);
    glBindTexture(GL_TEXTURE_2D, d->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    d->resetAtlas();

    if (FT_Init_FreeType(&d->ft)) throw std::runtime_error("FreeType failed to start");
    const char* fonts[] = {"Tahoma,DejaVu Sans Condensed,DejaVu Sans:semicondensed", "Arial,Liberation Sans:bold", "Arial,Liberation Sans:bold:italic",
                           "Tahoma,DejaVu Sans Condensed,DejaVu Sans:semicondensed:bold"};
    for (int i = 0; i < int(Font::Count); ++i)
        if (FT_New_Face(d->ft, fontFile(fonts[i]).c_str(), 0, &d->face[i])) throw std::runtime_error("no usable sans-serif font found");
}

Gfx::~Gfx() {
    for (auto* f : d->face) FT_Done_Face(f);
    FT_Done_FreeType(d->ft);
    glDeleteTextures(1, &d->tex);
    glDeleteBuffers(1, &d->vbo);
    glDeleteProgram(d->prog);
}

void Gfx::begin(int w, int h, float s) {
    pw = w; ph = h; scale = s;
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
    glUseProgram(d->prog);
    glUniform2f(d->uView, 2.f / float(w), 2.f / float(h));
    glBindTexture(GL_TEXTURE_2D, d->tex);
    glBindBuffer(GL_ARRAY_BUFFER, d->vbo);
    struct A { GLint n; GLenum t; GLboolean norm; size_t off; };
    const A at[] = {{2, GL_FLOAT, 0, offsetof(V, x)}, {2, GL_FLOAT, 0, offsetof(V, u)}, {4, GL_UNSIGNED_BYTE, 1, offsetof(V, c)},
                    {4, GL_FLOAT, 0, offsetof(V, lx)}, {2, GL_FLOAT, 0, offsetof(V, rad)}};
    for (GLuint i = 0; i < 5; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, at[i].n, at[i].t, at[i].norm, sizeof(V), reinterpret_cast<const void*>(at[i].off));
    }
    clips.assign(1, {0, 0, float(w) / s, float(h) / s});
    applyClip();
}
void Gfx::end() { flush(); }

void Gfx::flush() {
    if (verts.empty()) return;
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(V)), verts.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(verts.size()));
    verts.clear();
}
void Gfx::applyClip() {
    Rect c = clips.back();
    int x0 = int(std::lround(c.x * scale)), y0 = int(std::lround(c.y * scale)), x1 = int(std::lround(c.r() * scale)), y1 = int(std::lround(c.b() * scale));
    glScissor(x0, ph - y1, std::max(0, x1 - x0), std::max(0, y1 - y0));
}
void Gfx::push(Rect r) { flush(); clips.push_back(clips.back().cut(r)); applyClip(); }
void Gfx::pop() { flush(); clips.pop_back(); applyClip(); }

void Gfx::quad(Rect r, Color a, Color b, Color c, Color e) {
    if (r.w <= 0 || r.h <= 0) return;
    float x0 = std::round(r.x * scale), y0 = std::round(r.y * scale), x1 = std::round(r.r() * scale), y1 = std::round(r.b() * scale);
    if (x1 <= x0) x1 = x0 + 1; // hairlines survive any zoom
    if (y1 <= y0) y1 = y0 + 1;
    constexpr float uv = 1.5f / kAtlas;
    V v[4] = {{x0, y0, uv, uv, a, 0, 0, 0, 0, -1, 0}, {x1, y0, uv, uv, b, 0, 0, 0, 0, -1, 0},
              {x1, y1, uv, uv, c, 0, 0, 0, 0, -1, 0}, {x0, y1, uv, uv, e, 0, 0, 0, 0, -1, 0}};
    for (int i : {0, 1, 2, 0, 2, 3}) verts.push_back(v[i]);
}
void Gfx::frame(Rect r, Color c, float w) {
    rect({r.x, r.y, r.w, w}, c);
    rect({r.x, r.b() - w, r.w, w}, c);
    rect({r.x, r.y + w, w, r.h - 2 * w}, c);
    rect({r.r() - w, r.y + w, w, r.h - 2 * w}, c);
}
void Gfx::bevel(Rect r, Color a, Color b) {
    rect({r.x, r.y, r.w, 1}, a);
    rect({r.x, r.y + 1, 1, r.h - 1}, a);
    rect({r.x + 1, r.b() - 1, r.w - 1, 1}, b);
    rect({r.r() - 1, r.y + 1, 1, r.h - 2}, b);
}

// Box centred at (cx,cy) with unit x-axis (ux,uy); all in device pixels.
void Gfx::sdf(float cx, float cy, float ux, float uy, float hx, float hy, float rad, float border, Color c0, Color c1) {
    float ex = hx + 1, ey = hy + 1;
    rad = std::min(rad, std::min(hx, hy));
    V v[4];
    const float q[4][2] = {{-ex, -ey}, {ex, -ey}, {ex, ey}, {-ex, ey}};
    for (int i = 0; i < 4; ++i) {
        float lx = q[i][0], ly = q[i][1];
        v[i] = {cx + lx * ux - ly * uy, cy + lx * uy + ly * ux, 0, 0, i < 2 ? c0 : c1, lx, ly, hx, hy, rad, border};
    }
    for (int i : {0, 1, 2, 0, 2, 3}) verts.push_back(v[i]);
}
void Gfx::round(Rect r, float rad, Color a, Color b, float border) {
    if (r.w <= 0 || r.h <= 0) return;
    sdf(r.cx() * scale, r.cy() * scale, 1, 0, r.w * scale / 2, r.h * scale / 2, rad * scale, border * scale, a, b);
}
void Gfx::line(float x0, float y0, float x1, float y1, float w, Color c) {
    float dx = x1 - x0, dy = y1 - y0, l = std::hypot(dx, dy);
    if (l < 1e-4f) { circle(x0, y0, w / 2, c); return; }
    float hw = std::max(w * scale, 1.f) / 2;
    sdf((x0 + x1) / 2 * scale, (y0 + y1) / 2 * scale, dx / l, dy / l, l * scale / 2 + hw * .5f, hw, hw * .5f, 0, c, c);
}
void Gfx::arc(float x, float y, float rad, float a0, float a1, float w, Color c) {
    int n = std::max(1, int(std::fabs(a1 - a0) * rad * scale / 3));
    float px = x + std::sin(a0) * rad, py = y - std::cos(a0) * rad;
    for (int i = 1; i <= n; ++i) {
        float a = a0 + (a1 - a0) * float(i) / float(n), nx = x + std::sin(a) * rad, ny = y - std::cos(a) * rad;
        line(px, py, nx, ny, w, c);
        px = nx; py = ny;
    }
}
void Gfx::tri(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
    constexpr float uv = 1.5f / kAtlas;
    for (auto [x, y] : {std::pair{x0, y0}, {x1, y1}, {x2, y2}}) verts.push_back({x * scale, y * scale, uv, uv, c, 0, 0, 0, 0, -1, 0});
}

const Gfx::Glyph* Gfx::glyph(Font f, int px64, uint32_t cp) {
    auto key = std::tuple(int(f), px64, cp);
    if (auto it = d->glyphs.find(key); it != d->glyphs.end()) return &it->second;
    auto face = d->face[int(f)];
    if (d->size[int(f)] != px64) { FT_Set_Char_Size(face, f == Font::Narrow ? px64 * 82 / 100 : px64, px64, 72, 72); d->size[int(f)] = px64; }
    if (FT_Load_Char(face, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) return nullptr;
    auto& b = face->glyph->bitmap;
    int w = int(b.width), h = int(b.rows);
    if (w + 2 > kAtlas || h + 2 > kAtlas) return nullptr;
    if (d->sx + w + 1 > kAtlas) { d->sx = 0; d->sy += d->sh + 1; d->sh = 0; }
    if (d->sy + h + 1 > kAtlas) { flush(); d->resetAtlas(); }
    if (w && h) {
        std::vector<uint8_t> tight(size_t(w * h));
        for (int y = 0; y < h; ++y) std::copy_n(b.buffer + y * b.pitch, w, tight.data() + y * w);
        glTexSubImage2D(GL_TEXTURE_2D, 0, d->sx, d->sy, w, h, GL_ALPHA, GL_UNSIGNED_BYTE, tight.data());
    }
    constexpr float k = 1.f / kAtlas;
    Glyph g{float(d->sx) * k, float(d->sy) * k, float(d->sx + w) * k, float(d->sy + h) * k, w, h,
            face->glyph->bitmap_left, face->glyph->bitmap_top, float(face->glyph->linearHoriAdvance) / 65536.f};
    d->sx += w + 1;
    d->sh = std::max(d->sh, h);
    return &(d->glyphs[key] = g);
}

float Gfx::text(Font f, float size, float x, float cy, std::string_view s, Color c) {
    int px = int(size * scale * 64);
    float pen = std::round(x * scale), base = std::round(cy * scale + size * scale * .358f), x0 = pen;
    for (size_t i = 0; i < s.size();) {
        auto* g = glyph(f, px, utf8(s, i));
        if (!g) continue;
        float a = std::round(pen) + float(g->l), b = base - float(g->t), e = a + float(g->w), h = b + float(g->h);
        V v[4] = {{a, b, g->u0, g->v0, c, 0, 0, 0, 0, -1, 0}, {e, b, g->u1, g->v0, c, 0, 0, 0, 0, -1, 0},
                  {e, h, g->u1, g->v1, c, 0, 0, 0, 0, -1, 0}, {a, h, g->u0, g->v1, c, 0, 0, 0, 0, -1, 0}};
        for (int k : {0, 1, 2, 0, 2, 3}) verts.push_back(v[k]);
        pen += g->adv;
    }
    return (pen - x0) / scale;
}
float Gfx::textUp(Font f, float size, float cx, float y, std::string_view s, Color c) {
    int px = int(size * scale * 64);
    float pen = std::round(y * scale), base = std::round(cx * scale + size * scale * .358f), y0 = pen;
    for (size_t i = 0; i < s.size();) {
        auto* g = glyph(f, px, utf8(s, i));
        if (!g) continue;
        float t = std::round(pen) - float(g->l), b = t - float(g->w), l = base - float(g->t), r = l + float(g->h);
        V v[4] = {{l, t, g->u0, g->v0, c, 0, 0, 0, 0, -1, 0}, {l, b, g->u1, g->v0, c, 0, 0, 0, 0, -1, 0},
                  {r, b, g->u1, g->v1, c, 0, 0, 0, 0, -1, 0}, {r, t, g->u0, g->v1, c, 0, 0, 0, 0, -1, 0}};
        for (int k : {0, 1, 2, 0, 2, 3}) verts.push_back(v[k]);
        pen -= g->adv;
    }
    return (y0 - pen) / scale;
}
float Gfx::width(Font f, float size, std::string_view s) {
    float w = 0;
    for (size_t i = 0; i < s.size();) if (auto* g = glyph(f, int(size * scale * 64), utf8(s, i))) w += g->adv;
    return w / scale;
}
std::string Gfx::fit(Font f, float size, std::string s, float w) {
    if (width(f, size, s) <= w) return s;
    while (!s.empty()) {
        do s.pop_back(); while (!s.empty() && (uint8_t(s.back()) & 0xc0) == 0x80);
        while (!s.empty() && (s.back() == ' ' || uint8_t(s.back()) >= 0xc0)) s.pop_back();
        if (width(f, size, s + "...") <= w) return s + "...";
    }
    return s;
}

void Gfx::strokes(std::string_view s, float x, float y, float ux, float uy, float w, Color c, float slant) {
    float px = 0, py = 0;
    bool pen = false;
    int hi = -1;
    for (char ch : s) {
        if (ch == '|') { pen = false; hi = -1; continue; }
        int v = hex(ch);
        if (v < 0) continue;
        if (hi < 0) { hi = v; continue; }
        float ny = y + float(v) * uy, nx = x + float(hi) * ux - (float(v) * uy) * slant;
        if (pen) line(px, py, nx, ny, w, c);
        px = nx; py = ny; pen = true; hi = -1;
    }
}
static float techAdv(char c, float u) {
    if (c == ' ') return u * 3;
    if (c == 'I' || c == 'i' || c == '1' || c == '.' || c == ':' || c == ',' || c == '!') return u * 3.4f;
    return u * 6;
}
// Large caps are condensed, small ones need the width to stay legible.
static float techUnit(float h) { return h / 6 * (h >= 7 ? .5f : .76f); }
float Gfx::techW(float h, std::string_view s) {
    float w = 0;
    for (char c : s) w += techAdv(c, techUnit(h));
    return w;
}
float Gfx::tech(float x, float cy, float h, std::string_view s, Color c, float w, float slant) {
    float u = h / 6, ux = techUnit(h), x0 = x;
    for (char ch : s) {
        float narrow = techAdv(ch, 1) < 4 && ch != ' ' ? ux * 1.2f : 0;
        strokes(techGlyph(ch), x - narrow + slant * h / 2, cy - h / 2, ux, u, w, c, slant);
        x += techAdv(ch, ux);
    }
    return x - x0;
}

float Gfx::lcdW(float h, std::string_view s) {
    float w = 0;
    for (char c : s) w += c == ':' || c == '.' ? h * .3f : h * .66f;
    return w;
}
float Gfx::lcd(float x, float cy, float h, std::string_view s, Color on, Color ghost) {
    // Segment bits: top, top-right, bottom-right, bottom, bottom-left, top-left, middle
    static constexpr uint8_t seg[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    float w = h * .44f, t = std::max(1.f, h * .11f), x0 = x, y = cy - h / 2, m = h / 2;
    auto sx = [&](float px, float py) { return px - (py - m) * .12f; };
    for (char ch : s) {
        if (ch == ':' || ch == '.') {
            if (ch == ':') line(sx(x + h * .1f, h * .3f), y + h * .3f, sx(x + h * .1f, h * .36f), y + h * .36f, t, on);
            float yy = ch == ':' ? h * .68f : h * .95f;
            line(sx(x + h * .1f, yy), y + yy, sx(x + h * .1f, yy + .5f), y + yy + .5f, t, on);
            x += h * .3f;
            continue;
        }
        uint8_t bits = ch >= '0' && ch <= '9' ? seg[ch - '0'] : ch == '-' ? 0x40 : 0;
        float g = t * .55f;
        const float L[7][4] = {{g, 0, w - g, 0}, {w, g, w, m - g}, {w, m + g, w, h - g}, {g, h, w - g, h}, {0, m + g, 0, h - g}, {0, g, 0, m - g}, {g, m, w - g, m}};
        for (int i = 0; i < 7; ++i) {
            Color c = bits >> i & 1 ? on : ghost;
            if (c.a) line(x + sx(L[i][0], L[i][1]), y + L[i][1], x + sx(L[i][2], L[i][3]), y + L[i][3], t, c);
        }
        x += h * .66f;
    }
    return x - x0;
}
void Gfx::icon(std::string_view n, float cx, float cy, float size, Color c, float w) {
    float u = size / 16;
    strokes(iconGlyph(n), cx - 8 * u, cy - 8 * u, u, u, w, c, 0);
}

std::vector<uint8_t> Gfx::grab(int& w, int& h) {
    w = pw; h = ph;
    std::vector<uint8_t> raw(size_t(w) * size_t(h) * 4), out(raw.size());
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    size_t row = size_t(w) * 4;
    for (size_t y = 0; y < size_t(h); ++y) std::copy_n(raw.data() + (size_t(h) - 1 - y) * row, row, out.data() + y * row);
    for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    return out;
}
