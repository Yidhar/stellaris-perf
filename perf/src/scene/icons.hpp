#pragma once
#include "tape.hpp"
#include <cmath>
#include <algorithm>

namespace perf::scene::icons {
// Anchors and screen coordinates only; the worker never owns a pointer into the UI.
struct Pixel { float x, y; };
inline bool Project(const Camera& c, const Point& p, float w, float h, Pixel& pixel, bool column = false) {
    const auto col = [&](int i) { auto* m = c.vp + i; return p.x*m[0] + p.y*m[4] + p.z*m[8] + m[12]; };
    const float d = col(3);
    if (!(d > 1e-5f) || !std::isfinite(d)) return false;
    pixel = {(1 + col(0) / d) * (.5f * w), (1 - col(1) / d) * (.5f * h)};
    // A visible stack can have members whose *individual* centres
    // are just outside the viewport. They still contribute to its mean.
    // Never do this for a lone off-screen icon, a pole or a rear point.
    if (column) return std::abs(pixel.x-.5f*w)<w && std::abs(pixel.y-.5f*h)<h;
    return pixel.x >= 0 && pixel.x < w && pixel.y >= 0 && pixel.y < h;
}
inline Point Mix(Point a, Point b, float u) {
    return {a.x + (b.x-a.x)*u, a.y + (b.y-a.y)*u, a.z + (b.z-a.z)*u};
}

struct Path {
    struct Link {
        Anchor key;
        Point from;
        bool pair;
        Pixel delta;
        Pixel source;
        bool eligible;
    };
    static constexpr unsigned buckets = 2 * Max;
    struct Frame {
        Link entries[Max];
        unsigned short table[buckets];
        unsigned count;
        Link* find(uint64_t id, int add = 0) {
            unsigned i = unsigned(((id ^ (id >> 32)) * 11400714819323198485ull) >> 32) % buckets;
            while (table[i]) {
                auto& item = entries[table[i]-1];
                if (item.key.id == id) return &item;
                i = (i+1)%buckets;
            }
            table[i] = static_cast<unsigned short>(add);
            return nullptr;
        }
    } frames[2]{};
    unsigned index = 0;
    uint64_t serial = 0;
    int system = -1;
    float width = 0, height = 0;
    Camera previous{};
    // Only the homogeneous screen transform matters here. Near/far depth
    // terms do not enter (x/w, y/w), and a bitwise matrix comparison would
    // also reject insignificant roundoff during camera motion.
    static bool Compatible(const Camera& a, const Camera& b) {
        for (int j=0; j<16; ++j) {
            if (j%4 == 2) continue;
            if (!(std::abs(a.proj[j]-b.proj[j]) <= 1e-4f * (1.f+std::abs(b.proj[j])))) return false;
        }
        return true;
    }
    void Next(const Tape& t, float u, bool moving) {
        auto& old = frames[index];
        auto& out = frames[index ^= 1];
        out.count = 0;
        const auto& z = t.icons;
        // A camera cut suppressed by CameraPath must not turn into a long UI flight.
        const bool match = serial && serial+1 == t.serial && previous.good && system == t.camera.system &&
            z.w == width && z.h == height && Compatible(previous, t.camera) &&
            (moving || !memcmp(previous.view, t.camera.view, sizeof previous.view));
        system = t.camera.system;
        serial = t.serial;
        previous = t.camera;
        width = z.w;
        height = z.h;
        if (!t.camera.good || system == -1 || !z.n || z.n > Max || z.bad ||
            !(width > 0 && width <= 16384 && height > 0 && height <= 16384)) {
            serial = 0;
            return;
        }
        memset(out.table, 0, sizeof out.table);
        // First index *all* identities, including members contributing to
        // the centre but having no Draw of their own. Reject duplicates.
        for (unsigned i = 0; i < z.n; ++i) {
            auto& e = out.entries[i];
            const auto& g = z.groups[i];
            e = {g, g.p, false, {}, {}, false};
            if (!g.id || (g.count == 1 && !g.drawn) || !Project(t.camera, g.p, width, height, e.source, g.count>1)) continue;
            const float a = g.weight*g.weight;
            const float x = e.source.x + (g.sx-e.source.x)*a;
            const float y = e.source.y + (g.sy-e.source.y)*a;
            // The game retains the old screen target for subpixel motion.
            if (!(std::abs(x-g.x)<=1.5f && std::abs(y-g.y)<=1.5f)) continue;
            if (auto* duplicate = out.find(g.id, i+1)) {
                duplicate->eligible = false;
                continue;
            }
            e.eligible = true;
        }
        for (unsigned i=0; i<z.n;) {
            auto* col = out.entries+i;
            const unsigned n = col->key.count;
            if (!n || n>z.n-i) { serial = 0; return; }
            bool valid = true;
            for (unsigned j=0; j<n; ++j)
                if (!col[j].eligible || col[j].key.row!=j || col[j].key.count!=n) valid=false;
            bool pair = match && valid;
            // Pair the members, not a transient stack address or row number.
            // On a reorder take the entire new layout atomically; interpolate
            // only the common displacement. Never tween one row past another.
            for (unsigned j=0; j<n && pair; ++j) {
                auto& e = col[j];
                const auto& g = e.key;
                const auto* p = old.find(g.id);
                if (!p || !p->eligible || p->key.dx!=g.dx || p->key.dy!=g.dy) {
                    pair = false;
                    break;
                }
                const auto& q = p->key.p;
                const float dx = q.x-g.p.x, dy = q.y-g.p.y, dz = q.z-g.p.z;
                if (!(dx*dx + dy*dy + dz*dz <= 60.f * 60.f)) pair = false;
                e.from = p->pair ? Mix(p->from, q, u) : q;
            }
            for (unsigned j=0; j<n; ++j) {
                col[j].pair = pair;
                if (!pair) col[j].from = col[j].key.p;
                // Invalid peers veto motion for this group now. Do not
                // invalidate an otherwise good individual's next key.
            }
            i+=n;
        }
        out.count = z.n;
    }

