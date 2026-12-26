// Included by perf_instances.cpp. The same pass drawn twice, by the engine and by the plugin, into the same starting picture,
// and compared byte for byte: every bound colour target and the depth buffer (a multisampled depth buffer cannot be read).

struct Shot {
    ID3D11Texture2D *live = nullptr, *start = nullptr, *engine = nullptr, *mine = nullptr;
    D3D11_TEXTURE2D_DESC d{};
    DXGI_FORMAT view{};
};
ID3D11Texture2D* Like(D3D11_TEXTURE2D_DESC d, bool staging) {
    ID3D11Texture2D* t = nullptr;
    d.MiscFlags = 0, d.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, d.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
    if (staging) d.BindFlags = 0;
    return SUCCEEDED(g_device->CreateTexture2D(&d, nullptr, &t)) ? t : nullptr;
}
int BytesPer(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        case DXGI_FORMAT_R32G8X24_TYPELESS:
        case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
            return 8;
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
            return 16;
        case DXGI_FORMAT_R16_TYPELESS:
        case DXGI_FORMAT_D16_UNORM:
            return 2;
        default:
            return 4;
    }
}
std::vector<unsigned char> Read(ID3D11Texture2D* t, DXGI_FORMAT view) {
    std::vector<unsigned char> o;
    D3D11_TEXTURE2D_DESC d;
    t->GetDesc(&d);
    ID3D11Texture2D *one = nullptr, *from = t;
    if (d.SampleDesc.Count > 1) {
        if (d.BindFlags & D3D11_BIND_DEPTH_STENCIL) return o;  // cannot be read
        auto e = d;
        e.SampleDesc = {1, 0};
        if (!(one = Like(e, false))) return o;
        g_context->ResolveSubresource(one, 0, t, 0, view);
        from = one, d.SampleDesc = {1, 0};
    }
    ID3D11Texture2D* st = Like(d, true);
    D3D11_MAPPED_SUBRESOURCE m;
    if (st) {
        g_context->CopyResource(st, from);
        if (SUCCEEDED(g_context->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
            const size_t w = (size_t)d.Width * BytesPer(d.Format);
            o.resize(w * d.Height);
            for (UINT y = 0; y < d.Height; ++y) memcpy(o.data() + y * w, (char*)m.pData + (size_t)y * m.RowPitch, w);
            g_context->Unmap(st, 0);
        }
        st->Release();
    }
    if (one) one->Release();
    return o;
}
template <class A, class B>
void Twice(A engine, B mine) {
    ID3D11RenderTargetView* rt[8] = {};
    ID3D11DepthStencilView* ds = nullptr;
    g_context->OMGetRenderTargets(8, rt, &ds);
    std::vector<Shot> v;
    const auto add = [&](ID3D11View* w, DXGI_FORMAT f) {
        ID3D11Resource* x = nullptr;
        w->GetResource(&x);
        Shot q;
        if (SUCCEEDED(x->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&q.live))) {
            q.live->GetDesc(&q.d), q.view = f;
            q.start = Like(q.d, false), q.engine = Like(q.d, false), q.mine = Like(q.d, false);
            if (q.start && q.engine && q.mine) v.push_back(q);
        }
        x->Release();
    };
    for (auto x : rt)
        if (x) {
            D3D11_RENDER_TARGET_VIEW_DESC d;
            x->GetDesc(&d);
            add(x, d.Format);
        }
    if (ds) add(ds, DXGI_FORMAT_UNKNOWN);
    for (auto& q : v) g_context->CopyResource(q.start, q.live);
    engine();
    for (auto& q : v) g_context->CopyResource(q.engine, q.live), g_context->CopyResource(q.live, q.start);
    mine();
    for (auto& q : v) g_context->CopyResource(q.mine, q.live);
    for (auto& q : v) {
        const auto a = Read(q.engine, q.view), b = Read(q.mine, q.view), c = Read(q.start, q.view);
        if (!a.empty() && a.size() == b.size() && a.size() == c.size()) {
            Count bad = 0, painted = 0;
            for (size_t i = 0; i < a.size(); ++i) bad += a[i] != b[i], painted += a[i] != c[i];
            Add(g_total.compared, 1), Add(g_total.bytes, a.size()), Add(g_total.painted, painted), Add(g_total.different, bad);
            if (bad) Log("mesh_instances: %ux%u format %d: %llu of %zu bytes differ", q.d.Width, q.d.Height, q.d.Format, bad, a.size());
        }
        q.start->Release(), q.engine->Release(), q.mine->Release(), q.live->Release();
    }
    for (auto x : rt)
        if (x) x->Release();
    if (ds) ds->Release();
}
