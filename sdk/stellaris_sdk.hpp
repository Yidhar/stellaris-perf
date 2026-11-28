// SUBSET of the generated Stellaris SDK header, written by tools/extract_sdk.py. DO NOT EDIT.
// The full header is produced from the installed stellaris.exe by tools/sdk_dumper (Stellaris MCP
// repository); this file keeps only what perf/ and bench/ use. Values are RVAs / offsets for the
// stellaris.exe whose PE TimeDateStamp is sdk::kExeTimestamp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace sdk {
inline constexpr uint32_t kExeTimestamp = 0x6AF6BDEC;  // PE TimeDateStamp this SDK was dumped from
inline constexpr uintptr_t kRvaEngineAlloc = 0x21DA170;

namespace glob {
    inline constexpr uintptr_t CModifier_Definitions = 0x2A29CF0;  // CModifier::_Definitions  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_Forbidden = 0x2A29660;  // CRandom_Forbidden  score=anchor live=anchor
    inline constexpr uintptr_t CReader_GlobalVariables = 0x2AC3398;  // CReader::_GlobalVariables  score=anchor live=anchor
    inline constexpr uintptr_t CScriptedRule_TokenByIndex = 0x2A47F70;  // CScriptedRule_TokenByIndex  score=anchor live=anchor
    inline constexpr uintptr_t CStaticLexer_Instance = 0x3830150;  // CStaticLexer_Instance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CStaticModifier_pInstance = 0x3340860;  // TPdxNullObject<CStaticModifier>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CTrait_pInstance = 0x333EC90;  // TPdxNullObject<CTrait>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t UpdateShipParallel_GrainClamp = 0x2EE32A;  // UpdateShipParallel_GrainClamp  score=anchor live=anchor
    inline constexpr uintptr_t UseSavedRandom = 0x3341098;  // UseSavedRandom  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentGameState = 0x3340908;  // g_CurrentGameState  score=0.756 live=not-checked
    inline constexpr uintptr_t g_CurrentIdler = 0x3341138;  // g_CurrentIdler  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentInGameIdler = 0x3341140;  // g_CurrentInGameIdler  score=0.791 live=not-checked
    inline constexpr uintptr_t g_bFrameSmoothing = 0x2A1C840;  // g_bFrameSmoothing  score=anchor live=anchor
}  // namespace glob

namespace db {
    inline constexpr uintptr_t CFleet = 0x333E920;
}  // namespace db

