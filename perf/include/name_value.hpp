#pragma once
#include <cstdint>

// Include after the generated SDK. Match the name_width little-endian format.
namespace name_value {
struct Width { uintptr_t rva; uint32_t size; uint64_t before, after; };
struct Body { uintptr_t rva; uint32_t size, hash; };

constexpr Width wide(uintptr_t rva, uint32_t size, uint64_t before, uint64_t mov) noexcept {
    return {rva, size, before, mov | (uint64_t(sdk::rt::NameValue_Pad) << (8 * (size - 1)))};
}

inline constexpr Width widths[] = {
    wide(sdk::rt::NameValue_Width000_Rva, sdk::rt::NameValue_Width000_Size,
         sdk::rt::NameValue_Width000_Before, sdk::rt::NameValue_Width000_Mov),
    wide(sdk::rt::NameValue_Width001_Rva, sdk::rt::NameValue_Width001_Size,
         sdk::rt::NameValue_Width001_Before, sdk::rt::NameValue_Width001_Mov),
    wide(sdk::rt::NameValue_Width002_Rva, sdk::rt::NameValue_Width002_Size,
         sdk::rt::NameValue_Width002_Before, sdk::rt::NameValue_Width002_Mov),
    wide(sdk::rt::NameValue_Width003_Rva, sdk::rt::NameValue_Width003_Size,
         sdk::rt::NameValue_Width003_Before, sdk::rt::NameValue_Width003_Mov),
    wide(sdk::rt::NameValue_Width004_Rva, sdk::rt::NameValue_Width004_Size,
         sdk::rt::NameValue_Width004_Before, sdk::rt::NameValue_Width004_Mov),
};
inline constexpr Body bodies[] = {
    {sdk::rt::NameValue_Body000_Rva, sdk::rt::NameValue_Body000_Size, sdk::rt::NameValue_Body000_Hash},
    {sdk::rt::NameValue_Body001_Rva, sdk::rt::NameValue_Body001_Size, sdk::rt::NameValue_Body001_Hash},
    {sdk::rt::NameValue_Body002_Rva, sdk::rt::NameValue_Body002_Size, sdk::rt::NameValue_Body002_Hash},
    {sdk::rt::NameValue_Body003_Rva, sdk::rt::NameValue_Body003_Size, sdk::rt::NameValue_Body003_Hash},
};
static_assert(sizeof widths / sizeof *widths == sdk::rt::NameValue_WidthCount);
static_assert(sizeof bodies / sizeof *bodies == sdk::rt::NameValue_BodyCount);
} // namespace name_value
