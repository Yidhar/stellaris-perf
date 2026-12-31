#pragma once
#include "recorder.hpp"

// The DX11 backend keeps its own +1 reference outside the engine's
// graphics wrapper. It must NEVER own a long-lived reference to our
// recorder. Only the thread recording this frame borrows the slot.
namespace perf::scene::imgui {

using Context = ID3D11DeviceContext;
using Draw = void (*)(void*);
struct Borrow {
    Context** slot;
    Context* original;
    Recorder* rec;
};
inline thread_local Borrow* inside{};

inline void Restore() noexcept {
    auto* p = inside;
    if (p) {
        inside = nullptr;
        if (*p->slot == p->rec) *p->slot = p->original;
    }
}

// Defensive only: on the supported build the renderer's two context
// pointers are separate. This is for a backend which DID take a reference
// during initialization. Never consume the game's own reference.
inline bool Normalize(Context** slot, Recorder& recorder) noexcept {
    if (!slot || *slot != &recorder || inside || !recorder.real) return false;
    // Last() drops exactly one extra reference by CAS, or reports that
    // there was none. Do not call Gone or release the engine's reference.
    if (recorder.count.Last()) return false;
    recorder.real->AddRef();
    *slot = recorder.real;
    return true;
}

// The game's backend restores most state itself. It clears HS/DS/CS
// without saving them and restores VS b0 as an entire buffer. Keep the
// omitted state, including an explicit b0 range. All these objects are
// already pinned by this tape, as are the class instance arrays.
struct Extra {
    struct Shader {
        void* object;
        ID3D11ClassInstance* const* classes;
        UINT count;
    } hidden[4];
    ID3D11Buffer* cb;
    UINT first, num;
    void save(const Bound& b) noexcept {
        cb = b.s[VS].cb[0];
        first = b.s[VS].first[0];
        num = b.s[VS].num[0];
        for (unsigned i = GS; i <= CS; ++i) {
            const auto& s = b.s[i];
            hidden[i-GS] = {s.shader, s.classes, s.count};
        }
    }
    void apply(Recorder& r) const {
        const auto& vs = r.now.s[VS];
        if (cb && num && (vs.cb[0] != cb || vs.first[0] != first || vs.num[0] != num))
            r.SetCb(VS, 0, 1, &cb, &first, &num);
        for (unsigned i = GS; i <= CS; ++i) {
            const auto& s = r.now.s[i];
            const auto& h = hidden[i-GS];
            if (h.object != s.shader || h.count != s.count ||
                (h.count && memcmp(h.classes, s.classes, h.count * sizeof(*s.classes))))
                r.SetSh(Stage(i), static_cast<ID3D11DeviceChild*>(h.object), h.classes, h.count);
        }
    }
};

inline unsigned Invoke(Context** slot, Recorder& recorder, Draw run, void* data) {
    auto* t = recorder.tape;
    const auto serial = t->serial;
    const size_t start = t->cmds.size();
    Extra extra;
    extra.save(recorder.now);
    // This backend releases its PS and VS class arrays but not its GS
    // elements. It clears GS before drawing anyway. Avoid handing out those
    // extra references and restore this rare state from our own snapshot.
    if (recorder.now.s[GS].count) recorder.GSSetShader(nullptr, nullptr, 0);
    Borrow scope{slot,*slot,&recorder};
    bool attached = false;
    inside = &scope;
    *slot = &recorder; // borrow, not a reference transfer
    __try {
        run(data);
    } __finally {
        // Restore even on SEH. A nested shutdown/teardown detaches first;
        // do not touch its old backend storage after that.
        attached = inside == &scope;
        if (attached) Restore();
    }
    if (!attached || t != recorder.tape || serial != t->serial) return 0;
    extra.apply(recorder);
    unsigned draws = 0;
    for (size_t i = start; i < t->cmds.size(); ++i) {
        auto op = t->cmds[i].op;
        if (op >= kDraw && op <= kDrawAuto) ++draws;
    }
    return draws;
}
} // namespace perf::scene::imgui