namespace rt {
    inline constexpr std::ptrdiff_t CBlob_capacity = 0x10;
    inline constexpr std::ptrdiff_t CBlob_data = 0x8;
    inline constexpr std::ptrdiff_t CBlob_size = 0x14;
    inline constexpr std::ptrdiff_t CColony_flags = 0x1210;
    inline constexpr std::ptrdiff_t CColony_flags_clear_node_bit = 0x2;
    inline constexpr std::ptrdiff_t CColony_modifier = 0x170;
    inline constexpr std::ptrdiff_t CColony_modifier_node = 0x120;
    inline constexpr std::ptrdiff_t CEventScope_event_targets = 0x48;
    inline constexpr std::ptrdiff_t CEventScope_from = 0x38;
    inline constexpr std::ptrdiff_t CEventScope_id = 0x10;
    inline constexpr std::ptrdiff_t CEventScope_local = 0x1C;
    inline constexpr std::ptrdiff_t CEventScope_param_count = 0x84;
    inline constexpr std::ptrdiff_t CEventScope_prev = 0x40;
    inline constexpr std::ptrdiff_t CEventScope_root = 0x30;
    inline constexpr std::ptrdiff_t CEventScope_type = 0x8;
    inline constexpr std::ptrdiff_t CEventTarget_is_event_target = 0x198;
    inline constexpr std::ptrdiff_t CFleetManagerView_reinforce_due = 0x32F0;
    inline constexpr std::ptrdiff_t CFleet_id = 0x30;
    inline constexpr std::ptrdiff_t CFleet_selectable = 0x18;
    inline constexpr std::ptrdiff_t CGameDatabaseObject_key = 0x10;
    inline constexpr std::ptrdiff_t CGameDatabaseObject_removed = 0x71;
    inline constexpr std::ptrdiff_t CGameDatabase_objects = 0x50;
    inline constexpr std::ptrdiff_t CGameIdler_gui = 0xF0;
    inline constexpr std::ptrdiff_t CGameIdler_input = 0xF8;
    inline constexpr std::ptrdiff_t CGameState_date_hours = 0xC0;
    inline constexpr std::ptrdiff_t CGui_hovered_object = 0x180;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_dynamic_size = 0x248;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_flag = 0x220;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_vt_GetFlags = 0xF8;
    inline constexpr std::ptrdiff_t CInGameIdler_paused = 0x594;
    inline constexpr std::ptrdiff_t CInGameIdler_speed = 0x590;
    inline constexpr std::ptrdiff_t CMemoryFile_blob = 0x80;
    inline constexpr std::ptrdiff_t CMemoryFile_pos = 0x94;
    inline constexpr std::ptrdiff_t CModifierDefinition_size = 0xB0;
    inline constexpr std::ptrdiff_t CModifierDefinition_token = 0x90;
    inline constexpr std::ptrdiff_t CModifierDefinitions_count = 0xC;
    inline constexpr std::ptrdiff_t CModifierEntry_type = 0x8;
    inline constexpr std::ptrdiff_t CModifierNodeManager_batch = 0x989;
    inline constexpr std::ptrdiff_t CModifierNodeManager_busy = 0x940;
    inline constexpr std::ptrdiff_t CModifierNodeManager_has_invalid = 0x941;
    inline constexpr std::ptrdiff_t CModifierNodeManager_index_mask = 0xFFFFF;
    inline constexpr std::ptrdiff_t CModifierNodeManager_masked = 0x988;
    inline constexpr std::ptrdiff_t CModifierNodeManager_slot_count = 0x14;
    inline constexpr std::ptrdiff_t CModifierNodeManager_slot_node = 0x8;
    inline constexpr std::ptrdiff_t CModifierNodeManager_slot_size = 0x18;
    inline constexpr std::ptrdiff_t CModifierNodeManager_slots = 0x8;
    inline constexpr std::ptrdiff_t CModifierNodeType_category = 0x8;
    inline constexpr std::ptrdiff_t CModifierNode_calc = 0x48;
    inline constexpr std::ptrdiff_t CModifierNode_dirty = 0x108;
    inline constexpr std::ptrdiff_t CModifierNode_id = 0x8;
    inline constexpr std::ptrdiff_t CModifierNode_modifier = 0x50;
    inline constexpr std::ptrdiff_t CModifierParent_category = 0x18;
    inline constexpr std::ptrdiff_t CModifierParent_multiplier = 0x8;
    inline constexpr std::ptrdiff_t CModifierParent_name = 0x10;
    inline constexpr std::ptrdiff_t CModifier_entries = 0x38;
    inline constexpr std::ptrdiff_t CModifier_entry_count = 0x44;
    inline constexpr std::ptrdiff_t CModifier_entry_size = 0x10;
    inline constexpr std::ptrdiff_t CModifier_parent_count = 0x9C;
    inline constexpr std::ptrdiff_t CModifier_parent_size = 0x20;
    inline constexpr std::ptrdiff_t CModifier_parents = 0x90;
    inline constexpr std::ptrdiff_t CPdxArray_count = 0x14;
    inline constexpr std::ptrdiff_t CPdxArray_data = 0x8;
    inline constexpr std::ptrdiff_t CPdxIntegerFlags_count = 0x1C;
    inline constexpr std::ptrdiff_t CPdxIntegerFlags_days = 0x40;
    inline constexpr std::ptrdiff_t CPdxIntegerFlags_ids = 0x10;
    inline constexpr std::ptrdiff_t CPdxParallelForDescriptor_tasks = 0x14;
    inline constexpr std::ptrdiff_t CPopFaction_approval = 0x58;
    inline constexpr std::ptrdiff_t CPopFaction_support = 0x48;
    inline constexpr std::ptrdiff_t CRandomLog_config = 0x38;
    inline constexpr std::ptrdiff_t CScriptedRule_index = 0x0;
    inline constexpr std::ptrdiff_t CScriptedVariable_size = 0x158;
    inline constexpr std::ptrdiff_t CScriptedVariable_token = 0x30;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_country = 0x0;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_modifier = 0x10;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_stage = 0x8;
    inline constexpr std::ptrdiff_t CStaticLexer_built = 0x7C;
    inline constexpr std::ptrdiff_t CStaticLexer_dynamic = 0x50;
    inline constexpr std::ptrdiff_t CStaticLexer_entries = 0x70;
    inline constexpr std::ptrdiff_t CStaticLexer_entry_size = 0x30;
    inline constexpr std::ptrdiff_t CStaticLexer_names = 0x68;
    inline constexpr std::ptrdiff_t CStaticLexer_token_count = 0x80;
    inline constexpr std::ptrdiff_t CStaticLexer_wanted = 0x80;
    inline constexpr std::ptrdiff_t CString_size = 0x30;
    inline constexpr std::ptrdiff_t CString_text = 0x10;
    inline constexpr std::ptrdiff_t CToken_text = 0x10;
    inline constexpr std::ptrdiff_t CToolTip_size = 0xD0;
    inline constexpr std::ptrdiff_t CToolTip_state = 0xC0;
    inline constexpr std::ptrdiff_t CToolTip_string_count = 0x4;
    inline constexpr std::ptrdiff_t CToolTip_strings = 0x0;
    inline constexpr std::ptrdiff_t CTraitDatabase_groups = 0xA8;
    inline constexpr std::ptrdiff_t CTraitDatabase_groups_extra = 0xB8;
    inline constexpr std::ptrdiff_t CTraitDatabase_groups_mask = 0xB4;
    inline constexpr std::ptrdiff_t CTraitGroupSlot_size = 0x50;
    inline constexpr std::ptrdiff_t CTraitGroupSlot_traits = 0x38;
    inline constexpr std::ptrdiff_t CTraitGroupSlot_used = 0x4;
    inline constexpr std::ptrdiff_t CTrait_key = 0x20;
    inline constexpr std::ptrdiff_t CWriter_binary = 0x18;
    inline constexpr std::ptrdiff_t CWriter_depth = 0x8;
    inline constexpr std::ptrdiff_t CWriter_file = 0x10;
    inline constexpr std::ptrdiff_t CWriter_token_eol = 0x10;
    inline constexpr std::ptrdiff_t CWriter_token_fixed_point = 0x167;
    inline constexpr std::ptrdiff_t CWriter_token_indent = 0x11;
    inline constexpr std::ptrdiff_t SArgumentData_end = 0x34;
    inline constexpr std::ptrdiff_t SArgumentData_size = 0x68;
    inline constexpr std::ptrdiff_t SArgumentData_start = 0x30;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_owner = 0x60;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_size = 0xA8;
    inline constexpr std::ptrdiff_t SLatestShipDesign_size = 0x8;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_capacity = 0x20;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_object = 0x8;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_size = 0x10;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slots = 0x18;
    inline constexpr std::ptrdiff_t TPdxRef_index_mask = 0xFFFFFF;
}  // namespace rt

