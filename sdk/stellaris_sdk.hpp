// SUBSET of the generated Stellaris SDK header, written by tools/extract_sdk.py. DO NOT EDIT.
// The full header is produced from the installed stellaris.exe by tools/sdk_dumper (Stellaris MCP
// repository); this file keeps only what perf/ and bench/ use. Values are RVAs / offsets for the
// stellaris.exe whose PE TimeDateStamp is sdk::kExeTimestamp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace sdk {
inline constexpr uint32_t kExeTimestamp = 0x6B12A621;  // PE TimeDateStamp this SDK was dumped from
inline constexpr uintptr_t kRvaEngineAlloc = 0x21ECDA0;

namespace glob {
    inline constexpr uintptr_t AutoWeight_profiler = 0x339B42B;  // AutoWeight_profiler  score=anchor live=anchor
    inline constexpr uintptr_t CFleet_DailyUpdateSerial_LeaderBranch = 0xD7F351;  // CFleet_DailyUpdateSerial_LeaderBranch  score=anchor live=anchor
    inline constexpr uintptr_t CGameState_ShipArray = 0x2A357F8;  // CGameState_ShipArray  score=anchor live=anchor
    inline constexpr uintptr_t CGuiGraphics_VisitNode = 0x1DCBD00;  // CGuiGraphics_VisitNode  score=anchor live=anchor
    inline constexpr uintptr_t CModifier_Definitions = 0x2A42D50;  // CModifier::_Definitions  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_Forbidden = 0x2A42688;  // CRandom_Forbidden  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_HistoryEnabled = 0x339B062;  // CRandom_HistoryEnabled  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_LogEnabled = 0x339B063;  // CRandom_LogEnabled  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_counter = 0x33660D8;  // CRandom_counter  score=anchor live=anchor
    inline constexpr uintptr_t CReader_GlobalVariables = 0x2ADC618;  // CReader::_GlobalVariables  score=anchor live=anchor
    inline constexpr uintptr_t CScriptedRule_TokenByIndex = 0x2A61080;  // CScriptedRule_TokenByIndex  score=anchor live=anchor
    inline constexpr uintptr_t CStaticLexer_Instance = 0x384A9C0;  // CStaticLexer_Instance  score=anchor live=anchor
    inline constexpr uintptr_t CSystem_RandomCount = 0x339AF80;  // CSystem_RandomCount  score=anchor live=anchor
    inline constexpr uintptr_t CombatParticipantsPerFleet = 0x3747140;  // CombatParticipantsPerFleet  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CStaticModifier_pInstance = 0x3359AF0;  // TPdxNullObject<CStaticModifier>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CTrait_pInstance = 0x3357F20;  // TPdxNullObject<CTrait>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxRef_CBypass_pDatabase = 0x335A228;  // TPdxRef<CBypass>::_pDatabase  score=anchor live=anchor
    inline constexpr uintptr_t UpdateShipParallel_GrainClamp = 0x2EF67A;  // UpdateShipParallel_GrainClamp  score=anchor live=anchor
    inline constexpr uintptr_t UseSavedRandom = 0x335A328;  // UseSavedRandom  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentGameState = 0x3359B98;  // g_CurrentGameState  score=0.765 live=not-checked
    inline constexpr uintptr_t g_CurrentIdler = 0x335A3D0;  // g_CurrentIdler  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentInGameIdler = 0x335A3D8;  // g_CurrentInGameIdler  score=0.81 live=not-checked
    inline constexpr uintptr_t g_ScriptProfiler = 0x339B42B;  // g_ScriptProfiler  score=anchor live=anchor
    inline constexpr uintptr_t g_bFrameSmoothing = 0x2A35840;  // g_bFrameSmoothing  score=anchor live=anchor
    inline constexpr uintptr_t g_nTicksPerTurn = 0x2A35844;  // g_nTicksPerTurn  score=anchor live=anchor
}  // namespace glob

namespace db {
    inline constexpr uintptr_t CFleet = 0x3357BA0;
}  // namespace db

