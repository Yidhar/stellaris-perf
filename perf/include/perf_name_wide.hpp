#pragma once
#include <cstdint>
#include <atomic>
#include <string_view>
namespace perf::name_ids::wide {
using DynamicFn = uint16_t* (*)(uint16_t*, void*, const void*, const void*, const void*, bool);
void RequestFlags(int mode) noexcept;
using FlagTest=bool(*)(const void*,void*);
extern std::atomic<bool> flagsIssued;
extern bool verifyFlags;
bool CheckWideStatic(const void*,const void*,uint16_t);
void CheckStatic(const void*,uint16_t,bool);
bool CheckFlag(FlagTest,const void*,void*);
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
