#pragma once
// The scene thread's side of perf_fleet.hpp: where the crafts are between two frames, which are in view, and their draws.
#include "moves.hpp"
#include "../../include/perf_fleet.hpp"
#include "../../include/perf_gpu_trace.hpp"

namespace perf::scene {
// Count calls here, not when a command is recorded: a single fleet command can
// produce no draws, or many, and the same view can share one upload across draws.
struct Issued {
    gpu_trace::Counts& counts;
    size_t at;
    bool Ok(HRESULT hr) const {
        if (SUCCEEDED(hr)) return true;
        if (!counts.error) counts.error = hr, counts.errorAt = at;
        return false;
    }
    bool Discard(ID3D11DeviceContext1* c, ID3D11Resource* buffer, UINT bytes, D3D11_MAPPED_SUBRESOURCE& m) const {
        if (!Ok(c->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
        ++counts.discards;
        counts.discardBytes += bytes;   // full buffer ByteWidth, not just the prefix written
        return true;
    }
};

class Fleet {
    struct Known { uint32_t id = 0; int32_t row = -1; uint64_t serial = 0; };
    struct Pose { float from[16]; double burning; bool moves; };
    std::vector<Known> known_;
    struct Tail { float last[3]; int sections; float from, to; };   // as in Moves
    std::vector<Pose> poses_, next_;
    std::vector<Tail> tails_, next_tails_;
    ID3D11Buffer* strip_ = nullptr;
    UINT strip_room_ = 0;
    std::vector<float> now_;         // 16 per row: as seen in this picture
    uint64_t play_ = 0, placed_ = 0;   // counts the pictures
    struct View {
        uint64_t play = 0;
        std::vector<uint8_t> level;  // per row: 0 = out of view, else 1 + level
        std::vector<int> first, count;   // per class and level: in the buffer
        ID3D11Buffer* buffer = nullptr;
        UINT room = 0;
        bool filled = false;
        std::vector<int> per_set;
        int total = 0;
    } views_[8];
    std::vector<int> sums_;
    static constexpr int kChunk = 1024;
    static int Cells(const fleet::Frame& f) { return (int)f.classes->size() * fleet::kLevels; }
public:
    fleet::Frame* frame = nullptr;
    void Drop() {
        for (View& v : views_) { if (v.buffer) v.buffer->Release(); v = View{}; }
        if (frame) frame->refs.fetch_sub(1), frame = nullptr;
        if (strip_) strip_->Release(), strip_ = nullptr, strip_room_ = 0;
        known_ = {}, poses_ = {}, next_ = {}, tails_ = {}, next_tails_ = {}, now_ = {}, sums_ = {};
    }
    // the next frame's crafts, or null; `a`: how far on its way the last one was
    void Next(fleet::Frame* f, float a, float jump, Pool& pool) {
        if (!f) { if (frame) Drop(); return; }
        f->Wait();
        const int n = (int)f->rows.size();
        next_.resize(n), next_tails_.resize(f->pieces.size());
        if (known_.size() < f->rows_at) known_.resize(f->rows_at + f->rows_at / 4);
        const fleet::Frame* old = frame;
        pool.For(n, kChunk, [&](int from, int to, int) {
            for (int i = from; i < to; ++i) {
                const fleet::Row& r = f->rows[i];
                Pose& p = next_[i];
                p.moves = false, p.burning = r.burning;
                memcpy(p.from, r.world, 64);
                if (r.piece >= 0) {
                    Tail& x = next_tails_[r.piece];
                    const fleet::Piece& e = f->pieces[r.piece];
                    x.sections = e.n / 2, x.to = x.from = (float)(x.sections - 1);
                    memcpy(x.last, f->vertices[e.start + e.n - 1].p, 12);
                }
                Known& k = known_[r.at];
                if (old && k.id == r.id && k.serial == old->serial && k.row < (int)old->rows.size()) {
                    const fleet::Row& q = old->rows[k.row];
                    const Pose& o = poses_[k.row];
                    if (o.moves) Between(o.from, q.world, a, p.from); else memcpy(p.from, q.world, 64);
                    const float d[3] = {r.world[12] - p.from[12], r.world[13] - p.from[13], r.world[14] - p.from[14]};
                    bool turned = false;
                    for (int x = 0; x < 3; ++x) turned |= Dot(p.from + x * 4, r.world + x * 4) < 0;
                    p.moves = Dot(d, d) <= jump * jump && !turned && memcmp(p.from, r.world, 64);
                    if (const double was = o.burning + (q.burning - o.burning) * a; was <= r.burning && r.burning - was < 2) p.burning = was;
                    if (r.piece >= 0 && q.piece >= 0) {
                        Tail& x = next_tails_[r.piece];
                        const Tail& y = tails_[q.piece];
                        const fleet::Piece& e = f->pieces[r.piece];
                        int fresh = 0;   // the sections that came since
                        while (fresh < x.sections && memcmp(f->vertices[e.start + (x.sections - fresh) * 2 - 1].p, y.last, 12)) ++fresh;
                        if (fresh < x.sections) x.from = std::clamp((float)(x.sections - 1 - fresh) - (y.to - (y.from + (y.to - y.from) * a)), 0.f, x.to);
                    }
                }
                k = {r.id, i, f->serial};
            }
        });
        poses_.swap(next_), tails_.swap(next_tails_);
        f->refs.fetch_add(1);
        if (frame) frame->refs.fetch_sub(1);
        frame = f;
    }
    void Begin() { ++play_; }

    void Place(float alpha, Pool& pool) {
        if (placed_ == play_) return;
        placed_ = play_;
        const int n = (int)frame->rows.size();
        now_.resize((size_t)n * 16);
        pool.For(n, kChunk, [&](int from, int to, int) {
            for (int i = from; i < to; ++i) {
                const float* w = frame->rows[i].world;
                if (poses_[i].moves && alpha < 1) Between(poses_[i].from, w, alpha, &now_[(size_t)i * 16]);
                else memcpy(&now_[(size_t)i * 16], w, 64);
            }
        });
    }
    static void Planes(const float* m, float* p) {   // the four sides of the picture, pointing outwards
        for (int k = 0; k < 4; ++k) {
            const int axis = k >> 1;
            const float s = k & 1 ? -1.f : 1.f;
            float v[4];
            for (int r = 0; r < 4; ++r) v[r] = -(m[r * 4 + 3] + s * m[r * 4 + axis]);
            const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            for (int r = 0; r < 4; ++r) p[k * 4 + r] = l > 0 ? v[r] / l : 0;
        }
    }
    // Which are in view, at which level, and in which places of the buffers.
    View& See(const fleet::Look& look, const Camera& camera, float alpha, Pool& pool) {
        View& v = views_[look.view & 7];
        if (v.play == play_) return v;
        v.play = play_, v.filled = false;
        Place(alpha, pool);
        float planes[16], eye[3];
        memcpy(planes, look.planes, 64), memcpy(eye, look.eye, 12);
        if (look.main && camera.good) Planes(camera.vp, planes), memcpy(eye, camera.position, 12);
        const auto& classes = *frame->classes;
        const int n = (int)frame->rows.size(), cells = Cells(*frame), chunks = (n + kChunk - 1) / kChunk;
        v.level.resize(n), sums_.assign((size_t)chunks * cells, 0);
        pool.For(n, kChunk, [&](int from, int to, int) {
            int* sums = &sums_[(size_t)(from / kChunk) * cells];
            for (int i = from; i < to; ++i) {
                const fleet::Row& r = frame->rows[i];
                const float* w = &now_[(size_t)i * 16];
                const fleet::Class* c = r.cls == fleet::kNoClass ? nullptr : classes[r.cls].get();
                float at[3] = {w[12], w[13], w[14]}, radius = 20, reach = 1e30f;
                if (c) {
                    float longest = 0;
                    for (int k = 0; k < 3; ++k) longest = std::max(longest, Dot(w + k * 4, w + k * 4)), at[k] += c->sphere[0] * w[k] + c->sphere[1] * w[4 + k] + c->sphere[2] * w[8 + k];
                    radius = std::sqrt(longest) * c->sphere[3], reach = c->reach;
                }
                const float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
                bool in = reach > Dot(d, d);
                for (int k = 0; in && k < 4; ++k) in = !(Dot(planes + k * 4, at) + planes[k * 4 + 3] > radius);
                v.level[i] = 0;
                if (!in) continue;
                int level = 0;
                if (c) {
                    level = c->lods - 1;
                    const float e[3] = {w[12] - eye[0], w[13] - eye[1], w[14] - eye[2]}, far2 = Dot(e, e);
                    for (int l = (int)c->lod.size() - 1; l >= 0; --l) if (far2 >= c->lod[l]) { level = l; break; }
                    if (level < fleet::kLevels) ++sums[r.cls * fleet::kLevels + level];
                }
                v.level[i] = (uint8_t)(1 + level);
            }
        });
        v.first.assign(cells, 0), v.count.assign(cells, 0);
        for (int ch = 0; ch < chunks; ++ch) for (int k = 0; k < cells; ++k) { int& s = sums_[(size_t)ch * cells + k]; const int m = s; s = v.count[k], v.count[k] += m; }
        int at = 0;
        for (int k = 0; k < cells; ++k) v.first[k] = at, at += v.count[k];
        v.total = at;
        return v;
    }
    bool Fill(View& v, ID3D11Device* device, ID3D11DeviceContext1* c, Pool& pool, Issued issued) {
        if (v.filled) return true;
        if (!v.total) return false;
        const UINT need = (UINT)v.total * fleet::kElement;
        if (v.room < need || v.room > need * 8 + (1 << 20)) {
            if (v.buffer) v.buffer->Release(), v.buffer = nullptr;
            const D3D11_BUFFER_DESC d{(need + need / 4 + 0xffff) & ~0xffffu, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
            v.room = 0;
            if (!issued.Ok(device->CreateBuffer(&d, nullptr, &v.buffer))) { v.buffer = nullptr; return false; }
            v.room = d.ByteWidth;
        }
        D3D11_MAPPED_SUBRESOURCE m;
        if (!issued.Discard(c, v.buffer, v.room, m)) return false;
        const auto& classes = *frame->classes;
        const int n = (int)frame->rows.size(), cells = Cells(*frame);
        const bool ok = pool.For(n, kChunk, [&](int from, int to, int) {
            const int* sums = &sums_[(size_t)(from / kChunk) * cells];
            std::vector<int> at(cells);
            for (int k = 0; k < cells; ++k) at[k] = v.first[k] + sums[k];
            alignas(16) unsigned char e[fleet::kElement];
            for (int i = from; i < to; ++i) {
                const fleet::Row& r = frame->rows[i];
                if (!v.level[i] || r.cls == fleet::kNoClass || v.level[i] > fleet::kLevels) continue;
                const fleet::Class& k = *classes[r.cls];
                memcpy(e, k.element, sizeof e), memcpy(e, &now_[(size_t)i * 16], 64);
                const float age = k.per_age != k.per_age ? 0.f : k.per_age * r.age;
                memcpy(e + 88, &age, 4);
                auto* to16 = (__m128i*)((uint8_t*)m.pData + (size_t)at[r.cls * fleet::kLevels + v.level[i] - 1]++ * fleet::kElement);
                for (int q = 0; q < fleet::kElement / 16; ++q) _mm_stream_si128(to16 + q, ((const __m128i*)e)[q]);
            }
            _mm_sfence();
        });
        c->Unmap(v.buffer, 0);
        return v.filled = ok;
    }
    void Hulls(const fleet::Look& look, const CraftDraw& d, const Camera& camera, float alpha, ID3D11Device* device, ID3D11DeviceContext1* c, Pool& pool, Issued issued) {
        if (!frame || frame->rows.empty() || d.cls >= (int)frame->classes->size()) return;
        View& v = See(look, camera, alpha, pool);
        const int cell = d.cls * fleet::kLevels + d.level, n = v.count[cell];
        if (!n || !Fill(v, device, c, pool, issued)) return;
        const int step = d.instanced ? fleet::kInstances : 1;
        for (int i = 0; i < n; i += step) {
            const int part = std::min(step, n - i);
            const UINT at = (UINT)(v.first[cell] + i) * (fleet::kElement / 16), size = (UINT)part * (fleet::kElement / 16);
            if (d.stages & 2) c->VSSetConstantBuffers1(1, 1, &v.buffer, &at, &size), ++issued.counts.cb1;
            if (d.stages & 1) c->PSSetConstantBuffers1(1, 1, &v.buffer, &at, &size), ++issued.counts.cb1;
            if (d.instanced) c->DrawIndexedInstanced(d.indices, (UINT)part, 0, 0, 0);
            else c->DrawIndexed(d.indices, 0, 0);
            ++issued.counts.draws;
        }
    }
    // the records of the flames in view, every set from its own place on
    void Records(const fleet::Look& look, const FlameSets& s, ID3D11Buffer* to, UINT bytes, const Camera& camera, float alpha, ID3D11DeviceContext1* c, Pool& pool, Issued issued) {
        if (!frame) return;
        View& v = See(look, camera, alpha, pool);
        const int n = (int)frame->rows.size(), sets = (int)s.first.size(), chunks = (n + kChunk - 1) / kChunk;
        std::vector<int> sums((size_t)chunks * sets, 0);
        pool.For(n, kChunk, [&](int from, int end, int) {
            int* p = &sums[(size_t)(from / kChunk) * sets];
            for (int i = from; i < end; ++i) if (v.level[i] && frame->rows[i].set && frame->rows[i].set < sets) ++p[frame->rows[i].set];
        });
        v.per_set.assign(sets, 0);
        for (int ch = 0; ch < chunks; ++ch) for (int k = 0; k < sets; ++k) { int& x = sums[(size_t)ch * sets + k]; const int m = x; x = v.per_set[k], v.per_set[k] += m; }
        for (int k = 0; k < sets; ++k) v.per_set[k] = std::min(v.per_set[k], (k + 1 < sets ? s.first[k + 1] : s.room) - s.first[k]);
        D3D11_MAPPED_SUBRESOURCE m;
        if (!issued.Discard(c, to, bytes, m)) { v.per_set.assign(sets, 0); return; }
        auto* out = (exhaust::Record*)m.pData;
        pool.For(n, kChunk, [&](int from, int end, int) {
            int* p = &sums[(size_t)(from / kChunk) * sets];
            for (int i = from; i < end; ++i) {
                const fleet::Row& r = frame->rows[i];
                if (!v.level[i] || !r.set || r.set >= sets) continue;
                const int nth = p[r.set]++;
                if (nth >= v.per_set[r.set]) continue;
                out[s.first[r.set] + nth] = exhaust::Pack(*(const exhaust::Matrix*)&now_[(size_t)i * 16], poses_[i].burning + (r.burning - poses_[i].burning) * alpha, r.seed);
            }
        });
        c->Unmap(to, 0);
    }
    // all trails as one strip: those behind stay as they are, the newest sections come out as the craft gets there
    void Trails(float alpha, ID3D11Device* device, ID3D11DeviceContext1* c, Pool& pool, Issued issued) {
        if (!frame || frame->pieces.empty()) return;
        const UINT need = (UINT)(frame->vertices.size() * sizeof(fleet::Vertex));
        if (strip_room_ < need || strip_room_ > need * 8 + (1 << 20)) {
            if (strip_) strip_->Release(), strip_ = nullptr;
            const D3D11_BUFFER_DESC d{(need + need / 4 + 0xffff) & ~0xffffu, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
            strip_room_ = 0;
            if (!issued.Ok(device->CreateBuffer(&d, nullptr, &strip_))) { strip_ = nullptr; return; }
            strip_room_ = d.ByteWidth;
        }
        D3D11_MAPPED_SUBRESOURCE m;
        if (!issued.Discard(c, strip_, strip_room_, m)) return;
        const auto* v = frame->vertices.data();
        auto* o = (fleet::Vertex*)m.pData;
        const auto& pieces = frame->pieces;
        const auto tip = [&](const Tail& x) { return x.from + (x.to - x.from) * std::min(alpha, 1.f); };
        const auto of = [&](int i, int k) {   // vertex k of a trail as it is seen now
            const Tail& x = tails_[i];
            const float t = tip(x);
            const int whole = (int)t, start = pieces[i].start;
            fleet::Vertex r = v[start + k];
            if (k / 2 > whole) {
                const fleet::Vertex &a = v[start + whole * 2 + (k & 1)], &b = v[start + std::min(whole + 1, x.sections - 1) * 2 + (k & 1)];
                for (int d = 0; d < 3; ++d) r.p[d] = a.p[d] + (b.p[d] - a.p[d]) * (t - whole);
            }
            return r;
        };
        pool.For((int)pieces.size(), 1024, [&](int from, int to, int) {
            for (int i = from; i < to; ++i) {
                const fleet::Piece& p = pieces[i];
                if (i) o[p.start - 2] = of(i - 1, pieces[i - 1].n - 1), o[p.start - 1] = of(i, 0);
                const int still = std::min(p.n, ((int)tip(tails_[i]) + 1) * 2);
                memcpy(o + p.start, v + p.start, (size_t)still * sizeof(fleet::Vertex));
                for (int k = still; k < p.n; ++k) o[p.start + k] = of(i, k);
            }
        });
        c->Unmap(strip_, 0);
        const UINT stride = sizeof(fleet::Vertex), zero = 0;
        c->IASetVertexBuffers(0, 1, &strip_, &stride, &zero);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        c->Draw((UINT)(pieces.back().start + pieces.back().n), 0);
        ++issued.counts.draws;
    }
    int Flames(int view, int set) const {
        const View& v = views_[view & 7];
        return v.play == play_ && set < (int)v.per_set.size() ? v.per_set[set] : 0;
    }
};
}  // namespace perf::scene
