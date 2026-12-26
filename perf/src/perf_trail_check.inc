// craft_trail_batch=2. Included by perf_trails.cpp.
// Every frame: the triangles of the joined strips against those of the crafts' strips, one by one in drawing order.
// Every kDeep-th frame: what is in the crafts' own buffers on the GPU against the vertices joined here, and the picture
// drawn the engine's way against the joined one, on copies of the bound render target.

constexpr int kDeep = 25;
int g_deep = 0;
bool g_checking = false;   // the frame before was checked too

bool Equal(const Vertex& a, const Vertex& b) { return !memcmp(&a, &b, sizeof a); }
// The next triangle with three different corners; false at the end of the strip. Odd ones have the other winding.
bool Triangle(const Vertex* v, size_t n, size_t& i, const Vertex* (&t)[3]) {
    for (; i + 2 < n; ++i) {
        if (Equal(v[i], v[i + 1]) || Equal(v[i + 1], v[i + 2]) || Equal(v[i], v[i + 2])) continue;
        t[0] = &v[i], t[1] = &v[i + 1 + (i & 1)], t[2] = &v[i + 2 - (i & 1)];
        ++i;
        return true;
    }
    return false;
}

void CheckTriangles(const List& l, const std::vector<Vertex>& all, std::vector<size_t> starts) {
    starts.push_back(all.size());
    size_t chunk = 0, at = 0;
    const Vertex *a[3], *b[3];
    uint64_t bad = 0, count = 0;
    auto joined = [&]() {
        while (chunk + 1 < starts.size()) {
            if (Triangle(all.data() + starts[chunk], starts[chunk + 1] - starts[chunk], at, b)) return true;
            ++chunk, at = 0;
        }
        return false;
    };
    for (int i = 0; i < l.count; ++i) {
        const int n = Count(l.craft(i));
        size_t k = 0;
        bool same = true;
        while (n > 0 && Triangle(Vertices(l.craft(i)), n, k, a)) {
            ++count;
            same = joined() && Equal(*a[0], *b[0]) && Equal(*a[1], *b[1]) && Equal(*a[2], *b[2]) && same;
        }
        bad += !same;
    }
    bad += joined();   // one too many
    Add(g_total.checked, l.count), Add(g_total.triangles, count), Add(g_total.mismatches, bad);
}

void CheckBuffers(const List& l, ID3D11DeviceContext* d3d, ID3D11Device* device) {
    size_t vertices = 0;
    for (int i = 0; i < l.count; ++i) vertices += Count(l.craft(i)) > 0 ? Count(l.craft(i)) : 0;
    if (!vertices) return;
    D3D11_BUFFER_DESC d{(UINT)(vertices * sizeof(Vertex)), D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    ID3D11Buffer* all = nullptr;
    if (FAILED(device->CreateBuffer(&d, nullptr, &all))) { Log("craft trails: no memory for the buffer check"); return; }
    UINT at = 0;
    for (int i = 0; i < l.count; ++i) {
        const int n = Count(l.craft(i));
        if (n <= 0) continue;
        const Address b = At<Address>(l.craft(i), kBuffer);
        ID3D11Buffer* own = At<ID3D11Buffer*>(b, sdk::rt::ViewBuffer_current);
        const D3D11_BOX box{0, 0, 0, n * (UINT)sizeof(Vertex), 1, 1};
        if (own) d3d->CopySubresourceRegion(all, 0, at, 0, 0, own, 0, &box);
        at += n * (UINT)sizeof(Vertex);
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(d3d->Map(all, 0, D3D11_MAP_READ, 0, &m))) {
        const auto* p = (const Vertex*)m.pData;
        for (int i = 0; i < l.count; ++i) {
            const int n = Count(l.craft(i));
            if (n <= 0) continue;
            Add(g_total.buffers, 1);
            if (memcmp(p, Vertices(l.craft(i)), n * sizeof(Vertex))) Add(g_total.buffer_mismatches, 1);
            p += n;
        }
        d3d->Unmap(all, 0);
    }
    all->Release();
}

// Reads a texture back, every sample of it resolved the way the engine's own resolve does it.
bool Read(ID3D11Device* device, ID3D11DeviceContext* d3d, ID3D11Texture2D* from, DXGI_FORMAT format, std::vector<uint8_t>& out, UINT& pitch) {
    D3D11_TEXTURE2D_DESC d;
    from->GetDesc(&d);
    const bool samples = d.SampleDesc.Count > 1;
    ID3D11Texture2D *flat = nullptr, *staging = nullptr;
    d.SampleDesc = {1, 0}, d.MiscFlags = 0, d.MipLevels = 1, d.ArraySize = 1;
    if (samples) {
        d.Usage = D3D11_USAGE_DEFAULT, d.BindFlags = D3D11_BIND_RENDER_TARGET, d.CPUAccessFlags = 0;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &flat))) return false;
        d3d->ResolveSubresource(flat, 0, from, 0, format);
    }
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    bool ok = SUCCEEDED(device->CreateTexture2D(&d, nullptr, &staging));
    D3D11_MAPPED_SUBRESOURCE m;
    if (ok) {
        d3d->CopyResource(staging, samples ? flat : from);
        ok = SUCCEEDED(d3d->Map(staging, 0, D3D11_MAP_READ, 0, &m));
        if (ok) {
            pitch = m.RowPitch;
            out.assign((uint8_t*)m.pData, (uint8_t*)m.pData + (size_t)m.RowPitch * d.Height);
            d3d->Unmap(staging, 0);
        }
        staging->Release();
    }
    if (flat) flat->Release();
    return ok;
}

