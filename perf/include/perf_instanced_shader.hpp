// Turns one vertex + pixel shader pair of the engine into its instanced form, as text. The per-object constant buffer (b1)
// becomes an array of 256 elements of 256 bytes, the vertex shader picks its element by SV_InstanceID and hands the index on.
#pragma once
#include <string>
#include <vector>
#include <cctype>
#include <cstring>
#include <d3dcompiler.h>
namespace perf::shaders {
struct Field {
    std::string type, name;
    int count = 0, offset = 0;
};
inline bool word(char c) { return isalnum((unsigned char)c) || c == '_'; }
// comments become blanks, so that positions stay
inline std::string bare(const std::string& s) {
    std::string r = s;
    size_t i = 0;
    while (i + 1 < r.size()) {
        if (r[i] == '/' && r[i + 1] == '/') {
            while (i < r.size() && r[i] != '\n') r[i++] = ' ';
        } else if (r[i] == '/' && r[i + 1] == '*') {
            while (i + 1 < r.size() && !(r[i] == '*' && r[i + 1] == '/')) {
                if (r[i] != '\n') r[i] = ' ';
                i++;
            }
            r[i] = r[i + 1] = ' ';
            i += 2;
        } else
            i++;
    }
    return r;
}
inline bool fields(const std::string& body, std::vector<Field>& f, int& size, std::string& why) {
    size_t i = 0;
    int at = 0;
    while (true) {
        size_t e = body.find(';', i);
        if (e == std::string::npos) break;
        std::string d = body.substr(i, e - i);
        i = e + 1;
        Field x;
        size_t a = 0;
        while (a < d.size() && isspace((unsigned char)d[a])) a++;
        size_t b = a;
        while (b < d.size() && word(d[b])) b++;
        x.type = d.substr(a, b - a);
        while (b < d.size() && isspace((unsigned char)d[b])) b++;
        a = b;
        while (b < d.size() && word(d[b])) b++;
        x.name = d.substr(a, b - a);
        while (b < d.size() && isspace((unsigned char)d[b])) b++;
        if (b < d.size()) {
            if (d[b] != '[') {
                why = "field: " + d;
                return false;
            }
            x.count = atoi(d.c_str() + b + 1);
            if (x.count < 1) {
                why = "array: " + d;
                return false;
            }
        }
        const std::string& t = x.type;
        int bytes = t == "float4x4"                                ? 64
                    : t == "float4" || t == "int4" || t == "uint4" ? 16
                    : t == "float3"                                ? 12
                    : t == "float2"                                ? 8
                    : t == "float" || t == "int" || t == "uint"    ? 4
                                                                   : 0;
        if (!bytes || x.name.empty()) {
            why = "type: " + d;
            return false;
        }
        if (x.count || bytes == 64 || at % 16 + bytes > 16) at = (at + 15) & ~15;
        x.offset = at;
        at += x.count ? (x.count - 1) * ((bytes + 15) & ~15) + bytes : bytes;
        f.push_back(x);
    }
    size = (at + 15) & ~15;
    if (f.empty() || f[0].name != "WorldMatrix" || size > 256) {
        why = "unexpected constants";
        return false;
    }
    return true;
}
inline bool transform(const std::string& src, bool pixel, std::string& out, std::vector<Field>& f, std::string& why) {
    const std::string s = bare(src);
    size_t c = s.find("cbuffer dx11_cb1");
    if (c == std::string::npos || s.find("cbuffer dx11_cb1", c + 1) != std::string::npos) {
        why = "no b1";
        return false;
    }
    const size_t o = s.find('{', c), e = s.find('}', c);
    if (o == std::string::npos || e == std::string::npos || s.substr(c, o - c).find("register(b1)") == std::string::npos) {
        why = "b1 form";
        return false;
    }
    int size = 0;
    if (!fields(s.substr(o + 1, e - o - 1), f, size, why)) return false;
    // main( ... ) [: semantic]
    size_t m = 0, q = std::string::npos;
    int found = 0;
    while ((m = s.find("main", m)) != std::string::npos) {
        size_t k = m + 4;
        while (k < s.size() && isspace((unsigned char)s[k])) k++;
        if (m && !word(s[m - 1]) && k < s.size() && s[k] == '(') {
            q = m;
            found++;
        }
        m += 4;
    }
    if (found != 1) {
        why = "main";
        return false;
    }
    size_t po = s.find('(', q), pe = po;
    int depth = 0;
    for (; pe < s.size(); pe++) {
        if (s[pe] == '(') depth++;
        if (s[pe] == ')' && !--depth) break;
    }
    size_t bo = s.find('{', pe);
    if (bo == std::string::npos) {
        why = "main body";
        return false;
    }
    std::string params = s.substr(po + 1, pe - po - 1), sem = s.substr(pe + 1, bo - pe - 1);
    size_t r1 = q;
    while (r1 && isspace((unsigned char)s[r1 - 1])) r1--;
    size_t r0 = r1;
    while (r0 && word(s[r0 - 1])) r0--;
    const std::string ret = s.substr(r0, r1 - r0);
    // exactly one parameter, a structure
    if (params.find(',') != std::string::npos || params.find(':') != std::string::npos) {
        why = "parameters";
        return false;
    }
    size_t n1 = params.size();
    while (n1 && isspace((unsigned char)params[n1 - 1])) n1--;
    size_t n0 = n1;
    while (n0 && word(params[n0 - 1])) n0--;
    const std::string arg = params.substr(n0, n1 - n0);
    if (arg.empty() || ret.empty()) {
        why = "names";
        return false;
    }
    std::string b = "struct SpObject\n{\n";
    for (auto& x : f)
        b += "\t" + x.type + " sp_" + x.name + (x.count ? "[" + std::to_string(x.count) + "]" : "") +
             ";\n";  // other names: the compiler does not expand a macro that names itself
    if (size < 256) b += "\n\tfloat4 sp_pad[" + std::to_string((256 - size) / 16) + "];\n";
    b += "};\ncbuffer dx11_cb1 : register(b1)\n{\n\tSpObject sp_objects[256];\n}\nstatic uint sp_index;\n";
    for (auto& x : f) b += "#define " + x.name + " sp_objects[sp_index].sp_" + x.name + "\n";
    size_t after = e + 1;
    if (after < s.size() && s[after] == ';') after++;
    std::string t;
    if (pixel)
        t = "\n" + ret + " main(" + params + ", nointerpolation uint sp_in : SPINDEX)" + sem + "\n{\n\tsp_index = sp_in;\n\treturn sp_main(" + arg + ");\n}\n";
    else {
        if (sem.find(':') != std::string::npos) {
            why = "output semantic";
            return false;
        }
        t = "\nstruct SpOut { " + ret + " o; nointerpolation uint sp_out : SPINDEX; };\nSpOut main(" + params +
            ", uint sp_id : SV_InstanceID)\n{\n\tsp_index = sp_id;\n\tSpOut r;\n\tr.o = sp_main(" + arg + ");\n\tr.sp_out = sp_id;\n\treturn r;\n}\n";
    }
    // a pixel shader's own function must not carry the semantic any more
    out = src.substr(0, c) + b + src.substr(after, q - after) + "sp_main" + src.substr(q + 4, pe + 1 - q - 4) +
          (pixel ? std::string("\n") : src.substr(pe + 1, bo - pe - 1)) + src.substr(bo) + t;
    return true;
}
// the compiled buffer has every field where the engine writes it
inline bool layout(ID3DBlob* b, const std::vector<Field>& f, std::string& why) {
    ID3D11ShaderReflection* r = nullptr;
    if (FAILED(D3DReflect(b->GetBufferPointer(), b->GetBufferSize(), __uuidof(ID3D11ShaderReflection), (void**)&r))) {
        why = "reflect";
        return false;
    }
    bool ok = true;
    D3D11_SHADER_BUFFER_DESC d{};
    auto cb = r->GetConstantBufferByName("dx11_cb1");
    if (SUCCEEDED(cb->GetDesc(&d))) {  // absent when the shader never reads it
        auto v = cb->GetVariableByIndex(0)->GetType();
        ok = d.Size == 65536;
        for (size_t i = 0; ok && i < f.size(); i++) {
            D3D11_SHADER_TYPE_DESC t{};
            ok = SUCCEEDED(v->GetMemberTypeByIndex((UINT)i)->GetDesc(&t)) && (int)t.Offset == f[i].offset && "sp_" + f[i].name == v->GetMemberTypeName((UINT)i);
        }
        if (!ok) why = "layout";
    }
    r->Release();
    return ok;
}
inline ID3DBlob* build(const std::string& src, bool pixel, UINT flags, std::string& why) {
    std::string t;
    std::vector<Field> f;
    if (!transform(src, pixel, t, f, why)) return nullptr;
    ID3DBlob *b = nullptr, *e = nullptr;
    const HRESULT h = D3DCompile(t.data(), t.size(), nullptr, nullptr, nullptr, "main", pixel ? "ps_5_0" : "vs_5_0", flags, 0, &b, &e);
    if (FAILED(h)) {
        why = e ? std::string((char*)e->GetBufferPointer()).substr(0, 300) : "compile";
        for (char& c : why)
            if (c == '\n' || c == ',' || c == '"') c = ' ';
        if (b) b->Release();
        b = nullptr;
    }
    if (e) e->Release();
    if (b && !layout(b, f, why)) {
        b->Release();
        b = nullptr;
    }
    return b;
}
}  // namespace perf::shaders