namespace vt {
    inline constexpr int CCountryAI_Update = 8;
    inline constexpr int CFile_GetSize = 16;
    inline constexpr int CFile_WriteCStr = 6;
    inline constexpr int CFile_WriteData = 9;
    inline constexpr int CGameIdler_BuildToolTip = 32;
    inline constexpr int CGuiObject_GetToolTipHandler = 70;
    inline constexpr int CInput_GetMousePosition = 25;
    inline constexpr int CModifierNodeCalc_Call = 2;
    inline constexpr int CPdxModifierName_CalcHash = 5;
}  // namespace vt

namespace fn {
    inline constexpr uintptr_t Application_Update = 0x1BFFE20;
    inline constexpr uintptr_t CColony_CalculateModifier = 0xECB200;
    inline constexpr uintptr_t CColony_InvalidateModifier = 0xECA8F0;
    inline constexpr uintptr_t CColony_MicroUpdateCachedValues = 0xEF5D90;
    inline constexpr uintptr_t CColony_MonthlyUpdateSerial = 0xEE2290;
    inline constexpr uintptr_t CCountry_CalcOurOpinionOfOther = 0x7D2D30;
    inline constexpr uintptr_t CCountry_GetLatestShipDesign = 0x7DC750;
    inline constexpr uintptr_t CDeferredResolver_Register = 0x1D6CA30;
    inline constexpr uintptr_t CDeferredResolver_Unregister = 0x1D6CD00;
    inline constexpr uintptr_t CEconomicUnitBase_ApplyGlobalMultModifiers_Upkeep = 0x461E90;
    inline constexpr uintptr_t CEconomicUnitBase_ApplyPerResourceMultModifiers_Upkeep = 0x462530;
    inline constexpr uintptr_t CEffectDatabase_RemoveInstance = 0x43B690;
    inline constexpr uintptr_t CEventScope_Copy = 0x42B800;
    inline constexpr uintptr_t CEventTarget_GetScope = 0x66C6D0;
    inline constexpr uintptr_t CFile_WriteCStr = 0x1CFD1A0;
    inline constexpr uintptr_t CFleetManagerTemplateGridController_Update = 0x15F85D0;
    inline constexpr uintptr_t CFleetManagerView_Update = 0x125B660;
    inline constexpr uintptr_t CFleetMovementManager_CalcCanMoveTo = 0xF53010;
    inline constexpr uintptr_t CFleetViewEntry_OnUpdate = 0x1396DA0;
    inline constexpr uintptr_t CFleet_CalcMilitaryPower = 0xD947D0;
    inline constexpr uintptr_t CGameIdler_DrawStep = 0x3CF590;
    inline constexpr uintptr_t CGameIdler_Idle = 0x3CE320;
    inline constexpr uintptr_t CGameState_DailyUpdate = 0x2F8660;
    inline constexpr uintptr_t CGameState_HandleTurnTick = 0x2ECF40;
    inline constexpr uintptr_t CGameState_MicroUpdate = 0x2EE400;
    inline constexpr uintptr_t CGameState_MonthlyUpdate = 0x2FCFC0;
    inline constexpr uintptr_t CGameState_ProcessAI = 0x300080;
    inline constexpr uintptr_t CGameState_YearlyUpdate = 0x2FE900;
    inline constexpr uintptr_t CHasFlagTrigger_ActualEvaluate = 0x1B017C0;
    inline constexpr uintptr_t CInGameIdler_SaveGame = 0xA3D6F0;
    inline constexpr uintptr_t CInGameIdler_Select = 0xA2CF90;
    inline constexpr uintptr_t CInGameIdler_SetGameSpeed = 0xA3E100;
    inline constexpr uintptr_t CInGameIdler_SetPaused = 0xA3E7F0;
    inline constexpr uintptr_t CInGameIdler_Update = 0xA321E0;
    inline constexpr uintptr_t CMeanTimeToHappen_GetRawFactor = 0x3D7640;
    inline constexpr uintptr_t CMemoryFile_GetSize = 0x1CFD120;
    inline constexpr uintptr_t CMemoryFile_WriteData = 0x1CFD200;
    inline constexpr uintptr_t CMetaScriptTemplate_GetArgumentValue = 0xC08750;
    inline constexpr uintptr_t CMetaScriptTemplate_ProcessSourceForArguments = 0xC08510;
    inline constexpr uintptr_t CModifierNodeBase_Clear = 0x3AEAE0;
    inline constexpr uintptr_t CModifierNodeBase_InvalidateChildren = 0x2D18C0;
    inline constexpr uintptr_t CModifierNodeBase_Update = 0x2D1270;
    inline constexpr uintptr_t CModifierNodeManager_AddInvalid = 0x2D2B50;
    inline constexpr uintptr_t CModifierNodeManager_Update = 0x33BE00;
    inline constexpr uintptr_t CModifier_ClearEntries = 0x4023A0;
    inline constexpr uintptr_t CModifier_TryAddDynamicModifier = 0x4029F0;
    inline constexpr uintptr_t CPdxArray_CString_SetSize = 0x41DA90;
    inline constexpr uintptr_t CPdxIntegerFlags_UpdateFlags = 0x1C2FD70;
    inline constexpr uintptr_t CPdxModifier_TryReadMember = 0x2D3520;
    inline constexpr uintptr_t CPdxParallelForDescriptor_Ctor = 0x1D03350;
    inline constexpr uintptr_t CPlanet_CalculateModifier = 0xF243E0;
    inline constexpr uintptr_t CPopFaction_UpdateSupportAndApproval = 0x75DA50;
    inline constexpr uintptr_t CRT_operator_delete = 0x1D1C5D0;
    inline constexpr uintptr_t CRT_snprintf = 0x1D15A60;
    inline constexpr uintptr_t CRT_sprintf = 0xE50500;
    inline constexpr uintptr_t CRT_stdio_common_vsprintf = 0x21ED494;
    inline constexpr uintptr_t CRT_stdio_printf_options = 0x173720;
    inline constexpr uintptr_t CRandomLog_Get = 0x1CFB4B0;
    inline constexpr uintptr_t CReader_FindVariable = 0x1D64750;
    inline constexpr uintptr_t CReader_ReadVariable = 0x1D63A70;
    inline constexpr uintptr_t CSaveGameTaskManager_Update = 0xB7F080;
    inline constexpr uintptr_t CScriptedRule_Evaluate = 0x626B20;
    inline constexpr uintptr_t CSession_Update = 0x1C0BE20;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource = 0x845AE0;
    inline constexpr uintptr_t CStaticLexer_Get = 0x1D6A430;
    inline constexpr uintptr_t CStaticLexer_RebuildLookup = 0x1D6A4A0;
    inline constexpr uintptr_t CStaticLexer_RebuildTable = 0x1D6A4A0;
    inline constexpr uintptr_t CStaticLexer_Table = 0x1D6A430;
    inline constexpr uintptr_t CStaticModifierDatabase_Find = 0x407460;
    inline constexpr uintptr_t CString_Append = 0x1CE2220;
    inline constexpr uintptr_t CString_Assign = 0x173DD0;
    inline constexpr uintptr_t CString_Replace = 0x1CE23E0;
    inline constexpr uintptr_t CString_ReplaceAll = 0x1CE1680;
    inline constexpr uintptr_t CTraitDatabase_FindByName = 0x5564F0;
    inline constexpr uintptr_t CWriter_WriteCString = 0x1D62300;
    inline constexpr uintptr_t CWriter_WriteIndent = 0x1D61010;
    inline constexpr uintptr_t CWriter_WriteString = 0x1D60AF0;
    inline constexpr uintptr_t CWriter_WriteTokenText = 0x182C10;
    inline constexpr uintptr_t GetDynamicFlag = 0xB00780;
    inline constexpr uintptr_t Gui_Update = 0x1DBECC0;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate = 0xF66B60;
    inline constexpr uintptr_t NFleetUtil_CanAffordUpgrade = 0xF92820;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs = 0xC2F8A0;
    inline constexpr uintptr_t UpdateAIParallel = 0xC91D10;
}  // namespace fn

