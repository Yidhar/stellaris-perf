#pragma once
#include "stellaris_sdk.hpp"
namespace perf::wide_flags::profile {
struct Block {uintptr_t pc;size_t length;uint32_t hash;};
inline constexpr Block required[]={
    {sdk::fn::WideFlag_Dlc,sdk::rt::WideFlag_Dlc_size,sdk::rt::WideFlag_Dlc_sig},
    {sdk::fn::WideFlag_Hash,sdk::rt::WideFlag_Hash_size,sdk::rt::WideFlag_Hash_sig},
    {sdk::fn::WideFlag_Insert,sdk::rt::WideFlag_Insert_size,sdk::rt::WideFlag_Insert_sig},
    {sdk::fn::WideFlag_Reverse,sdk::rt::WideFlag_Reverse_size,sdk::rt::WideFlag_Reverse_sig},
    {sdk::fn::WideFlag_Set,sdk::rt::WideFlag_Set_size,sdk::rt::WideFlag_Set_sig},
    {sdk::fn::WideFlag_Clear,sdk::rt::WideFlag_Clear_size,sdk::rt::WideFlag_Clear_sig},
    {sdk::fn::WideFlag_AppendKey,sdk::rt::WideFlag_AppendKey_size,sdk::rt::WideFlag_AppendKey_sig},
    {sdk::fn::WideFlag_AppendDate,sdk::rt::WideFlag_AppendDate_size,sdk::rt::WideFlag_AppendDate_sig},
    {sdk::fn::WideFlag_AppendDays,sdk::rt::WideFlag_AppendDays_size,sdk::rt::WideFlag_AppendDays_sig},
    {sdk::fn::WideFlag_PopDays,sdk::rt::WideFlag_PopDays_size,sdk::rt::WideFlag_PopDays_sig},
    {sdk::fn::WideFlag_SSet,sdk::rt::WideFlag_SSet_size,sdk::rt::WideFlag_SSet_sig},
    {sdk::fn::WideFlag_SClear,sdk::rt::WideFlag_SClear_size,sdk::rt::WideFlag_SClear_sig},
    {sdk::fn::WideFlag_RSet,sdk::rt::WideFlag_RSet_size,sdk::rt::WideFlag_RSet_sig},
    {sdk::fn::WideFlag_RClear,sdk::rt::WideFlag_RClear_size,sdk::rt::WideFlag_RClear_sig},
    {sdk::fn::WideFlag_RTimed,sdk::rt::WideFlag_RTimed_size,sdk::rt::WideFlag_RTimed_sig},
    {sdk::fn::WideFlag_STimed,sdk::rt::WideFlag_STimed_size,sdk::rt::WideFlag_STimed_sig},
    {sdk::fn::WideFlag_SDate,sdk::rt::WideFlag_SDate_size,sdk::rt::WideFlag_SDate_sig},
    {sdk::fn::WideFlag_Days,sdk::rt::WideFlag_Days_size,sdk::rt::WideFlag_Days_sig},
    {sdk::fn::WideFlag_Rel,sdk::rt::WideFlag_Rel_size,sdk::rt::WideFlag_Rel_sig},
    {sdk::fn::WideFlag_RelBack,sdk::rt::WideFlag_RelBack_size,sdk::rt::WideFlag_RelBack_sig},
    {sdk::fn::WideFlag_ReadTimed,sdk::rt::WideFlag_ReadTimed_size,sdk::rt::WideFlag_ReadTimed_sig},
    {sdk::fn::WideFlag_ReadDate,sdk::rt::WideFlag_ReadDate_size,sdk::rt::WideFlag_ReadDate_sig},
    {sdk::fn::WideFlag_ReadDays,sdk::rt::WideFlag_ReadDays_size,sdk::rt::WideFlag_ReadDays_sig},
    {sdk::fn::WideFlag_ReadRelation,sdk::rt::WideFlag_ReadRelation_size,sdk::rt::WideFlag_ReadRelation_sig},
    {sdk::fn::WideFlag_ReadRelationCond,sdk::rt::WideFlag_ReadRelationCond_size,sdk::rt::WideFlag_ReadRelationCond_sig},
    {sdk::fn::WideFlag_Load,sdk::rt::WideFlag_Load_size,sdk::rt::WideFlag_Load_sig},
    {sdk::fn::WideFlag_Write,sdk::rt::WideFlag_Write_size,sdk::rt::WideFlag_Write_sig},
    {sdk::fn::WideFlag_Copy,sdk::rt::WideFlag_Copy_size,sdk::rt::WideFlag_Copy_sig},
    {sdk::fn::WideFlag_Equal,sdk::rt::WideFlag_Equal_size,sdk::rt::WideFlag_Equal_sig},
    {sdk::fn::WideFlag_Has,sdk::rt::WideFlag_Has_size,sdk::rt::WideFlag_Has_sig},
    {sdk::fn::WideFlag_Text00,sdk::rt::WideFlag_Text00_size,sdk::rt::WideFlag_Text00_sig},
    {sdk::fn::WideFlag_Text01,sdk::rt::WideFlag_Text01_size,sdk::rt::WideFlag_Text01_sig},
    {sdk::fn::WideFlag_Text02,sdk::rt::WideFlag_Text02_size,sdk::rt::WideFlag_Text02_sig},
    {sdk::fn::WideFlag_Text03,sdk::rt::WideFlag_Text03_size,sdk::rt::WideFlag_Text03_sig},
    {sdk::fn::WideFlag_Text04,sdk::rt::WideFlag_Text04_size,sdk::rt::WideFlag_Text04_sig},
    {sdk::fn::WideFlag_Text05,sdk::rt::WideFlag_Text05_size,sdk::rt::WideFlag_Text05_sig},
    {sdk::fn::WideFlag_Text06,sdk::rt::WideFlag_Text06_size,sdk::rt::WideFlag_Text06_sig},
    {sdk::fn::WideFlag_Text07,sdk::rt::WideFlag_Text07_size,sdk::rt::WideFlag_Text07_sig},
    {sdk::fn::WideFlag_Text08,sdk::rt::WideFlag_Text08_size,sdk::rt::WideFlag_Text08_sig},
    {sdk::fn::WideFlag_Text09,sdk::rt::WideFlag_Text09_size,sdk::rt::WideFlag_Text09_sig},
    {sdk::fn::WideFlag_Text10,sdk::rt::WideFlag_Text10_size,sdk::rt::WideFlag_Text10_sig},
    {sdk::fn::WideFlag_Text11,sdk::rt::WideFlag_Text11_size,sdk::rt::WideFlag_Text11_sig},
    {sdk::fn::WideFlag_Text12,sdk::rt::WideFlag_Text12_size,sdk::rt::WideFlag_Text12_sig},
    {sdk::fn::WideFlag_Text13,sdk::rt::WideFlag_Text13_size,sdk::rt::WideFlag_Text13_sig},
    {sdk::fn::WideFlag_Text14,sdk::rt::WideFlag_Text14_size,sdk::rt::WideFlag_Text14_sig},
    {sdk::fn::WideFlag_Text15,sdk::rt::WideFlag_Text15_size,sdk::rt::WideFlag_Text15_sig},
    {sdk::fn::WideFlag_Text16,sdk::rt::WideFlag_Text16_size,sdk::rt::WideFlag_Text16_sig},
    {sdk::fn::WideFlag_Text17,sdk::rt::WideFlag_Text17_size,sdk::rt::WideFlag_Text17_sig},
    {sdk::fn::WideFlag_Text18,sdk::rt::WideFlag_Text18_size,sdk::rt::WideFlag_Text18_sig},
    {sdk::fn::WideFlag_Text19,sdk::rt::WideFlag_Text19_size,sdk::rt::WideFlag_Text19_sig},
    {sdk::fn::WideFlag_Text20,sdk::rt::WideFlag_Text20_size,sdk::rt::WideFlag_Text20_sig},
    {sdk::fn::WideFlag_Text21,sdk::rt::WideFlag_Text21_size,sdk::rt::WideFlag_Text21_sig},
    {sdk::fn::WideFlag_Text22,sdk::rt::WideFlag_Text22_size,sdk::rt::WideFlag_Text22_sig},
    {sdk::fn::WideFlag_Text23,sdk::rt::WideFlag_Text23_size,sdk::rt::WideFlag_Text23_sig},
    {sdk::fn::WideFlag_Text24,sdk::rt::WideFlag_Text24_size,sdk::rt::WideFlag_Text24_sig},
};
struct Region {uintptr_t pc;size_t size;uint32_t hash;};
inline constexpr Region DlcRow={sdk::site::WideFlag_DlcRowSite,sdk::rt::WideFlag_DlcRowSite_size,sdk::rt::WideFlag_DlcRowSite_sig};
inline constexpr Region LoadKey={sdk::site::WideFlag_LoadKeySite,sdk::rt::WideFlag_LoadKeySite_size,sdk::rt::WideFlag_LoadKeySite_sig};
inline constexpr Region LoadRow={sdk::site::WideFlag_LoadRowSite,sdk::rt::WideFlag_LoadRowSite_size,sdk::rt::WideFlag_LoadRowSite_sig};
inline constexpr Region WriteName={sdk::site::WideFlag_WriteNameSite,sdk::rt::WideFlag_WriteNameSite_size,sdk::rt::WideFlag_WriteNameSite_sig};
inline constexpr Region WriteValue={sdk::site::WideFlag_WriteValueSite,sdk::rt::WideFlag_WriteValueSite_size,sdk::rt::WideFlag_WriteValueSite_sig};
inline constexpr Region CopyRows={sdk::site::WideFlag_CopyRowsSite,sdk::rt::WideFlag_CopyRowsSite_size,sdk::rt::WideFlag_CopyRowsSite_sig};
inline constexpr Region EqualRows={sdk::site::WideFlag_EqualRowsSite,sdk::rt::WideFlag_EqualRowsSite_size,sdk::rt::WideFlag_EqualRowsSite_sig};
inline constexpr Region DatePut={sdk::site::WideFlag_DatePutSite,sdk::rt::WideFlag_DatePutSite_size,sdk::rt::WideFlag_DatePutSite_sig};
inline constexpr Region RelTest={sdk::site::WideFlag_RelTestSite,sdk::rt::WideFlag_RelTestSite_size,sdk::rt::WideFlag_RelTestSite_sig};
inline constexpr Region BackTest={sdk::site::WideFlag_BackTestSite,sdk::rt::WideFlag_BackTestSite_size,sdk::rt::WideFlag_BackTestSite_sig};
inline constexpr Region DaysTest={sdk::site::WideFlag_DaysTestSite,sdk::rt::WideFlag_DaysTestSite_size,sdk::rt::WideFlag_DaysTestSite_sig};
inline constexpr Region HasTest={sdk::site::WideFlag_HasTestSite,sdk::rt::WideFlag_HasTestSite_size,sdk::rt::WideFlag_HasTestSite_sig};
inline constexpr Region Text00={sdk::site::WideFlag_Text00Site,sdk::rt::WideFlag_Text00Site_size,sdk::rt::WideFlag_Text00Site_sig};
inline constexpr Region Text01={sdk::site::WideFlag_Text01Site,sdk::rt::WideFlag_Text01Site_size,sdk::rt::WideFlag_Text01Site_sig};
inline constexpr Region Text02={sdk::site::WideFlag_Text02Site,sdk::rt::WideFlag_Text02Site_size,sdk::rt::WideFlag_Text02Site_sig};
inline constexpr Region Text03={sdk::site::WideFlag_Text03Site,sdk::rt::WideFlag_Text03Site_size,sdk::rt::WideFlag_Text03Site_sig};
inline constexpr Region Text04={sdk::site::WideFlag_Text04Site,sdk::rt::WideFlag_Text04Site_size,sdk::rt::WideFlag_Text04Site_sig};
inline constexpr Region Text05={sdk::site::WideFlag_Text05Site,sdk::rt::WideFlag_Text05Site_size,sdk::rt::WideFlag_Text05Site_sig};
inline constexpr Region Text06={sdk::site::WideFlag_Text06Site,sdk::rt::WideFlag_Text06Site_size,sdk::rt::WideFlag_Text06Site_sig};
inline constexpr Region Text07={sdk::site::WideFlag_Text07Site,sdk::rt::WideFlag_Text07Site_size,sdk::rt::WideFlag_Text07Site_sig};
inline constexpr Region Text08={sdk::site::WideFlag_Text08Site,sdk::rt::WideFlag_Text08Site_size,sdk::rt::WideFlag_Text08Site_sig};
inline constexpr Region Text09={sdk::site::WideFlag_Text09Site,sdk::rt::WideFlag_Text09Site_size,sdk::rt::WideFlag_Text09Site_sig};
inline constexpr Region Text10={sdk::site::WideFlag_Text10Site,sdk::rt::WideFlag_Text10Site_size,sdk::rt::WideFlag_Text10Site_sig};
inline constexpr Region Text11={sdk::site::WideFlag_Text11Site,sdk::rt::WideFlag_Text11Site_size,sdk::rt::WideFlag_Text11Site_sig};
inline constexpr Region Text12={sdk::site::WideFlag_Text12Site,sdk::rt::WideFlag_Text12Site_size,sdk::rt::WideFlag_Text12Site_sig};
inline constexpr Region Text13={sdk::site::WideFlag_Text13Site,sdk::rt::WideFlag_Text13Site_size,sdk::rt::WideFlag_Text13Site_sig};
inline constexpr Region Text14={sdk::site::WideFlag_Text14Site,sdk::rt::WideFlag_Text14Site_size,sdk::rt::WideFlag_Text14Site_sig};
inline constexpr Region Text15={sdk::site::WideFlag_Text15Site,sdk::rt::WideFlag_Text15Site_size,sdk::rt::WideFlag_Text15Site_sig};
inline constexpr Region Text16={sdk::site::WideFlag_Text16Site,sdk::rt::WideFlag_Text16Site_size,sdk::rt::WideFlag_Text16Site_sig};
inline constexpr Region Text17={sdk::site::WideFlag_Text17Site,sdk::rt::WideFlag_Text17Site_size,sdk::rt::WideFlag_Text17Site_sig};
inline constexpr Region Text18={sdk::site::WideFlag_Text18Site,sdk::rt::WideFlag_Text18Site_size,sdk::rt::WideFlag_Text18Site_sig};
inline constexpr Region Text19={sdk::site::WideFlag_Text19Site,sdk::rt::WideFlag_Text19Site_size,sdk::rt::WideFlag_Text19Site_sig};
inline constexpr Region Text20={sdk::site::WideFlag_Text20Site,sdk::rt::WideFlag_Text20Site_size,sdk::rt::WideFlag_Text20Site_sig};
inline constexpr Region Text21={sdk::site::WideFlag_Text21Site,sdk::rt::WideFlag_Text21Site_size,sdk::rt::WideFlag_Text21Site_sig};
inline constexpr Region Text22={sdk::site::WideFlag_Text22Site,sdk::rt::WideFlag_Text22Site_size,sdk::rt::WideFlag_Text22Site_sig};
inline constexpr Region Text23={sdk::site::WideFlag_Text23Site,sdk::rt::WideFlag_Text23Site_size,sdk::rt::WideFlag_Text23Site_sig};
inline constexpr Region Text24={sdk::site::WideFlag_Text24Site,sdk::rt::WideFlag_Text24Site_size,sdk::rt::WideFlag_Text24Site_sig};
struct TextRow{Region span;uintptr_t date;size_t offset;};
inline constexpr TextRow text[]={
    {Text00,sdk::site::WideFlag_Text00Date,sdk::rt::WideFlag_Text00Flags},
    {Text01,sdk::site::WideFlag_Text01Date,sdk::rt::WideFlag_Text01Flags},
    {Text02,sdk::site::WideFlag_Text02Date,sdk::rt::WideFlag_Text02Flags},
    {Text03,sdk::site::WideFlag_Text03Date,sdk::rt::WideFlag_Text03Flags},
    {Text04,sdk::site::WideFlag_Text04Date,sdk::rt::WideFlag_Text04Flags},
    {Text05,sdk::site::WideFlag_Text05Date,sdk::rt::WideFlag_Text05Flags},
    {Text06,sdk::site::WideFlag_Text06Date,sdk::rt::WideFlag_Text06Flags},
    {Text07,sdk::site::WideFlag_Text07Date,sdk::rt::WideFlag_Text07Flags},
    {Text08,sdk::site::WideFlag_Text08Date,sdk::rt::WideFlag_Text08Flags},
    {Text09,sdk::site::WideFlag_Text09Date,sdk::rt::WideFlag_Text09Flags},
    {Text10,sdk::site::WideFlag_Text10Date,sdk::rt::WideFlag_Text10Flags},
    {Text11,sdk::site::WideFlag_Text11Date,sdk::rt::WideFlag_Text11Flags},
    {Text12,sdk::site::WideFlag_Text12Date,sdk::rt::WideFlag_Text12Flags},
    {Text13,sdk::site::WideFlag_Text13Date,sdk::rt::WideFlag_Text13Flags},
    {Text14,sdk::site::WideFlag_Text14Date,sdk::rt::WideFlag_Text14Flags},
    {Text15,sdk::site::WideFlag_Text15Date,sdk::rt::WideFlag_Text15Flags},
    {Text16,sdk::site::WideFlag_Text16Date,sdk::rt::WideFlag_Text16Flags},
    {Text17,sdk::site::WideFlag_Text17Date,sdk::rt::WideFlag_Text17Flags},
    {Text18,sdk::site::WideFlag_Text18Date,sdk::rt::WideFlag_Text18Flags},
    {Text19,sdk::site::WideFlag_Text19Date,sdk::rt::WideFlag_Text19Flags},
    {Text20,sdk::site::WideFlag_Text20Date,sdk::rt::WideFlag_Text20Flags},
    {Text21,sdk::site::WideFlag_Text21Date,sdk::rt::WideFlag_Text21Flags},
    {Text22,sdk::site::WideFlag_Text22Date,sdk::rt::WideFlag_Text22Flags},
    {Text23,sdk::site::WideFlag_Text23Date,sdk::rt::WideFlag_Text23Flags},
    {Text24,sdk::site::WideFlag_Text24Date,sdk::rt::WideFlag_Text24Flags},
};
} // namespace perf::wide_flags::profile
// Assembly operands read directly by CMake.
// sdk::rt::WideFlag_ReadNameSP
// sdk::rt::WideFlag_ReadDateBP
// sdk::rt::WideFlag_ReadDaysSP
// sdk::rt::WideFlag_WriteDaysBP
// sdk::rt::WideFlag_HasDI
// sdk::rt::WideFlag_HasSI
// sdk::rt::WideFlag_DaysDI
// sdk::rt::WideFlag_DaysSI