namespace rt {
    inline constexpr std::ptrdiff_t AStarNode_cost = 0x10;
    inline constexpr std::ptrdiff_t AStarNode_method = 0x18;
    inline constexpr std::ptrdiff_t AStarNode_prev = 0x8;
    inline constexpr std::ptrdiff_t AStarNode_stride = 0x20;
    inline constexpr std::ptrdiff_t AStarNode_system = 0x0;
    inline constexpr std::ptrdiff_t AStarState_closed = 0x2;
    inline constexpr std::ptrdiff_t AStarState_stride = 0x4;
    inline constexpr std::ptrdiff_t AStarSystem_index_mask = 0xFFFFFF;
    inline constexpr std::ptrdiff_t AutoAnd_data = 0x10;
    inline constexpr std::ptrdiff_t AutoAnd_n = 0x1C;
    inline constexpr std::ptrdiff_t AutoLevel_count = 0x1AE4;
    inline constexpr std::ptrdiff_t AutoLevel_index = 0x1AD8;
    inline constexpr std::ptrdiff_t AutoLevel_stride = 0x28;
    inline constexpr std::ptrdiff_t AutoLevel_table = 0x1AC0;
    inline constexpr std::ptrdiff_t AutoLevel_value = 0x8;
    inline constexpr std::ptrdiff_t AutoTech_id = 0x8;
    inline constexpr std::ptrdiff_t AutoTech_level = 0x10;
    inline constexpr std::ptrdiff_t AutoTech_tech = 0x18;
    inline constexpr std::ptrdiff_t AutoWeight_base = 0x10;
    inline constexpr std::ptrdiff_t AutoWeight_factor = 0x860;
    inline constexpr std::ptrdiff_t AutoWeight_n = 0x2C;
    inline constexpr std::ptrdiff_t Auto_Add_bytes = 0x222;
    inline constexpr std::ptrdiff_t Auto_Add_fingerprint = 0x7C103CD0;
    inline constexpr std::ptrdiff_t Auto_AltSlots_bytes = 0xAA0;
    inline constexpr std::ptrdiff_t Auto_AltSlots_fingerprint = 0x7B508679;
    inline constexpr std::ptrdiff_t Auto_And_bytes = 0x4BD;
    inline constexpr std::ptrdiff_t Auto_And_fingerprint = 0x7DA4DB9A;
    inline constexpr std::ptrdiff_t Auto_Available_bytes = 0x28D;
    inline constexpr std::ptrdiff_t Auto_Available_fingerprint = 0xDD1329B5;
    inline constexpr std::ptrdiff_t Auto_Candidates_bytes = 0x7D9;
    inline constexpr std::ptrdiff_t Auto_Candidates_fingerprint = 0x5ED49D0C;
    inline constexpr std::ptrdiff_t Auto_Commit_bytes = 0x766;
    inline constexpr std::ptrdiff_t Auto_Commit_fingerprint = 0x382C16D1;
    inline constexpr std::ptrdiff_t Auto_Create_bytes = 0x3A3;
    inline constexpr std::ptrdiff_t Auto_Create_fingerprint = 0xD35B1FD4;
    inline constexpr std::ptrdiff_t Auto_Defaults_bytes = 0x1F0;
    inline constexpr std::ptrdiff_t Auto_Defaults_fingerprint = 0x494DF0D3;
    inline constexpr std::ptrdiff_t Auto_Filter_bytes = 0x9F;
    inline constexpr std::ptrdiff_t Auto_Filter_fingerprint = 0x8E9844DD;
    inline constexpr std::ptrdiff_t Auto_MainSlots_bytes = 0x631;
    inline constexpr std::ptrdiff_t Auto_MainSlots_fingerprint = 0x8425C21;
    inline constexpr std::ptrdiff_t Auto_Name_bytes = 0x302;
    inline constexpr std::ptrdiff_t Auto_Name_fingerprint = 0x89ACA722;
    inline constexpr std::ptrdiff_t Auto_Populate_bytes = 0x136;
    inline constexpr std::ptrdiff_t Auto_Populate_fingerprint = 0xE3A34412;
    inline constexpr std::ptrdiff_t Auto_Possible_bytes = 0x74D;
    inline constexpr std::ptrdiff_t Auto_Possible_fingerprint = 0x6B30991F;
    inline constexpr std::ptrdiff_t Auto_Potential_bytes = 0x3F0;
    inline constexpr std::ptrdiff_t Auto_Potential_fingerprint = 0x11BFF775;
    inline constexpr std::ptrdiff_t Auto_Random_bytes = 0x107;
    inline constexpr std::ptrdiff_t Auto_Random_fingerprint = 0x1E45D163;
    inline constexpr std::ptrdiff_t Auto_Sections_bytes = 0x506;
    inline constexpr std::ptrdiff_t Auto_Sections_fingerprint = 0x274FA2D7;
    inline constexpr std::ptrdiff_t Auto_Tech_bytes = 0x304;
    inline constexpr std::ptrdiff_t Auto_Tech_fingerprint = 0xC926A8D9;
    inline constexpr std::ptrdiff_t Auto_Valid_bytes = 0x1CC;
    inline constexpr std::ptrdiff_t Auto_Valid_fingerprint = 0x7DDE45AD;
    inline constexpr std::ptrdiff_t Auto_Weight_bytes = 0x1A1;
    inline constexpr std::ptrdiff_t Auto_Weight_fingerprint = 0x5B0C9985;
    inline constexpr std::ptrdiff_t BorderCost_checksum = 0x379AF77D;
    inline constexpr std::ptrdiff_t BorderCost_size = 0x1E6;
    inline constexpr std::ptrdiff_t BorderFinish_checksum = 0xBBCAFC00;
    inline constexpr std::ptrdiff_t BorderFinish_size = 0x66F;
    inline constexpr std::ptrdiff_t BorderSearch_checksum = 0xFF784889;
    inline constexpr std::ptrdiff_t BorderSearch_size = 0xAC4;
    inline constexpr std::ptrdiff_t BorderValidateEdge_checksum = 0x83A1114B;
    inline constexpr std::ptrdiff_t BorderValidateEdge_size = 0x177;
    inline constexpr std::ptrdiff_t BypassIds_count = 0x14;
    inline constexpr std::ptrdiff_t BypassIds_data = 0x8;
    inline constexpr std::ptrdiff_t BypassPredicate_checksum = 0x2557F4E4;
    inline constexpr std::ptrdiff_t BypassPredicate_prefix = 0x9;
    inline constexpr std::ptrdiff_t BypassPredicate_size = 0x4C;
    inline constexpr std::ptrdiff_t CBlob_capacity = 0x10;
    inline constexpr std::ptrdiff_t CBlob_data = 0x8;
    inline constexpr std::ptrdiff_t CBlob_size = 0x14;
    inline constexpr std::ptrdiff_t CBypass_id = 0x8;
    inline constexpr std::ptrdiff_t CColony_flags = 0x1210;
    inline constexpr std::ptrdiff_t CColony_flags_clear_node_bit = 0x2;
    inline constexpr std::ptrdiff_t CColony_modifier = 0x170;
    inline constexpr std::ptrdiff_t CColony_modifier_node = 0x120;
    inline constexpr std::ptrdiff_t CCountry_id = 0x20;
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
    inline constexpr std::ptrdiff_t CGalacticObject_id = 0x8;
    inline constexpr std::ptrdiff_t CGameDatabaseObject_key = 0x10;
    inline constexpr std::ptrdiff_t CGameDatabaseObject_removed = 0x71;
    inline constexpr std::ptrdiff_t CGameDatabase_objects = 0x50;
    inline constexpr std::ptrdiff_t CGameIdler_graphics = 0xE8;
    inline constexpr std::ptrdiff_t CGameIdler_gui = 0xF0;
    inline constexpr std::ptrdiff_t CGameIdler_input = 0xF8;
    inline constexpr std::ptrdiff_t CGameState_date_hours = 0xC0;
    inline constexpr std::ptrdiff_t CGraphicalObject_first_child = 0x80;
    inline constexpr std::ptrdiff_t CGraphics_last_present = 0xD8;
    inline constexpr std::ptrdiff_t CGraphics_settings = 0x70;
    inline constexpr std::ptrdiff_t CGui_hovered_object = 0x180;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_dynamic_size = 0x248;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_flag = 0x220;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_vt_GetFlags = 0xF8;
    inline constexpr std::ptrdiff_t CInGameIdler_paused = 0x594;
    inline constexpr std::ptrdiff_t CInGameIdler_render_rate_floor = 0x1E;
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
    inline constexpr std::ptrdiff_t CPdxParallelForDescriptor_chunk = 0x18;
    inline constexpr std::ptrdiff_t CPdxParallelForDescriptor_tasks = 0x14;
    inline constexpr std::ptrdiff_t CPdxTaskHandle_task = 0x10;
    inline constexpr std::ptrdiff_t CPdxTask_first_terminal = 0x2;
    inline constexpr std::ptrdiff_t CPdxTask_state = 0x4C;
    inline constexpr std::ptrdiff_t CPopFaction_approval = 0x58;
    inline constexpr std::ptrdiff_t CPopFaction_support = 0x48;
    inline constexpr std::ptrdiff_t CRandomLog_config = 0x38;
    inline constexpr std::ptrdiff_t CScriptedRule_index = 0x0;
    inline constexpr std::ptrdiff_t CScriptedTrigger_expected = 0xE0;
    inline constexpr std::ptrdiff_t CScriptedTrigger_inner = 0xD0;
    inline constexpr std::ptrdiff_t CScriptedTrigger_mode = 0xE8;
    inline constexpr std::ptrdiff_t CScriptedVariable_size = 0x158;
    inline constexpr std::ptrdiff_t CScriptedVariable_token = 0x30;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_country = 0x0;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_modifier = 0x10;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_stage = 0x8;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_map = 0x10;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_rand = 0x8;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_ships = 0x0;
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
    inline constexpr std::ptrdiff_t CTrigger_children = 0x78;
    inline constexpr std::ptrdiff_t CTrigger_map = 0x30;
    inline constexpr std::ptrdiff_t CTrigger_owns_map = 0x8;
    inline constexpr std::ptrdiff_t CWriter_binary = 0x18;
    inline constexpr std::ptrdiff_t CWriter_depth = 0x8;
    inline constexpr std::ptrdiff_t CWriter_file = 0x10;
    inline constexpr std::ptrdiff_t CWriter_token_eol = 0x10;
    inline constexpr std::ptrdiff_t CWriter_token_fixed_point = 0x167;
    inline constexpr std::ptrdiff_t CWriter_token_indent = 0x11;
    inline constexpr std::ptrdiff_t GateType_capacity = 0x40;
    inline constexpr std::ptrdiff_t GateType_inline = 0x10;
    inline constexpr std::ptrdiff_t GateType_key = 0x28;
    inline constexpr std::ptrdiff_t GateType_scale = 0x186A0;
    inline constexpr std::ptrdiff_t GateType_time_a = 0x644;
    inline constexpr std::ptrdiff_t GateType_time_b = 0x640;
    inline constexpr std::ptrdiff_t Gate_Append_bytes = 0x143;
    inline constexpr std::ptrdiff_t Gate_Append_fingerprint = 0x612DBB02;
    inline constexpr std::ptrdiff_t Gate_Collect_bytes = 0xDC;
    inline constexpr std::ptrdiff_t Gate_Collect_fingerprint = 0x165ACEC8;
    inline constexpr std::ptrdiff_t SArgumentData_end = 0x34;
    inline constexpr std::ptrdiff_t SArgumentData_size = 0x68;
    inline constexpr std::ptrdiff_t SArgumentData_start = 0x30;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_owner = 0x60;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_size = 0xA8;
    inline constexpr std::ptrdiff_t SDistanceJumpInfo_cost = 0x0;
    inline constexpr std::ptrdiff_t SDistanceJumpInfo_jumps = 0x8;
    inline constexpr std::ptrdiff_t SFleetPathfindData_bytes = 0x20;
    inline constexpr std::ptrdiff_t SLatestShipDesign_size = 0x8;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_capacity = 0x20;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_object = 0x8;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_size = 0x10;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slots = 0x18;
    inline constexpr std::ptrdiff_t TPdxRef_index_mask = 0xFFFFFF;
}  // namespace rt