void CheckPicture(Address manager, Address context, ID3D11DeviceContext* d3d, ID3D11Device* device) {
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* depth = nullptr;
    d3d->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, targets, &depth);
    int bound = 0;
    for (auto* t : targets) bound += t != nullptr;
    ID3D11Resource* resource = nullptr;
    ID3D11Texture2D *original = nullptr, *copy[2] = {};
    ID3D11RenderTargetView* view[2] = {};
    std::vector<uint8_t> image[3];
    UINT pitch = 0;
    D3D11_TEXTURE2D_DESC d{};
    D3D11_RENDER_TARGET_VIEW_DESC v{};
    if (targets[0]) targets[0]->GetResource(&resource);
    if (resource) resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&original);
    bool ok = original != nullptr;
    if (ok) {
        original->GetDesc(&d);
        targets[0]->GetDesc(&v);
        ok = d.ArraySize == 1 && d.MipLevels == 1;
        D3D11_TEXTURE2D_DESC c = d;
        c.Usage = D3D11_USAGE_DEFAULT, c.BindFlags = D3D11_BIND_RENDER_TARGET, c.CPUAccessFlags = 0, c.MiscFlags = 0;
        for (int k = 0; ok && k < 2; ++k)
            ok = SUCCEEDED(device->CreateTexture2D(&c, nullptr, &copy[k])) && SUCCEEDED(device->CreateRenderTargetView(copy[k], &v, &view[k]));
    }
    ok = ok && Read(device, d3d, original, v.Format, image[2], pitch);
    for (int k = 0; ok && k < 2; ++k) {
        d3d->CopyResource(copy[k], original);
        d3d->OMSetRenderTargets(1, &view[k], depth);
        if (!k) g_draw(manager);
        else { Bind(manager); Submit(context); }
    }
    d3d->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, targets, depth);
    for (int k = 0; ok && k < 2; ++k) ok = Read(device, d3d, copy[k], v.Format, image[k], pitch);
    if (ok) {
        uint64_t touched = 0, differ = 0;
        for (size_t i = 0; i + 4 <= image[0].size(); i += 4) {
            touched += *(uint32_t*)&image[0][i] != *(uint32_t*)&image[2][i];
            differ += *(uint32_t*)&image[0][i] != *(uint32_t*)&image[1][i];
        }
        Add(g_total.pictures, 1), Add(g_total.pixels, touched), Add(g_total.picture_mismatches, differ != 0);
        static int told = 0;
        if (told++ < 40 || differ) {
            ID3D11DepthStencilState* s = nullptr;
            UINT ref = 0;
            D3D11_DEPTH_STENCIL_DESC z{};
            d3d->OMGetDepthStencilState(&s, &ref);
            if (s) s->GetDesc(&z), s->Release();
            ID3D11BlendState* blend = nullptr;
            float factor[4];
            UINT mask = 0;
            D3D11_BLEND_DESC bd{};
            d3d->OMGetBlendState(&blend, factor, &mask);
            if (blend) blend->GetDesc(&bd), blend->Release();
            ID3D11GeometryShader* gs = nullptr;
            d3d->GSGetShader(&gs, nullptr, nullptr);
            Log("craft trails picture: %ux%u format %d samples %u targets %d; words drawn on %llu, different %llu; blend %d src %d dst %d op %d; depth test %d write %d; "
                "geometry shader %d", d.Width, d.Height, (int)v.Format, d.SampleDesc.Count, bound, touched, differ, bd.RenderTarget[0].BlendEnable,
                bd.RenderTarget[0].SrcBlend, bd.RenderTarget[0].DestBlend, bd.RenderTarget[0].BlendOp, z.DepthEnable, z.DepthWriteMask, gs != nullptr);
            if (gs) gs->Release();
        }
    } else Log("craft trails: the picture could not be compared (%ux%u format %d targets %d)", d.Width, d.Height, (int)d.Format, bound);
    for (int k = 0; k < 2; ++k) {
        if (view[k]) view[k]->Release();
        if (copy[k]) copy[k]->Release();
    }
    if (original) original->Release();
    if (resource) resource->Release();
    for (auto* t : targets) if (t) t->Release();
    if (depth) depth->Release();
}

void Check(Address manager, const List& l) {
    Bind(manager);
    const Address context = Context();
    ID3D11DeviceContext* const d3d = At<ID3D11DeviceContext*>(context, sdk::rt::ViewContext_d3d);
    // Would mode 1 have kept the last frame's strips? Then they must be the ones joined anew here.
    static std::vector<Vertex> last;
    const bool keep = d3d == g_context && SameAsSeen(l);
    std::vector<Vertex> all;
    std::vector<size_t> starts;
    if (!Build(l, d3d, &all, &starts)) {
        Add(g_total.fallbacks, 1);
        last.clear();
        return;
    }
    if (keep && g_checking) {
        Add(g_total.reuses, 1);
        if (last.size() != all.size() || memcmp(last.data(), all.data(), all.size() * sizeof(Vertex))) Add(g_total.reuse_mismatches, 1);
    }
    last = all, g_checking = true;
    Add(g_total.frames, 1);
    CheckTriangles(l, all, starts);
    if (l.count && !(g_deep++ % kDeep)) {
        ID3D11Device* device = nullptr;
        d3d->GetDevice(&device);
        CheckBuffers(l, d3d, device);
        CheckPicture(manager, context, d3d, device);
        device->Release();
    }
}
