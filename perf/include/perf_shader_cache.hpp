#pragma once
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Compiled shaders kept on disk between sessions, in one folder of the plugin's own. The name of a file is the hash of what
// the shader was made from: its text, the kind, the compile flags and the plugin's version. A file is only believed when its
// header, both hashes, the lengths and the checksum of the content agree; anything else counts as absent and is written
// anew. Nothing here can fail loudly: no folder, no rights or a full disk only mean compiling again next time.
namespace perf {
class ShaderCache {
public:
    ShaderCache() = default;
    ShaderCache(std::wstring folder, std::string version) : folder_(std::move(folder)), version_(std::move(version)) {}

    bool Load(const std::string& source, bool pixel, uint32_t flags, std::vector<uint8_t>& code) const {
        code.clear();
        if (folder_.empty()) return false;
        const Head want = Describe(source, pixel, flags);
        const HANDLE h = CreateFileW(Path(want).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        Head head{};
        LARGE_INTEGER size{};
        DWORD got = 0;
        bool ok = GetFileSizeEx(h, &size) && size.QuadPart > (LONGLONG)sizeof head && size.QuadPart < kLargest && ReadFile(h, &head, sizeof head, &got, nullptr) &&
                  got == sizeof head && head.magic == want.magic && head.key[0] == want.key[0] && head.key[1] == want.key[1] && head.source == want.source &&
                  head.bytes == size.QuadPart - (LONGLONG)sizeof head;
        if (ok) {
            code.resize(head.bytes);
            ok = ReadFile(h, code.data(), head.bytes, &got, nullptr) && got == head.bytes && Hash(code.data(), code.size(), kSeed) == head.check;
        }
        CloseHandle(h);
        if (!ok) code.clear();
        return ok;
    }

    // Written beside its place and moved there, so that nobody reads half a file.
    bool Store(const std::string& source, bool pixel, uint32_t flags, const void* code, size_t bytes) const {
        if (folder_.empty() || !bytes || bytes + sizeof(Head) >= kLargest) return false;
        const size_t cut = folder_.find_last_of(L"\\/");
        if (cut != std::wstring::npos) CreateDirectoryW(folder_.substr(0, cut).c_str(), nullptr);
        CreateDirectoryW(folder_.c_str(), nullptr);
        Head head = Describe(source, pixel, flags);
        head.bytes = (uint32_t)bytes, head.check = Hash(code, bytes, kSeed);
        const std::wstring path = Path(head), part = path + L"." + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetCurrentThreadId()) + L".part";
        const HANDLE h = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD a = 0, b = 0;
        const bool ok = WriteFile(h, &head, sizeof head, &a, nullptr) && a == sizeof head && WriteFile(h, code, (DWORD)bytes, &b, nullptr) && b == bytes;
        CloseHandle(h);
        if (ok && MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        DeleteFileW(part.c_str());
        return false;
    }

    // Keeps the folder small: the oldest of our own files go until less than half of the limit is left. Returns how many went.
    int Trim(uint64_t limit) const {
        if (folder_.empty()) return 0;
        struct File { std::wstring name; uint64_t time, bytes; };
        std::vector<File> files;
        uint64_t sum = 0;
        WIN32_FIND_DATAW d;
        const HANDLE h = FindFirstFileW((folder_ + L"\\*" + kExtension + L"*").c_str(), &d);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            files.push_back({d.cFileName, (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime, (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow});
            sum += files.back().bytes;
        } while (FindNextFileW(h, &d));
        FindClose(h);
        if (sum <= limit) return 0;
        std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.time < b.time; });
        int gone = 0;
        for (const File& f : files) {
            if (sum <= limit / 2) break;
            if (DeleteFileW((folder_ + L"\\" + f.name).c_str())) sum -= f.bytes, ++gone;
        }
        return gone;
    }
    std::wstring PathOf(const std::string& source, bool pixel, uint32_t flags) const { return Path(Describe(source, pixel, flags)); }

private:
    static constexpr uint64_t kSeed = 0xcbf29ce484222325ull, kOther = 0x9ae16a3b2f90404full;
    static constexpr LONGLONG kLargest = 8 << 20;
    static constexpr const wchar_t* kExtension = L".shader";
    struct Head {
        uint64_t magic, key[2], check;
        uint32_t source, bytes;
    };
    static uint64_t Hash(const void* p, size_t n, uint64_t h) {
        for (const uint8_t* q = (const uint8_t*)p; n--; ++q) h = (h ^ *q) * 0x100000001b3ull, h ^= h >> 29;
        return h;
    }
    Head Describe(const std::string& source, bool pixel, uint32_t flags) const {
        Head h{};
        h.magic = 0x3130524448535053ull;   // "SPSHDR01"
        h.source = (uint32_t)source.size();
        const uint32_t kind[2] = {pixel ? 1u : 0u, flags};
        for (int i = 0; i < 2; ++i) {
            uint64_t v = Hash(version_.c_str(), version_.size() + 1, i ? kOther : kSeed);
            v = Hash(kind, sizeof kind, v);
            h.key[i] = Hash(source.data(), source.size(), v);
        }
        return h;
    }
    std::wstring Path(const Head& h) const {
        wchar_t name[40];
        swprintf(name, 40, L"\\%016llx%016llx", (unsigned long long)h.key[0], (unsigned long long)h.key[1]);
        return folder_ + name + kExtension;
    }

    std::wstring folder_;
    std::string version_;
};
const ShaderCache& Shaders();   // the plugin's own, in its folder (perf_instances.cpp)
}  // namespace perf
