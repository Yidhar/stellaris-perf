#include "galaxy/world.hpp"
#include "perf_retry.hpp"
#include <cstdio>

using namespace perf::galaxy;
int main() {
    int errors{};
    auto check = [&](bool b) { if (!b) ++errors; };
    D3D11_TEXTURE2D_DESC d{};
    d.Width = 1440; d.Height = 810;
    d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    check(HalfDust(d, 2880, 1620));
    check(!HalfDust(d, 1920, 1080));
    d.SampleDesc.Count = 2;
    check(!HalfDust(d, 2880, 1620));
    d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    check(!HalfDust(d, 2880, 1620));
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    v.Texture2D.MipLevels = 1;
    check(LowSource(v, true));
    check(!LowSource(v, false));
    ++v.Texture2D.MostDetailedMip;
    check(!LowSource(v, true));

    WorldHistory h;
    WorldIssue dust{Pass::Dust, Miss::Size}, sky{Pass::Sky, Miss::Size};
    check(h.first(dust) && !h.first(dust) && h.first(sky));
    RejectRun run;
    for (int i = 0; i != 3; ++i) check(!run.record(dust.key()));
    check(!run.record(sky.key()) && !run.record(0));
    perf::retry::Backoff retry;
    unsigned submitted = 0;
    for (unsigned time = 0; time < 2000; time += 16) {
        if (!retry.Ready(time)) continue;
        ++submitted;
        if (run.record(dust.key())) check(retry.Fail(time) == 2);
    }
    check(submitted == 4 && retry.Ready(2048));
    check(retry.Fail(2048) == 4 && !retry.Ready(5000));
    h.failed = {1, 2, 3, 2880, 1620, 28, 2, 0, 1};
    h.cooling = true;
    check(!h.changed(h.failed));
    auto other = h.failed;
    other.graphics = 2;
    if (h.changed(other)) retry.Reset();
    check(retry.Ready(5000) && !h.changed(h.failed));
    h.cooling = true;
    other = h.failed;
    ++other.idler;
    check(h.changed(other));
    std::printf("galaxy world: %d failures\n", errors);
    return errors;
}