    void At(const Camera& now, float u, bool exact) {
        auto& f = frames[index];
        for (unsigned i=0; i<f.count;) {
            auto* col = f.entries+i;
            const unsigned n = col->key.count;
            Pixel common{};
            if (col->pair) {
                // The stack centre is the arithmetic mean of the projected
                // bounds centres. With the same rows and sizes, the translation
                // is the mean of the individual projective displacements.
                // Use all depths, not one virtual depth per screen-space row.
                // Even while the native stack unfolds apply *one* translation:
                // the relative placement remains entirely the game's.
                bool moving = !exact;
                bool ok = true;
                float x = 0, y = 0;
                for (unsigned j=0; j<n; ++j) {
                    const auto& e = col[j];
                    const auto& b = e.key;
                    const Point p = Mix(e.from, b.p, u);
                    if (u<1 && memcmp(&p, &b.p, sizeof p)) moving=true;
                    Pixel a;
                    if (!Project(now,p,width,height,a,n>1)) { ok=false; break; }
                    const float k=b.weight*b.weight;
                    const float sx=e.source.x+(b.sx-e.source.x)*k;
                    const float sy=e.source.y+(b.sy-e.source.y)*k;
                    x += a.x-e.source.x + (sx-(int(b.x)+.5f));
                    y += a.y-e.source.y + (sy-(int(b.y)+.5f));
                }
                if (moving && ok && std::abs(x)<width*.45f*n && std::abs(y)<height*.45f*n)
                    common={x/n,y/n};
            }
            for (unsigned j=0; j<n; ++j) col[j].delta = common;
            i+=n;
        }
    }
};

// Local state for one uninterrupted replay. Restore on the first unrelated
// draw or state cut, and at the end. No GPU queries and no changes to a CB,
// glyph, HUD transform, engine scissor, hit box, camera or recorded bytes.
class Canvas {
    const Path* path;
    ID3D11DeviceContext1* ctx;
    const D3D11_VIEWPORT* vp = nullptr;
    const D3D11_RECT* sc = nullptr;
    unsigned current = 0;
    bool shifted = false;
public:
    Canvas(const Path* p, ID3D11DeviceContext1* r) : path(p), ctx(r) {}
    void Reset() {
        if (current) {
            ctx->RSSetViewports(1, vp);
            if (shifted) ctx->RSSetScissorRects(1, sc);
            current = 0;
            shifted = false;
        }
    }
    void State(const Cmd& c) {
        Reset();
        if (c.op == kClearState) vp = nullptr, sc = nullptr;
        if (c.op == kViewports) vp = c.a == 1 ? static_cast<const D3D11_VIEWPORT*>(c.p) : nullptr;
        if (c.op == kScissors) sc = c.a == 1 ? static_cast<const D3D11_RECT*>(c.p) : nullptr;
    }
    void Draw(unsigned tag) {
        if (current == tag) return;
        Reset();
        if (!path || !tag || !vp || tag > path->frames[path->index].count) return;
        const auto d = path->frames[path->index].entries[tag-1].delta;
        if (d.x == 0 && d.y == 0) return;
        auto v = *vp;
        v.TopLeftX += d.x;
        v.TopLeftY += d.y;
        current = tag;
        ctx->RSSetViewports(1, &v);
        if (sc && (sc->left || sc->top || sc->right != LONG(v.Width) || sc->bottom != LONG(v.Height))) {
            // Subpixel snapping, then the same top-left edge rule as the rasterizer.
            const auto edge = [](float a) {
                constexpr double sub = 1 << D3D11_SUBPIXEL_FRACTIONAL_BIT_COUNT;
                return LONG(std::ceil(std::nearbyint(a * sub) / sub - .5));
            };
            const LONG x = edge(d.x), y = edge(d.y);
            D3D11_RECT s{sc->left+x,sc->top+y,sc->right+x,sc->bottom+y};
            ctx->RSSetScissorRects(1,&s);
            shifted = true;
        }
    }
};
} // namespace perf::scene::icons