namespace vt {
    inline constexpr int AutoPrereq_check = 1;
    inline constexpr int CCountryAI_Update = 8;
    inline constexpr int CEventScope_IsValid = 7;
    inline constexpr int CFile_GetSize = 16;
    inline constexpr int CFile_WriteCStr = 6;
    inline constexpr int CFile_WriteData = 9;
    inline constexpr int CGameIdler_BuildToolTip = 32;
    inline constexpr int CGraphicalObject_visible = 15;
    inline constexpr int CGuiObject_GetToolTipHandler = 70;
    inline constexpr int CInput_GetMousePosition = 25;
    inline constexpr int CModifierNodeCalc_Call = 2;
    inline constexpr int CPdxModifierName_CalcHash = 5;
    inline constexpr int CTrigger_ActualEvaluate = 3;
    inline constexpr int CTrigger_AnyScope = 19;
    inline constexpr int CTrigger_Evaluate = 2;
    inline constexpr int CTrigger_GetSupportedScopes = 14;
    inline constexpr int CTrigger_IsScopeOk = 23;
}  // namespace vt

namespace fn {
    inline constexpr uintptr_t Application_Update = 0x1C0FE90;
    inline constexpr uintptr_t Auto_Add = 0x7B6C80;
    inline constexpr uintptr_t Auto_AltSlots = 0x7E3FF0;
    inline constexpr uintptr_t Auto_And = 0xB21530;
    inline constexpr uintptr_t Auto_Available = 0x7224E0;
    inline constexpr uintptr_t Auto_Candidates = 0xE5D3C0;
    inline constexpr uintptr_t Auto_Commit = 0x7B6510;
    inline constexpr uintptr_t Auto_Create = 0x7E2F20;
    inline constexpr uintptr_t Auto_Defaults = 0x7B73B0;
    inline constexpr uintptr_t Auto_Filter = 0x5E3860;
    inline constexpr uintptr_t Auto_MainSlots = 0x7E37E0;
    inline constexpr uintptr_t Auto_Name = 0xF3AB50;
    inline constexpr uintptr_t Auto_Populate = 0x7E1B70;
    inline constexpr uintptr_t Auto_Possible = 0x723A90;
    inline constexpr uintptr_t Auto_Potential = 0x7220F0;
    inline constexpr uintptr_t Auto_Random = 0x1C3E010;
    inline constexpr uintptr_t Auto_Sections = 0x7E32D0;
    inline constexpr uintptr_t Auto_Tech = 0xB20AF0;
    inline constexpr uintptr_t Auto_Valid = 0xF3B8D0;
    inline constexpr uintptr_t Auto_Weight = 0x7246D0;
    inline constexpr uintptr_t BypassIds_Contains = 0x6F3040;
    inline constexpr uintptr_t CAndTrigger_ActualEvaluate = 0x3DE720;
    inline constexpr uintptr_t CColony_CalculateModifier = 0xED3F00;
    inline constexpr uintptr_t CColony_InvalidateModifier = 0xED35F0;
    inline constexpr uintptr_t CColony_MicroUpdateCachedValues = 0xEFEBE0;
    inline constexpr uintptr_t CColony_MonthlyUpdateSerial = 0xEEB840;
    inline constexpr uintptr_t CContextTrigger_Evaluate = 0x1AFF860;
    inline constexpr uintptr_t CCountry_BypassDistance = 0x83C920;
    inline constexpr uintptr_t CCountry_CalcOurOpinionOfOther = 0x7D7010;
    inline constexpr uintptr_t CCountry_GetLatestShipDesign = 0x7E0A30;
    inline constexpr uintptr_t CCountry_UpdateBorderDistancePair = 0x76BA20;
    inline constexpr uintptr_t CDeferredResolver_Register = 0x1D7D0B0;
    inline constexpr uintptr_t CDeferredResolver_Unregister = 0x1D7D380;
    inline constexpr uintptr_t CEconomicUnitBase_ApplyGlobalMultModifiers_Upkeep = 0x463690;
    inline constexpr uintptr_t CEconomicUnitBase_ApplyPerResourceMultModifiers_Upkeep = 0x463D30;
    inline constexpr uintptr_t CEffectDatabase_RemoveInstance = 0x43CE90;
    inline constexpr uintptr_t CEventScope_Copy = 0x42D000;
    inline constexpr uintptr_t CEventTarget_GetScope = 0x66F6A0;
    inline constexpr uintptr_t CFile_WriteCStr = 0x1D0D5D0;
    inline constexpr uintptr_t CFleetManagerTemplateGridController_Update = 0x16024C0;
    inline constexpr uintptr_t CFleetManagerView_Update = 0x1264D50;
    inline constexpr uintptr_t CFleetMovementManager_CalcCanMoveTo = 0xF5BD00;
    inline constexpr uintptr_t CFleetViewEntry_OnUpdate = 0x13A0AC0;
    inline constexpr uintptr_t CFleet_CalcMilitaryPower = 0xD9D8A0;
    inline constexpr uintptr_t CFleet_DeadShipArray = 0xD85830;
    inline constexpr uintptr_t CGameIdler_DrawStep = 0x3D0E00;
    inline constexpr uintptr_t CGameIdler_Idle = 0x3CFB90;
    inline constexpr uintptr_t CGameState_CalcBorders = 0x2F0B40;
    inline constexpr uintptr_t CGameState_DailyUpdate = 0x2F9AC0;
    inline constexpr uintptr_t CGameState_HandleTurnTick = 0x2EE290;
    inline constexpr uintptr_t CGameState_MicroUpdate = 0x2EF750;
    inline constexpr uintptr_t CGameState_MonthlyUpdate = 0x2FE420;
    inline constexpr uintptr_t CGameState_ProcessAI = 0x3015A0;
    inline constexpr uintptr_t CGameState_RecalculateCachedData = 0x2F45A0;
    inline constexpr uintptr_t CGameState_RenderFrame = 0x2E8420;
    inline constexpr uintptr_t CGameState_UpdateShipParallel = 0x2EF450;
    inline constexpr uintptr_t CGameState_YearlyUpdate = 0x2FFD60;
    inline constexpr uintptr_t CGuiGraphics_Render2dTree = 0x1DCBCA0;
    inline constexpr uintptr_t CHasFlagTrigger_ActualEvaluate = 0x1B108C0;
    inline constexpr uintptr_t CInGameIdler_IsRenderNeeded = 0xA44970;
    inline constexpr uintptr_t CInGameIdler_SaveGame = 0xA43E20;
    inline constexpr uintptr_t CInGameIdler_Select = 0xA33670;
    inline constexpr uintptr_t CInGameIdler_SetGameSpeed = 0xA44830;
    inline constexpr uintptr_t CInGameIdler_SetPaused = 0xA44F20;
    inline constexpr uintptr_t CInGameIdler_Update = 0xA388C0;
    inline constexpr uintptr_t CMeanTimeToHappen_GetRawFactor = 0x3D8EB0;
    inline constexpr uintptr_t CMemoryFile_GetSize = 0x1D0D550;
    inline constexpr uintptr_t CMemoryFile_WriteData = 0x1D0D630;
    inline constexpr uintptr_t CMetaScriptTemplate_GetArgumentValue = 0xC10BE0;
    inline constexpr uintptr_t CMetaScriptTemplate_ProcessSourceForArguments = 0xC109A0;
    inline constexpr uintptr_t CModifierNodeBase_Clear = 0x3B0350;
    inline constexpr uintptr_t CModifierNodeBase_InvalidateChildren = 0x2D2D30;
    inline constexpr uintptr_t CModifierNodeBase_Update = 0x2D26E0;
    inline constexpr uintptr_t CModifierNodeManager_AddInvalid = 0x2D3FC0;
    inline constexpr uintptr_t CModifierNodeManager_Update = 0x33D380;
    inline constexpr uintptr_t CModifier_ClearEntries = 0x403A70;
    inline constexpr uintptr_t CModifier_TryAddDynamicModifier = 0x4040C0;
    inline constexpr uintptr_t CNandTrigger_ActualEvaluate = 0x1AFCB70;
    inline constexpr uintptr_t CNorTrigger_ActualEvaluate = 0x1AFC550;
    inline constexpr uintptr_t COrTrigger_ActualEvaluate = 0x1AFBE50;
    inline constexpr uintptr_t CPdxArray_CString_SetSize = 0x41F290;
    inline constexpr uintptr_t CPdxIntegerFlags_UpdateFlags = 0x1C3FE00;
    inline constexpr uintptr_t CPdxModifier_TryReadMember = 0x2D4990;
    inline constexpr uintptr_t CPdxParallelForDescriptor_Ctor = 0x1D13A90;
    inline constexpr uintptr_t CPdxTask_Wait = 0x171E40;
    inline constexpr uintptr_t CPlanet_CalculateModifier = 0xF2D0D0;
    inline constexpr uintptr_t CPopFaction_UpdateSupportAndApproval = 0x760F70;
    inline constexpr uintptr_t CRT_operator_delete = 0x1D2CD10;
    inline constexpr uintptr_t CRT_snprintf = 0x1D261A0;
    inline constexpr uintptr_t CRT_sprintf = 0xE59240;
    inline constexpr uintptr_t CRT_stdio_common_vsprintf = 0x22000C4;
    inline constexpr uintptr_t CRT_stdio_printf_options = 0x173C40;
    inline constexpr uintptr_t CRandomLog_Get = 0x1D0B8E0;
    inline constexpr uintptr_t CRandom_GetIntegersForMacro = 0x1C3E240;
    inline constexpr uintptr_t CReader_FindVariable = 0x1D74E20;
    inline constexpr uintptr_t CReader_ReadVariable = 0x1D74140;
    inline constexpr uintptr_t CSaveGameTaskManager_Update = 0xB85640;
    inline constexpr uintptr_t CScriptedRule_Evaluate = 0x6293F0;
    inline constexpr uintptr_t CScriptedTrigger_ActualEvaluate = 0x1B02060;
    inline constexpr uintptr_t CSession_Update = 0x1C1BEB0;
    inline constexpr uintptr_t CShipGraphicsManager_Update = 0x10B5E80;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource = 0x84AD30;
    inline constexpr uintptr_t CShipUpdateParallelFunc_Run = 0x352980;
    inline constexpr uintptr_t CShipUpdateParallelFunc_RunRange = 0x352730;
    inline constexpr uintptr_t CShipUpdateParallelFunc_operator = 0x2EEE00;
    inline constexpr uintptr_t CShip_HasCombat = 0xDCF570;
    inline constexpr uintptr_t CShip_MicroUpdateParallel = 0xDBC9A0;
    inline constexpr uintptr_t CStaticLexer_Get = 0x1D7AB00;
    inline constexpr uintptr_t CStaticLexer_RebuildLookup = 0x1D7AB70;
    inline constexpr uintptr_t CStaticLexer_RebuildTable = 0x1D7AB70;
    inline constexpr uintptr_t CStaticLexer_Table = 0x1D7AB00;
    inline constexpr uintptr_t CStaticModifierDatabase_Find = 0x408B30;
    inline constexpr uintptr_t CString_Append = 0x1CF2690;
    inline constexpr uintptr_t CString_Assign = 0x1742F0;
    inline constexpr uintptr_t CString_Replace = 0x1CF2850;
    inline constexpr uintptr_t CString_ReplaceAll = 0x1CF1AF0;
    inline constexpr uintptr_t CTraitDatabase_FindByName = 0x558B20;
    inline constexpr uintptr_t CTrigger_Evaluate = 0x3DC8A0;
    inline constexpr uintptr_t CTrigger_IsScopeOk = 0x3DCFE0;
    inline constexpr uintptr_t CWriter_WriteCString = 0x1D729D0;
    inline constexpr uintptr_t CWriter_WriteIndent = 0x1D716E0;
    inline constexpr uintptr_t CWriter_WriteString = 0x1D711C0;
    inline constexpr uintptr_t CWriter_WriteTokenText = 0x183130;
    inline constexpr uintptr_t CountryBypass_Cost = 0x854040;
    inline constexpr uintptr_t CountryBypass_Emplace = 0x852000;
    inline constexpr uintptr_t CountryBypass_Finish = 0x84D920;
    inline constexpr uintptr_t CountryBypass_Search = 0x841CF0;
    inline constexpr uintptr_t CountryBypass_ValidateEdge = 0x84DF90;
    inline constexpr uintptr_t Diplomacy_CalcBorderDistanceBetween = 0xBC5940;
    inline constexpr uintptr_t FleetBypass_Finish = 0xF89740;
    inline constexpr uintptr_t FleetBypass_Search = 0xF83CF0;
    inline constexpr uintptr_t Gate_Append = 0x21D6C0;
    inline constexpr uintptr_t Gate_Collect = 0xC09A80;
    inline constexpr uintptr_t GetDynamicFlag = 0xB06B00;
    inline constexpr uintptr_t Gui_Update = 0x1DCF320;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate = 0xF6F850;
    inline constexpr uintptr_t NFleetUtil_CanAffordUpgrade = 0xF9B510;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs = 0xC37D30;
    inline constexpr uintptr_t UpdateAIParallel = 0xC9A3A0;
}  // namespace fn

