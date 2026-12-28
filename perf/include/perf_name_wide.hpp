#pragma once
#include <cstdint>
#include <string_view>
namespace perf::name_ids::wide {
using DynamicFn = uint16_t* (*)(uint16_t*, void*, const void*, const void*, const void*, bool);
void Request(int mode) noexcept;
bool Requested() noexcept;
bool Active() noexcept;
bool Retained() noexcept;
void Install(uintptr_t base);
void Commit(bool applied);
void Service(bool force=false);
void Read(void*,void*);
uint16_t* DynamicGet(DynamicFn native,uintptr_t ret,uint16_t*,void*,const void*,const void*,const void*,bool);
}