namespace site {
    inline constexpr uintptr_t CColony_AddSizeToPopGroup_NodeUpdate = 0xECEAE4;
    inline constexpr uintptr_t CColony_MoveSizeToPopGroup_NodeUpdate_0 = 0xECEBC6;
    inline constexpr uintptr_t CColony_MoveSizeToPopGroup_NodeUpdate_1 = 0xECEBCF;
    inline constexpr uintptr_t CColony_OnAddPops_CachedValues = 0xECD632;
    inline constexpr uintptr_t CColony_OnAddPops_NodeUpdate = 0xECD623;
    inline constexpr uintptr_t CColony_OnRemovePops_CachedValues = 0xECD6B4;
    inline constexpr uintptr_t CColony_OnRemovePops_NodeUpdate = 0xECD6A5;
    inline constexpr uintptr_t CCountryRelayNetworkManager_UpdateRelayNetwork_InvalidateChildren = 0x825638;
    inline constexpr uintptr_t CCountry_InvalidateModifier_InvalidateChildren = 0x2D9757;
    inline constexpr uintptr_t CCountry_InvalidateRelayNetworkModifier_InvalidateChildren = 0x5D53E6;
    inline constexpr uintptr_t CFleetActionUpgradeButton_IsValid_CanAffordUpgrade = 0x16CC911;
    inline constexpr uintptr_t CGalacticObjectMapIcon_UpdateHoverIndicator_CalcCanMoveTo = 0x178D193;
    inline constexpr uintptr_t CInGameIdler_UpdateCursor_CalcCanMoveTo = 0xA31203;
    inline constexpr uintptr_t CLogger_FormatLine_NewlineReplace = 0x1CF3298;
    inline constexpr uintptr_t CModifierNodeBase_Invalidate_AddInvalid = 0x2D2C1E;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource_GlobalMult = 0x846011;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource_PerResourceMult = 0x84603B;
    inline constexpr uintptr_t CTooltipManager_Update_BuildToolTip = 0x11435A6;
    inline constexpr uintptr_t CTooltipManager_Update_GetHandler = 0x1143536;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_0 = 0xF66B1E;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_1 = 0xF66B46;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_0 = 0xF66D49;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_1 = 0xF66D6E;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_0 = 0xC4033B;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_1 = 0xC40344;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs_ColonyNodeUpdate = 0xC2F94D;
}  // namespace site

namespace ent {
namespace CFleet {
    inline constexpr std::ptrdiff_t ships = 0x320;  // tok 0x2c37 ref_array<unsigned_int>  [check: positional]
}
namespace CPlanet {
    inline constexpr std::ptrdiff_t colony = 0xE0;  // tok 0x396d ref<CColony> via CColonyCarrier
}
}  // namespace ent

}  // namespace sdk