namespace site {
    inline constexpr uintptr_t Auto_CheckTech = 0x72255A;
    inline constexpr uintptr_t BorderBypass_Insert = 0x84DE6F;
    inline constexpr uintptr_t BorderBypass_Miss = 0x83CAD1;
    inline constexpr uintptr_t BorderBypass_NoPath = 0x83CB9D;
    inline constexpr uintptr_t BorderBypass_Query = 0xBBB586;
    inline constexpr uintptr_t CColony_AddSizeToPopGroup_NodeUpdate = 0xED7874;
    inline constexpr uintptr_t CColony_MoveSizeToPopGroup_NodeUpdate_0 = 0xED7956;
    inline constexpr uintptr_t CColony_MoveSizeToPopGroup_NodeUpdate_1 = 0xED795F;
    inline constexpr uintptr_t CColony_OnAddPops_CachedValues = 0xED63C2;
    inline constexpr uintptr_t CColony_OnAddPops_NodeUpdate = 0xED63B3;
    inline constexpr uintptr_t CColony_OnRemovePops_CachedValues = 0xED6444;
    inline constexpr uintptr_t CColony_OnRemovePops_NodeUpdate = 0xED6435;
    inline constexpr uintptr_t CContextTrigger_Evaluate_Base = 0x1AFF8DC;
    inline constexpr uintptr_t CCountryRelayNetworkManager_UpdateRelayNetwork_InvalidateChildren = 0x82A7D8;
    inline constexpr uintptr_t CCountry_InvalidateModifier_InvalidateChildren = 0x2DABC7;
    inline constexpr uintptr_t CCountry_InvalidateRelayNetworkModifier_InvalidateChildren = 0x5D7A26;
    inline constexpr uintptr_t CFleetActionUpgradeButton_IsValid_CanAffordUpgrade = 0x16D6681;
    inline constexpr uintptr_t CGalacticObjectMapIcon_UpdateHoverIndicator_CalcCanMoveTo = 0x1797003;
    inline constexpr uintptr_t CGameState_IsRenderFrameNeeded_CheckRefresh = 0x2E83C5;
    inline constexpr uintptr_t CGuiGraphics_Render2dTree_Visible = 0x1DCBD06;
    inline constexpr uintptr_t CInGameIdler_RenderInternal_CheckRefresh = 0xA3B194;
    inline constexpr uintptr_t CInGameIdler_UpdateCursor_CalcCanMoveTo = 0xA378E3;
    inline constexpr uintptr_t CLogger_FormatLine_NewlineReplace = 0x1D03738;
    inline constexpr uintptr_t CModifierNodeBase_Invalidate_AddInvalid = 0x2D408E;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource_GlobalMult = 0x84B261;
    inline constexpr uintptr_t CShipGrowthStageEconomicUnit_CalcUpkeepResource_PerResourceMult = 0x84B28B;
    inline constexpr uintptr_t CShipUpdateParallelFunc_Poll = 0x352DB5;
    inline constexpr uintptr_t CTooltipManager_Update_BuildToolTip = 0x114C376;
    inline constexpr uintptr_t CTooltipManager_Update_GetHandler = 0x114C306;
    inline constexpr uintptr_t CountryBypass_Connected = 0x84E097;
    inline constexpr uintptr_t CountryBypass_Materialize = 0x84271F;
    inline constexpr uintptr_t CountryBypass_SourceUsable = 0x84E0B7;
    inline constexpr uintptr_t CountryBypass_TargetUsable = 0x84E0D1;
    inline constexpr uintptr_t FleetBypass_Connected = 0xF89931;
    inline constexpr uintptr_t FleetBypass_Materialize = 0xF8470E;
    inline constexpr uintptr_t Gate_CopyRow = 0xC09B33;
    inline constexpr uintptr_t Gate_CountryRows = 0x842152;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_0 = 0xF6F80E;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_1 = 0xF6F836;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_0 = 0xF6FA39;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_1 = 0xF6FA5E;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_0 = 0xC487CB;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_1 = 0xC487D4;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs_ColonyNodeUpdate = 0xC37DDD;
    inline constexpr uintptr_t ParallelFor_ChunkPoll = 0x2DB510;
    inline constexpr uintptr_t UpdateAIParallel_Poll = 0xC9AB25;
}  // namespace site

namespace ent {
namespace CBypass {
    inline constexpr std::ptrdiff_t active_connections = 0x38;  // tok 0x3d5e ref_array<TPdxRef<CBypass>>
    inline constexpr std::ptrdiff_t type = 0x50;  // tok 0xe1 ptr (object pointer; serialized as its key string) (ptr; value at +0x28)
    inline constexpr std::ptrdiff_t active = 0x68;  // tok 0x2f39 other
}
namespace CCountry {
    inline constexpr std::ptrdiff_t usable_bypasses = 0x3970;  // tok 0x3c7b ref_array<TPdxRef<CBypass>>
}
namespace CFleet {
    inline constexpr std::ptrdiff_t ships = 0x320;  // tok 0x2c38 ref_array<unsigned_int>  [check: positional]
}
namespace CGraphicsSettings {
    inline constexpr std::ptrdiff_t refreshRate = 0x134;  // tok 0x60 i32
    inline constexpr std::ptrdiff_t refreshCap = 0x138;  // tok 0x4b3 i32
}
namespace CPlanet {
    inline constexpr std::ptrdiff_t colony = 0xE0;  // tok 0x396e ref<CColony> via CColonyCarrier
}
namespace CShip {
    inline constexpr std::ptrdiff_t fleet = 0xA58;  // tok 0x2c7c u32
}
}  // namespace ent

}  // namespace sdk
