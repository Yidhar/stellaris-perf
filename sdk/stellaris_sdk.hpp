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
    inline constexpr uintptr_t AuraFleet_HostilityOverride = 0x2A431A0;  // AuraFleet_HostilityOverride  score=anchor live=anchor
    inline constexpr uintptr_t AutoWeight_profiler = 0x339B42B;  // AutoWeight_profiler  score=anchor live=anchor
    inline constexpr uintptr_t CFleet_DailyUpdateSerial_LeaderBranch = 0xD7F351;  // CFleet_DailyUpdateSerial_LeaderBranch  score=anchor live=anchor
    inline constexpr uintptr_t CGameRules_Instance = 0x3357A00;  // CGameRules_Instance  score=anchor live=anchor
    inline constexpr uintptr_t CGameRules_override = 0x3399DA0;  // CGameRules_override  score=anchor live=anchor
    inline constexpr uintptr_t CGameState_ShipArray = 0x2A357F8;  // CGameState_ShipArray  score=anchor live=anchor
    inline constexpr uintptr_t CGuiGraphics_VisitNode = 0x1DCBD00;  // CGuiGraphics_VisitNode  score=anchor live=anchor
    inline constexpr uintptr_t CModifier_Definitions = 0x2A42D50;  // CModifier::_Definitions  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_Forbidden = 0x2A42688;  // CRandom_Forbidden  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_HistoryEnabled = 0x339B062;  // CRandom_HistoryEnabled  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_LogEnabled = 0x339B063;  // CRandom_LogEnabled  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_counter = 0x33660D8;  // CRandom_counter  score=anchor live=anchor
    inline constexpr uintptr_t CRandom_seed = 0x33660DC;  // CRandom_seed  score=anchor live=anchor
    inline constexpr uintptr_t CReader_GlobalVariables = 0x2ADC618;  // CReader::_GlobalVariables  score=anchor live=anchor
    inline constexpr uintptr_t CScriptedRule_TokenByIndex = 0x2A61080;  // CScriptedRule_TokenByIndex  score=anchor live=anchor
    inline constexpr uintptr_t CStaticLexer_Instance = 0x384A9C0;  // CStaticLexer_Instance  score=anchor live=anchor
    inline constexpr uintptr_t CSystem_RandomCount = 0x339AF80;  // CSystem_RandomCount  score=anchor live=anchor
    inline constexpr uintptr_t CombatParticipantsPerFleet = 0x3747140;  // CombatParticipantsPerFleet  score=anchor live=anchor
    inline constexpr uintptr_t Craft_defs = 0x2A42D50;  // Craft_defs  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Alloc = 0x21ECDA0;  // Flame_Alloc  score=anchor live=anchor
    inline constexpr uintptr_t Flame_ColourOrder = 0x2A42940;  // Flame_ColourOrder  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Forces = 0x1E8B3F0;  // Flame_Forces  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Free = 0x21ECDDC;  // Flame_Free  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Insert = 0x298780;  // Flame_Insert  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Manager = 0x335B2E8;  // Flame_Manager  score=anchor live=anchor
    inline constexpr uintptr_t Flame_Spawn = 0x1E887E0;  // Flame_Spawn  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Atan2 = 0x2212F34;  // Flight_Atan2  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Buckets = 0x2AD9DD8;  // Flight_Buckets  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Cos = 0x22135A0;  // Flight_Cos  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Drop = 0x11C4780;  // Flight_Drop  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Fade = 0x10C1A80;  // Flight_Fade  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Finished = 0x1E96920;  // Flight_Finished  score=anchor live=anchor
    inline constexpr uintptr_t Flight_FlameTable = 0x2771600;  // Flight_FlameTable  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Frame = 0x339AFF8;  // Flight_Frame  score=anchor live=anchor
    inline constexpr uintptr_t Flight_GalaxyScale = 0x335B228;  // Flight_GalaxyScale  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Growth = 0x27A3270;  // Flight_Growth  score=anchor live=anchor
    inline constexpr uintptr_t Flight_MeshTable = 0x2771378;  // Flight_MeshTable  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Multiply = 0x10D1380;  // Flight_Multiply  score=anchor live=anchor
    inline constexpr uintptr_t Flight_New = 0x21ECDE4;  // Flight_New  score=anchor live=anchor
    inline constexpr uintptr_t Flight_NodeMatrix = 0x1C455F0;  // Flight_NodeMatrix  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Place = 0x11C4D40;  // Flight_Place  score=anchor live=anchor
    inline constexpr uintptr_t Flight_PullFlame = 0x1C49250;  // Flight_PullFlame  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Seen = 0x1C12F60;  // Flight_Seen  score=anchor live=anchor
    inline constexpr uintptr_t Flight_SetConstants = 0x10C9520;  // Flight_SetConstants  score=anchor live=anchor
    inline constexpr uintptr_t Flight_SetTransform = 0x10C7D30;  // Flight_SetTransform  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Shade = 0x103A9F0;  // Flight_Shade  score=anchor live=anchor
    inline constexpr uintptr_t Flight_ShipPlace = 0x10AE680;  // Flight_ShipPlace  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Shot = 0x152AC10;  // Flight_Shot  score=anchor live=anchor
    inline constexpr uintptr_t Flight_ShotEnd = 0x152A9D0;  // Flight_ShotEnd  score=anchor live=anchor
    inline constexpr uintptr_t Flight_ShotErase = 0x10BAAB0;  // Flight_ShotErase  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Sin = 0x22157D0;  // Flight_Sin  score=anchor live=anchor
    inline constexpr uintptr_t Flight_SolidLists = 0x2AD9D20;  // Flight_SolidLists  score=anchor live=anchor
    inline constexpr uintptr_t Flight_SpeedStep = 0xF9CD40;  // Flight_SpeedStep  score=anchor live=anchor
    inline constexpr uintptr_t Flight_Sphere = 0x1C44F00;  // Flight_Sphere  score=anchor live=anchor
    inline constexpr uintptr_t Flight_StrayErase = 0x11C6060;  // Flight_StrayErase  score=anchor live=anchor
    inline constexpr uintptr_t Flight_SystemScale = 0x335B224;  // Flight_SystemScale  score=anchor live=anchor
    inline constexpr uintptr_t Flight_ToPicture = 0x3E1900;  // Flight_ToPicture  score=anchor live=anchor
    inline constexpr uintptr_t Flight_TrailFading = 0x335A7B4;  // Flight_TrailFading  score=anchor live=anchor
    inline constexpr uintptr_t Flight_TrailSegment = 0x11C5B90;  // Flight_TrailSegment  score=anchor live=anchor
    inline constexpr uintptr_t Flight_TurnStep = 0xF9CE10;  // Flight_TurnStep  score=anchor live=anchor
    inline constexpr uintptr_t Flight_UsedBuckets = 0x2AD9E80;  // Flight_UsedBuckets  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_AlphaLists = 0x2AD9C70;  // Mesh_AlphaLists  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_Application = 0x339B3E8;  // Mesh_Application  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_BindReturn = 0x1C45E61;  // Mesh_BindReturn  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_BindSlot = 0x2A42AF0;  // Mesh_BindSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_BlendSlot = 0x2A42AD0;  // Mesh_BlendSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_CompileFlags = 0x34712A8;  // Mesh_CompileFlags  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_DepthSlot = 0x2A42AE0;  // Mesh_DepthSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_DrawSlot = 0x2A42B78;  // Mesh_DrawSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_IndexSlot = 0x2A42B80;  // Mesh_IndexSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_Lists = 0x2AD9BC0;  // Mesh_Lists  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_ObjectBuffer = 0x339B0A0;  // Mesh_ObjectBuffer  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_ProgramSlot = 0x2A42B10;  // Mesh_ProgramSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_RasterSlot = 0x2A42AD8;  // Mesh_RasterSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_TextureSlot = 0x2A42B00;  // Mesh_TextureSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_UploadSlot = 0x2A42AE8;  // Mesh_UploadSlot  score=anchor live=anchor
    inline constexpr uintptr_t Mesh_VertexSlot = 0x2A42B30;  // Mesh_VertexSlot  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_PrimaryFirst = 0xE49AC4;  // ModifierIdLookup_PrimaryFirst  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_PrimaryHit = 0xE49B05;  // ModifierIdLookup_PrimaryHit  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_PrimaryMiss = 0xE49AD3;  // ModifierIdLookup_PrimaryMiss  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_PrimaryNext = 0xE49ACD;  // ModifierIdLookup_PrimaryNext  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_RemappedFirst = 0xE49AF1;  // ModifierIdLookup_RemappedFirst  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_RemappedHit = 0xE49B56;  // ModifierIdLookup_RemappedHit  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_RemappedMiss = 0xE49B00;  // ModifierIdLookup_RemappedMiss  score=anchor live=anchor
    inline constexpr uintptr_t ModifierIdLookup_RemappedNext = 0xE49AFA;  // ModifierIdLookup_RemappedNext  score=anchor live=anchor
    inline constexpr uintptr_t Participant_ids = 0x24E8370;  // Participant_ids  score=anchor live=anchor
    inline constexpr uintptr_t Participant_others = 0x2537EF0;  // Participant_others  score=anchor live=anchor
    inline constexpr uintptr_t Participant_targets = 0x2537F10;  // Participant_targets  score=anchor live=anchor
    inline constexpr uintptr_t Particle_CollectOne = 0x1E96300;  // Particle_CollectOne  score=anchor live=anchor
    inline constexpr uintptr_t Particle_DrawDispatch = 0x2A42BA0;  // Particle_DrawDispatch  score=anchor live=anchor
    inline constexpr uintptr_t Particle_EmitterLoop = 0x1C4B770;  // Particle_EmitterLoop  score=anchor live=anchor
    inline constexpr uintptr_t Particle_EntityUpdate_First = 0x10C39EE;  // Particle_EntityUpdate_First  score=anchor live=anchor
    inline constexpr uintptr_t Particle_EntityUpdate_FirstEnd = 0x10C3A05;  // Particle_EntityUpdate_FirstEnd  score=anchor live=anchor
    inline constexpr uintptr_t Particle_EntityUpdate_Second = 0x10C3F1D;  // Particle_EntityUpdate_Second  score=anchor live=anchor
    inline constexpr uintptr_t Particle_Gate = 0x1C4B7D8;  // Particle_Gate  score=anchor live=anchor
    inline constexpr uintptr_t Particle_Instancing = 0x2A42691;  // Particle_Instancing  score=anchor live=anchor
    inline constexpr uintptr_t Particle_LayerDraw = 0x1C4B098;  // Particle_LayerDraw  score=anchor live=anchor
    inline constexpr uintptr_t Particle_Matrices = 0x2AD9F48;  // Particle_Matrices  score=anchor live=anchor
    inline constexpr uintptr_t Particle_MatrixCount = 0x2AD9F54;  // Particle_MatrixCount  score=anchor live=anchor
    inline constexpr uintptr_t Particle_SetScale = 0x1C49250;  // Particle_SetScale  score=anchor live=anchor
    inline constexpr uintptr_t Particle_Staging = 0x2AD9F30;  // Particle_Staging  score=anchor live=anchor
    inline constexpr uintptr_t Particle_StagingCount = 0x2AD9F3C;  // Particle_StagingCount  score=anchor live=anchor
    inline constexpr uintptr_t Particle_SubEntityUpdate_First = 0x10C21D0;  // Particle_SubEntityUpdate_First  score=anchor live=anchor
    inline constexpr uintptr_t Particle_SubEntityUpdate_FirstEnd = 0x10C21E7;  // Particle_SubEntityUpdate_FirstEnd  score=anchor live=anchor
    inline constexpr uintptr_t Particle_SubEntityUpdate_Second = 0x10C26CF;  // Particle_SubEntityUpdate_Second  score=anchor live=anchor
    inline constexpr uintptr_t Scene_PlaceFind = 0x10CB630;  // Scene_PlaceFind  score=anchor live=anchor
    inline constexpr uintptr_t Scene_PlaceOf = 0x10CAB00;  // Scene_PlaceOf  score=anchor live=anchor
    inline constexpr uintptr_t Scene_ShipUpdate = 0x10AFE00;  // Scene_ShipUpdate  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Aura_Begin = 0xEB3886;  // SimPF_Aura_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Aura_End = 0xEB39F4;  // SimPF_Aura_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Aura_Hint = 0xEB38A0;  // SimPF_Aura_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Collect_Begin = 0x2F003B;  // SimPF_Collect_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Collect_End = 0x2F00BD;  // SimPF_Collect_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Collect_Hint = 0x2F0060;  // SimPF_Collect_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Fleet_Begin = 0x2EFBEB;  // SimPF_Fleet_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Fleet_End = 0x2EFEA3;  // SimPF_Fleet_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Fleet_Hint = 0x2EFC05;  // SimPF_Fleet_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Fleet_Ids = 0x2A35828;  // SimPF_Fleet_Ids  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Planet_Begin = 0xF6A42B;  // SimPF_Planet_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Planet_End = 0xF6A53F;  // SimPF_Planet_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Planet_Hint = 0xF6A450;  // SimPF_Planet_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Post_Begin = 0x2F01CA;  // SimPF_Post_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Post_End = 0x2F06F7;  // SimPF_Post_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Post_FleetRefs = 0x2A35828;  // SimPF_Post_FleetRefs  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Post_Hint = 0x2F01F5;  // SimPF_Post_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Ship_Begin = 0x2F00CC;  // SimPF_Ship_Begin  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Ship_End = 0x2F01B7;  // SimPF_Ship_End  score=anchor live=anchor
    inline constexpr uintptr_t SimPF_Ship_Hint = 0x2F00E0;  // SimPF_Ship_Hint  score=anchor live=anchor
    inline constexpr uintptr_t SpeciesScratch_vptr = 0x24E8370;  // SpeciesScratch_vptr  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CGalacticObject_pInstance = 0x3359B80;  // TPdxNullObject<CGalacticObject>::_pInstance  score=0.481 live=not-checked
    inline constexpr uintptr_t TPdxNullObject_CStaticModifier_pInstance = 0x3359AF0;  // TPdxNullObject<CStaticModifier>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxNullObject_CTrait_pInstance = 0x3357F20;  // TPdxNullObject<CTrait>::_pInstance  score=anchor live=anchor
    inline constexpr uintptr_t TPdxRef_CBypass_pDatabase = 0x335A228;  // TPdxRef<CBypass>::_pDatabase  score=anchor live=anchor
    inline constexpr uintptr_t TPdxRef_CCosmicStorm_pDatabase = 0x335A338;  // TPdxRef<CCosmicStorm>::_pDatabase  score=anchor live=anchor
    inline constexpr uintptr_t TPdxRef_CFleet_pDatabase = 0x3357BA0;  // TPdxRef<CFleet>::_pDatabase  score=0.817 live=ok
    inline constexpr uintptr_t TPdxRef_CGalacticObject_pDatabase = 0x335A398;  // TPdxRef<CGalacticObject>::_pDatabase  score=0.481 live=ok
    inline constexpr uintptr_t TPdxRef_CShip_pDatabase = 0x335A1C8;  // TPdxRef<CShip>::_pDatabase  score=0.857 live=ok
    inline constexpr uintptr_t TPdxRef_CStrikeCraft_pDatabase = 0x335A320;  // TPdxRef<CStrikeCraft>::_pDatabase  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Components = 0x152DA30;  // Turret_Components  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Culture = 0xDC4220;  // Turret_Culture  score=anchor live=anchor
    inline constexpr uintptr_t Turret_EffectOf = 0x152BEC0;  // Turret_EffectOf  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Effects = 0x728B10;  // Turret_Effects  score=anchor live=anchor
    inline constexpr uintptr_t Turret_EntityDtor = 0x10BE0F0;  // Turret_EntityDtor  score=anchor live=anchor
    inline constexpr uintptr_t Turret_FixedPoint = 0x27A34E8;  // Turret_FixedPoint  score=anchor live=anchor
    inline constexpr uintptr_t Turret_HalfTurn = 0x27A3318;  // Turret_HalfTurn  score=anchor live=anchor
    inline constexpr uintptr_t Turret_HalfTurnBack = 0x27A3558;  // Turret_HalfTurnBack  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Lists = 0x10C1210;  // Turret_Lists  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Muzzle = 0x152D0A0;  // Turret_Muzzle  score=anchor live=anchor
    inline constexpr uintptr_t Turret_One = 0x152C650;  // Turret_One  score=anchor live=anchor
    inline constexpr uintptr_t Turret_QuarterTurn = 0x27A3274;  // Turret_QuarterTurn  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Rotate = 0x5B6BC0;  // Turret_Rotate  score=anchor live=anchor
    inline constexpr uintptr_t Turret_ShowMuzzles = 0x339AAF4;  // Turret_ShowMuzzles  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Speed = 0x27A3338;  // Turret_Speed  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Spot = 0x152C570;  // Turret_Spot  score=anchor live=anchor
    inline constexpr uintptr_t Turret_SpotPosition = 0x152BF90;  // Turret_SpotPosition  score=anchor live=anchor
    inline constexpr uintptr_t Turret_States = 0x10B2C00;  // Turret_States  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Target = 0x733ED0;  // Turret_Target  score=anchor live=anchor
    inline constexpr uintptr_t Turret_Tree = 0x10C0BE0;  // Turret_Tree  score=anchor live=anchor
    inline constexpr uintptr_t Turret_TurnBack = 0x27A3560;  // Turret_TurnBack  score=anchor live=anchor
    inline constexpr uintptr_t Turret_TurnOn = 0x27A3344;  // Turret_TurnOn  score=anchor live=anchor
    inline constexpr uintptr_t UpdateShipParallel_GrainClamp = 0x2EF67A;  // UpdateShipParallel_GrainClamp  score=anchor live=anchor
    inline constexpr uintptr_t UseSavedRandom = 0x335A328;  // UseSavedRandom  score=anchor live=anchor
    inline constexpr uintptr_t View_BufferArrayVtable = 0x24E82C8;  // View_BufferArrayVtable  score=anchor live=anchor
    inline constexpr uintptr_t View_CallbackMove = 0xA731F0;  // View_CallbackMove  score=anchor live=anchor
    inline constexpr uintptr_t View_ContextSlot = 0x2A42A18;  // View_ContextSlot  score=anchor live=anchor
    inline constexpr uintptr_t View_CraftMakeReturn = 0x11C414F;  // View_CraftMakeReturn  score=anchor live=anchor
    inline constexpr uintptr_t View_CraftNull = 0x33587F0;  // View_CraftNull  score=anchor live=anchor
    inline constexpr uintptr_t View_DeviceRegistryRoot = 0x335A3D0;  // View_DeviceRegistryRoot  score=anchor live=anchor
    inline constexpr uintptr_t View_DrawSlot = 0x2A42B08;  // View_DrawSlot  score=anchor live=anchor
    inline constexpr uintptr_t View_Instances = 0x335B2E8;  // View_Instances  score=anchor live=anchor
    inline constexpr uintptr_t View_SetTopologySlot = 0x2A42B20;  // View_SetTopologySlot  score=anchor live=anchor
    inline constexpr uintptr_t View_SetVertexBuffersSlot = 0x2A42B30;  // View_SetVertexBuffersSlot  score=anchor live=anchor
    inline constexpr uintptr_t View_TrailUploadDone = 0x11C5FA3;  // View_TrailUploadDone  score=anchor live=anchor
    inline constexpr uintptr_t View_TrailUploadSite = 0x11C5F58;  // View_TrailUploadSite  score=anchor live=anchor
    inline constexpr uintptr_t View_TrailsEnabled = 0x2A42541;  // View_TrailsEnabled  score=anchor live=anchor
    inline constexpr uintptr_t View_UploadSlot = 0x2A42A98;  // View_UploadSlot  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentGameState = 0x3359B98;  // g_CurrentGameState  score=0.765 live=not-checked
    inline constexpr uintptr_t g_CurrentIdler = 0x335A3D0;  // g_CurrentIdler  score=anchor live=anchor
    inline constexpr uintptr_t g_CurrentInGameIdler = 0x335A3D8;  // g_CurrentInGameIdler  score=0.81 live=not-checked
    inline constexpr uintptr_t g_ScriptProfiler = 0x339B42B;  // g_ScriptProfiler  score=anchor live=anchor
    inline constexpr uintptr_t g_bFrameSmoothing = 0x2A35840;  // g_bFrameSmoothing  score=anchor live=anchor
    inline constexpr uintptr_t g_nTicksPerTurn = 0x2A35844;  // g_nTicksPerTurn  score=anchor live=anchor
}  // namespace glob

namespace db {
    inline constexpr uintptr_t CFleet = 0x3357BA0;
    inline constexpr uintptr_t CGalacticObject = 0x335A398;
    inline constexpr uintptr_t CShip = 0x335A1C8;
    inline constexpr uintptr_t CStrikeCraft = 0x335A320;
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
    inline constexpr std::ptrdiff_t AuraFleet_Allied_bytes = 0x2B1;
    inline constexpr std::ptrdiff_t AuraFleet_Allied_fingerprint = 0x6F888E38;
    inline constexpr std::ptrdiff_t AuraFleet_Body_bytes = 0x91C;
    inline constexpr std::ptrdiff_t AuraFleet_Body_fingerprint = 0xC1322A3A;
    inline constexpr std::ptrdiff_t AuraFleet_Controller_bytes = 0x81;
    inline constexpr std::ptrdiff_t AuraFleet_Controller_fingerprint = 0x935E1A19;
    inline constexpr std::ptrdiff_t AuraFleet_Hostile_bytes = 0x51E;
    inline constexpr std::ptrdiff_t AuraFleet_Hostile_fingerprint = 0x4D2141F0;
    inline constexpr std::ptrdiff_t AuraFleet_Run_bytes = 0x1D0;
    inline constexpr std::ptrdiff_t AuraFleet_Run_fingerprint = 0xBD8C836B;
    inline constexpr std::ptrdiff_t AuraFleet_Update_bytes = 0x889;
    inline constexpr std::ptrdiff_t AuraFleet_Update_fingerprint = 0x25C193D9;
    inline constexpr std::ptrdiff_t AuraFleet_Worker_bytes = 0x210;
    inline constexpr std::ptrdiff_t AuraFleet_Worker_fingerprint = 0x3D1216D4;
    inline constexpr std::ptrdiff_t AuraFleet_auraAllied = 0x9F4;
    inline constexpr std::ptrdiff_t AuraFleet_auraHostile = 0xA0C;
    inline constexpr std::ptrdiff_t AuraFleet_auraOwn = 0x9DC;
    inline constexpr std::ptrdiff_t AuraFleet_callSize = 0x5;
    inline constexpr std::ptrdiff_t AuraFleet_closureOutput = 0x8;
    inline constexpr std::ptrdiff_t AuraFleet_descBytes = 0x20;
    inline constexpr std::ptrdiff_t AuraFleet_job = 0x1C;
    inline constexpr std::ptrdiff_t AuraFleet_listBytes = 0x30;
    inline constexpr std::ptrdiff_t AuraFleet_pool = 0x8;
    inline constexpr std::ptrdiff_t AuraFleet_priority = 0x1;
    inline constexpr std::ptrdiff_t AuraFleet_shipCount = 0x32C;
    inline constexpr std::ptrdiff_t AuraFleet_ships = 0x320;
    inline constexpr std::ptrdiff_t AuraFleet_start = 0xC;
    inline constexpr std::ptrdiff_t AuraFleet_stop = 0x10;
    inline constexpr std::ptrdiff_t AuraFleet_stride = 0x98;
    inline constexpr std::ptrdiff_t AuraFleet_total = 0x90;
    inline constexpr std::ptrdiff_t AuraFleet_workers = 0x6C8;
    inline constexpr std::ptrdiff_t AutoAnd_data = 0x10;
    inline constexpr std::ptrdiff_t AutoAnd_n = 0x1C;
    inline constexpr std::ptrdiff_t AutoBuild_actualHash = 0xF7B21523;
    inline constexpr std::ptrdiff_t AutoBuild_actualLength = 0x64;
    inline constexpr std::ptrdiff_t AutoBuild_countryConditions = 0x984;
    inline constexpr std::ptrdiff_t AutoBuild_predicate = 0x8F8;
    inline constexpr std::ptrdiff_t AutoBuild_prerequisite = 0x2D0;
    inline constexpr std::ptrdiff_t AutoBuild_technology = 0x230;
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
    inline constexpr std::ptrdiff_t CAndTrigger_vtable = 0x2534830;
    inline constexpr std::ptrdiff_t CBlob_capacity = 0x10;
    inline constexpr std::ptrdiff_t CBlob_data = 0x8;
    inline constexpr std::ptrdiff_t CBlob_size = 0x14;
    inline constexpr std::ptrdiff_t CBypass_id = 0x8;
    inline constexpr std::ptrdiff_t CColony_flags = 0x1210;
    inline constexpr std::ptrdiff_t CColony_flags_clear_node_bit = 0x2;
    inline constexpr std::ptrdiff_t CColony_modifier = 0x170;
    inline constexpr std::ptrdiff_t CColony_modifier_node = 0x120;
    inline constexpr std::ptrdiff_t CCosmicStorm_id = 0x20;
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
    inline constexpr std::ptrdiff_t CGameRules_Lookup_head = 0x2D4E2083D8348;
    inline constexpr std::ptrdiff_t CGameRules_rule_table = 0x30;
    inline constexpr std::ptrdiff_t CGameState_MicroUpdate_bytes = 0x11D9;
    inline constexpr std::ptrdiff_t CGameState_MicroUpdate_fingerprint = 0xFCCF8796;
    inline constexpr std::ptrdiff_t CGameState_date_hours = 0xC0;
    inline constexpr std::ptrdiff_t CGraphicalObject_first_child = 0x80;
    inline constexpr std::ptrdiff_t CGraphics_last_present = 0xD8;
    inline constexpr std::ptrdiff_t CGraphics_renderer = 0x10;
    inline constexpr std::ptrdiff_t CGraphics_settings = 0x70;
    inline constexpr std::ptrdiff_t CGui_hovered_object = 0x180;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_dynamic_size = 0x248;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_flag = 0x220;
    inline constexpr std::ptrdiff_t CHasFlagTrigger_vt_GetFlags = 0xF8;
    inline constexpr std::ptrdiff_t CInGameIdler_camera = 0x218;
    inline constexpr std::ptrdiff_t CInGameIdler_paused = 0x594;
    inline constexpr std::ptrdiff_t CInGameIdler_render_rate_floor = 0x1E;
    inline constexpr std::ptrdiff_t CInGameIdler_speed = 0x590;
    inline constexpr std::ptrdiff_t CIsInsideStormTrigger_argument = 0x78;
    inline constexpr std::ptrdiff_t CIsInsideStormTrigger_vtable = 0x2756770;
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
    inline constexpr std::ptrdiff_t CPdxSignalQueue_Notify_bytes = 0x126;
    inline constexpr std::ptrdiff_t CPdxSignalQueue_Notify_fingerprint = 0xCB31FE2E;
    inline constexpr std::ptrdiff_t CPdxTaskHandle_task = 0x10;
    inline constexpr std::ptrdiff_t CPdxTask_Wait_bytes = 0x87;
    inline constexpr std::ptrdiff_t CPdxTask_Wait_fingerprint = 0x177F8790;
    inline constexpr std::ptrdiff_t CPdxTask_first_terminal = 0x2;
    inline constexpr std::ptrdiff_t CPdxTask_state = 0x4C;
    inline constexpr std::ptrdiff_t CPopFaction_approval = 0x58;
    inline constexpr std::ptrdiff_t CPopFaction_support = 0x48;
    inline constexpr std::ptrdiff_t CRandomLog_config = 0x38;
    inline constexpr std::ptrdiff_t CScriptedRule_index = 0x0;
    inline constexpr std::ptrdiff_t CScriptedRule_tree = 0x8;
    inline constexpr std::ptrdiff_t CScriptedTrigger_expected = 0xE0;
    inline constexpr std::ptrdiff_t CScriptedTrigger_inner = 0xD0;
    inline constexpr std::ptrdiff_t CScriptedTrigger_mode = 0xE8;
    inline constexpr std::ptrdiff_t CScriptedVariable_size = 0x158;
    inline constexpr std::ptrdiff_t CScriptedVariable_token = 0x30;
    inline constexpr std::ptrdiff_t CShipDesignImplementation_design = 0x530;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_country = 0x0;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_modifier = 0x10;
    inline constexpr std::ptrdiff_t CShipGrowthStageEconomicUnit_stage = 0x8;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_map = 0x10;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_operator_bytes = 0x550;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_operator_fingerprint = 0x25F9EBDE;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_rand = 0x8;
    inline constexpr std::ptrdiff_t CShipUpdateParallelFunc_ships = 0x0;
    inline constexpr std::ptrdiff_t CShip_id = 0x18;
    inline constexpr std::ptrdiff_t CStaticLexer_built = 0x7C;
    inline constexpr std::ptrdiff_t CStaticLexer_dynamic = 0x50;
    inline constexpr std::ptrdiff_t CStaticLexer_entries = 0x70;
    inline constexpr std::ptrdiff_t CStaticLexer_entry_size = 0x30;
    inline constexpr std::ptrdiff_t CStaticLexer_names = 0x68;
    inline constexpr std::ptrdiff_t CStaticLexer_token_count = 0x80;
    inline constexpr std::ptrdiff_t CStaticLexer_wanted = 0x80;
    inline constexpr std::ptrdiff_t CStrikeCraft_id = 0x8;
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
    inline constexpr std::ptrdiff_t CombatTargets_AddTasks_bytes = 0x27C;
    inline constexpr std::ptrdiff_t CombatTargets_AddTasks_fingerprint = 0x3362F980;
    inline constexpr std::ptrdiff_t CombatTargets_Build_bytes = 0x117A;
    inline constexpr std::ptrdiff_t CombatTargets_Build_fingerprint = 0x99740435;
    inline constexpr std::ptrdiff_t CombatTargets_Run_bytes = 0x31B;
    inline constexpr std::ptrdiff_t CombatTargets_Run_fingerprint = 0xFA8E5F19;
    inline constexpr std::ptrdiff_t CombatTargets_call_disp = 0x1;
    inline constexpr std::ptrdiff_t CombatTargets_call_opcode = 0xE8;
    inline constexpr std::ptrdiff_t CombatTargets_call_size = 0x5;
    inline constexpr std::ptrdiff_t CombatTargets_group = 0x400;
    inline constexpr std::ptrdiff_t CombatTargets_mode_one = 0x0;
    inline constexpr std::ptrdiff_t CombatTargets_pool = 0x1;
    inline constexpr std::ptrdiff_t CombatTargets_pool_count = 0x18;
    inline constexpr std::ptrdiff_t CombatTargets_scheduler = 0x384A800;
    inline constexpr std::ptrdiff_t CombatTargets_workers = 0x6C8;
    inline constexpr std::ptrdiff_t Craft_addKey = 0x1C0;
    inline constexpr std::ptrdiff_t Craft_amount = 0x20;
    inline constexpr std::ptrdiff_t Craft_base = 0x1170;
    inline constexpr std::ptrdiff_t Craft_combat = 0x10;
    inline constexpr std::ptrdiff_t Craft_component = 0x8;
    inline constexpr std::ptrdiff_t Craft_cooldown = 0x1180;
    inline constexpr std::ptrdiff_t Craft_dbCount = 0x28;
    inline constexpr std::ptrdiff_t Craft_dbFree = 0x2C;
    inline constexpr std::ptrdiff_t Craft_dbHi = 0x24;
    inline constexpr std::ptrdiff_t Craft_fleet = 0x8;
    inline constexpr std::ptrdiff_t Craft_keyCount = 0x1C;
    inline constexpr std::ptrdiff_t Craft_keys = 0x10;
    inline constexpr std::ptrdiff_t Craft_list = 0x10;
    inline constexpr std::ptrdiff_t Craft_listCount = 0x1C;
    inline constexpr std::ptrdiff_t Craft_manager = 0x930;
    inline constexpr std::ptrdiff_t Craft_minimum = 0x13550;
    inline constexpr std::ptrdiff_t Craft_modifier = 0xB48;
    inline constexpr std::ptrdiff_t Craft_mulBound = 0xB504F333;
    inline constexpr std::ptrdiff_t Craft_mulKey = 0x1C1;
    inline constexpr std::ptrdiff_t Craft_recall = 0x155;
    inline constexpr std::ptrdiff_t Craft_recycle = 0x154;
    inline constexpr std::ptrdiff_t Craft_regen = 0x1178;
    inline constexpr std::ptrdiff_t Craft_regenKey = 0x1BF;
    inline constexpr std::ptrdiff_t Craft_section = 0x18;
    inline constexpr std::ptrdiff_t Craft_shipID = 0x80;
    inline constexpr std::ptrdiff_t Craft_shipUnit = 0x40;
    inline constexpr std::ptrdiff_t Craft_step = 0x2710;
    inline constexpr std::ptrdiff_t Craft_timer = 0x28;
    inline constexpr std::ptrdiff_t Craft_unit = 0x186A0;
    inline constexpr std::ptrdiff_t FlameAge_life = 0x24;
    inline constexpr std::ptrdiff_t FlameAge_size = 0x5C;
    inline constexpr std::ptrdiff_t FlameEntity_list = 0xC0;
    inline constexpr std::ptrdiff_t FlameEvent_beam = 0x430;
    inline constexpr std::ptrdiff_t FlameEvent_call = 0x418;
    inline constexpr std::ptrdiff_t FlameEvent_entity = 0x208;
    inline constexpr std::ptrdiff_t FlameEvent_kind = 0x438;
    inline constexpr std::ptrdiff_t FlameEvent_sound = 0x440;
    inline constexpr std::ptrdiff_t FlameInfo_entity = 0x18;
    inline constexpr std::ptrdiff_t FlameInfo_size = 0x38;
    inline constexpr std::ptrdiff_t FlameInstance_forces = 0x3C;
    inline constexpr std::ptrdiff_t FlameInstance_random = 0x20;
    inline constexpr std::ptrdiff_t FlameKind_effect = 0x50;
    inline constexpr std::ptrdiff_t FlameLayer_animated = 0x89E;
    inline constexpr std::ptrdiff_t FlameLayer_emission = 0x120;
    inline constexpr std::ptrdiff_t FlameLayer_most = 0x750;
    inline constexpr std::ptrdiff_t FlameLayer_number = 0x8A4;
    inline constexpr std::ptrdiff_t FlameLayer_ordered = 0x89C;
    inline constexpr std::ptrdiff_t FlameLayer_slaves = 0x8FC;
    inline constexpr std::ptrdiff_t FlameManager_room = 0x38;
    inline constexpr std::ptrdiff_t FlameParticle_colour = 0x24;
    inline constexpr std::ptrdiff_t FlameParticle_size = 0xC;
    inline constexpr std::ptrdiff_t FlameParticle_turn = 0x10;
    inline constexpr std::ptrdiff_t FlameState_ages = 0x8;
    inline constexpr std::ptrdiff_t FlameState_burning = 0x64;
    inline constexpr std::ptrdiff_t FlameState_living = 0x4C;
    inline constexpr std::ptrdiff_t FlameState_owed = 0x68;
    inline constexpr std::ptrdiff_t FlameState_pause = 0x60;
    inline constexpr std::ptrdiff_t FlameState_pulse = 0x58;
    inline constexpr std::ptrdiff_t FlameState_time = 0x50;
    inline constexpr std::ptrdiff_t Flame_Collect_bytes = 0x334;
    inline constexpr std::ptrdiff_t Flame_Collect_fingerprint = 0x19D4A953;
    inline constexpr std::ptrdiff_t Flame_Event_bytes = 0x5A3;
    inline constexpr std::ptrdiff_t Flame_Event_fingerprint = 0x7962F9B6;
    inline constexpr std::ptrdiff_t Flame_Forces_bytes = 0x480C;
    inline constexpr std::ptrdiff_t Flame_Forces_fingerprint = 0xA7EB6B2A;
    inline constexpr std::ptrdiff_t Flame_Insert_bytes = 0x1AD;
    inline constexpr std::ptrdiff_t Flame_Insert_fingerprint = 0x27EDBAC;
    inline constexpr std::ptrdiff_t Flame_New_bytes = 0x122;
    inline constexpr std::ptrdiff_t Flame_New_fingerprint = 0x81008C2A;
    inline constexpr std::ptrdiff_t Flame_Spawn_bytes = 0x2BA1;
    inline constexpr std::ptrdiff_t Flame_Spawn_fingerprint = 0x47F79475;
    inline constexpr std::ptrdiff_t Flame_StepAll_bytes = 0x584;
    inline constexpr std::ptrdiff_t Flame_StepAll_fingerprint = 0x400CBA46;
    inline constexpr std::ptrdiff_t Flame_StepSome_bytes = 0x130;
    inline constexpr std::ptrdiff_t Flame_StepSome_fingerprint = 0x9FA5851A;
    inline constexpr std::ptrdiff_t Flame_Step_bytes = 0xE98;
    inline constexpr std::ptrdiff_t Flame_Step_fingerprint = 0x22268DFE;
    inline constexpr std::ptrdiff_t FlightAsset_reach = 0x1A0;
    inline constexpr std::ptrdiff_t FlightAsset_scale = 0x190;
    inline constexpr std::ptrdiff_t FlightAsset_shading = 0x1B0;
    inline constexpr std::ptrdiff_t FlightBucket_list = 0x8;
    inline constexpr std::ptrdiff_t FlightBucket_shift = 0x5;
    inline constexpr std::ptrdiff_t FlightCamera_planes = 0x1B8;
    inline constexpr std::ptrdiff_t FlightCamera_position = 0x180;
    inline constexpr std::ptrdiff_t FlightCoordinate_system = 0x20;
    inline constexpr std::ptrdiff_t FlightCoordinate_x = 0x8;
    inline constexpr std::ptrdiff_t FlightCoordinate_y = 0x10;
    inline constexpr std::ptrdiff_t FlightCraft_age = 0x70;
    inline constexpr std::ptrdiff_t FlightCraft_constants = 0x84;
    inline constexpr std::ptrdiff_t FlightCraft_entity = 0x28;
    inline constexpr std::ptrdiff_t FlightCraft_gone = 0x80;
    inline constexpr std::ptrdiff_t FlightCraft_id = 0x74;
    inline constexpr std::ptrdiff_t FlightCraft_last = 0x54;
    inline constexpr std::ptrdiff_t FlightCraft_launchDirection = 0x14;
    inline constexpr std::ptrdiff_t FlightCraft_launchPosition = 0x8;
    inline constexpr std::ptrdiff_t FlightCraft_launched = 0x20;
    inline constexpr std::ptrdiff_t FlightCraft_offset = 0x60;
    inline constexpr std::ptrdiff_t FlightCraft_position = 0x30;
    inline constexpr std::ptrdiff_t FlightCraft_shots = 0xB38;
    inline constexpr std::ptrdiff_t FlightCraft_target = 0x3C;
    inline constexpr std::ptrdiff_t FlightCraft_trail = 0x110;
    inline constexpr std::ptrdiff_t FlightCraft_velocity = 0x48;
    inline constexpr std::ptrdiff_t FlightCraft_yaw = 0x6C;
    inline constexpr std::ptrdiff_t FlightEffect_layerCount = 0xB4;
    inline constexpr std::ptrdiff_t FlightEffect_layers = 0xA8;
    inline constexpr std::ptrdiff_t FlightEntity_age = 0x11C;
    inline constexpr std::ptrdiff_t FlightEntity_attached = 0xFC;
    inline constexpr std::ptrdiff_t FlightEntity_children = 0x114;
    inline constexpr std::ptrdiff_t FlightEntity_dying = 0x15D;
    inline constexpr std::ptrdiff_t FlightEntity_ends = 0x159;
    inline constexpr std::ptrdiff_t FlightEntity_fadeIn = 0x120;
    inline constexpr std::ptrdiff_t FlightEntity_fadeOut = 0x128;
    inline constexpr std::ptrdiff_t FlightEntity_hidden = 0x15C;
    inline constexpr std::ptrdiff_t FlightEntity_local = 0x24;
    inline constexpr std::ptrdiff_t FlightEntity_mesh = 0x10;
    inline constexpr std::ptrdiff_t FlightEntity_parent = 0xD8;
    inline constexpr std::ptrdiff_t FlightEntity_particleCount = 0xD4;
    inline constexpr std::ptrdiff_t FlightEntity_particles = 0xC8;
    inline constexpr std::ptrdiff_t FlightEntity_rate = 0xB8;
    inline constexpr std::ptrdiff_t FlightEntity_sounds = 0x14C;
    inline constexpr std::ptrdiff_t FlightEntity_state = 0x8;
    inline constexpr std::ptrdiff_t FlightEntity_total = 0xB0;
    inline constexpr std::ptrdiff_t FlightEntity_treeNode = 0x20;
    inline constexpr std::ptrdiff_t FlightEntity_trees = 0x18;
    inline constexpr std::ptrdiff_t FlightEntity_views = 0x1C;
    inline constexpr std::ptrdiff_t FlightEntity_visible = 0x158;
    inline constexpr std::ptrdiff_t FlightEvent_once = 0x44A;
    inline constexpr std::ptrdiff_t FlightEvent_size = 0x450;
    inline constexpr std::ptrdiff_t FlightFlameType_bucket = 0x40;
    inline constexpr std::ptrdiff_t FlightFlameType_scale = 0x38;
    inline constexpr std::ptrdiff_t FlightFlame_active = 0x31;
    inline constexpr std::ptrdiff_t FlightFlame_flags = 0x68;
    inline constexpr std::ptrdiff_t FlightFlame_from = 0x20;
    inline constexpr std::ptrdiff_t FlightFlame_how = 0x2C;
    inline constexpr std::ptrdiff_t FlightFlame_instance = 0x70;
    inline constexpr std::ptrdiff_t FlightFlame_matrix = 0x8;
    inline constexpr std::ptrdiff_t FlightFlame_node = 0x28;
    inline constexpr std::ptrdiff_t FlightFlame_scale = 0x78;
    inline constexpr std::ptrdiff_t FlightFlame_second = 0x8;
    inline constexpr std::ptrdiff_t FlightFlame_type = 0x60;
    inline constexpr std::ptrdiff_t FlightInstance_pull = 0x48;
    inline constexpr std::ptrdiff_t FlightInstance_rate = 0x50;
    inline constexpr std::ptrdiff_t FlightInstance_shown = 0x55;
    inline constexpr std::ptrdiff_t FlightInstance_stateCount = 0x1C;
    inline constexpr std::ptrdiff_t FlightInstance_stateLife = 0x54;
    inline constexpr std::ptrdiff_t FlightInstance_stateSize = 0x88;
    inline constexpr std::ptrdiff_t FlightInstance_states = 0x10;
    inline constexpr std::ptrdiff_t FlightLayer_pulls = 0x8C9;
    inline constexpr std::ptrdiff_t FlightLayer_size = 0x900;
    inline constexpr std::ptrdiff_t FlightManager_crafts = 0x8;
    inline constexpr std::ptrdiff_t FlightManager_garbage = 0x38;
    inline constexpr std::ptrdiff_t FlightManager_strays = 0x20;
    inline constexpr std::ptrdiff_t FlightMesh_constantBytes = 0xB8;
    inline constexpr std::ptrdiff_t FlightMesh_constants = 0xB0;
    inline constexpr std::ptrdiff_t FlightMesh_flags = 0x68;
    inline constexpr std::ptrdiff_t FlightMesh_frame = 0x58;
    inline constexpr std::ptrdiff_t FlightMesh_matrix = 0x8;
    inline constexpr std::ptrdiff_t FlightMesh_transparent = 0x78;
    inline constexpr std::ptrdiff_t FlightMesh_type = 0x60;
    inline constexpr std::ptrdiff_t FlightNode_list = 0x18;
    inline constexpr std::ptrdiff_t FlightNode_size = 0x30;
    inline constexpr std::ptrdiff_t FlightPlace_count = 0x14;
    inline constexpr std::ptrdiff_t FlightPlace_data = 0x8;
    inline constexpr std::ptrdiff_t FlightPlace_size = 0x2E0;
    inline constexpr std::ptrdiff_t FlightScene_flames = 0x9C;
    inline constexpr std::ptrdiff_t FlightScene_treeCount = 0x6C;
    inline constexpr std::ptrdiff_t FlightScene_trees = 0x60;
    inline constexpr std::ptrdiff_t FlightScene_views = 0x98;
    inline constexpr std::ptrdiff_t FlightShading_first = 0x40;
    inline constexpr std::ptrdiff_t FlightShading_fourth = 0x54;
    inline constexpr std::ptrdiff_t FlightShading_perAge = 0x50;
    inline constexpr std::ptrdiff_t FlightShip_coordinate = 0x20;
    inline constexpr std::ptrdiff_t FlightShip_id = 0x18;
    inline constexpr std::ptrdiff_t FlightShip_place = 0x100C;
    inline constexpr std::ptrdiff_t FlightShot_size = 0xA0;
    inline constexpr std::ptrdiff_t FlightSim_coordinate = 0x18;
    inline constexpr std::ptrdiff_t FlightSim_ship = 0xC0;
    inline constexpr std::ptrdiff_t FlightSim_turn = 0x68;
    inline constexpr std::ptrdiff_t FlightState_eventCount = 0x64;
    inline constexpr std::ptrdiff_t FlightState_events = 0x58;
    inline constexpr std::ptrdiff_t FlightState_loops = 0x24;
    inline constexpr std::ptrdiff_t FlightStray_craft = 0xA0;
    inline constexpr std::ptrdiff_t FlightStray_size = 0xA8;
    inline constexpr std::ptrdiff_t FlightTrail_last = 0x8;
    inline constexpr std::ptrdiff_t FlightTrail_time = 0xA18;
    inline constexpr std::ptrdiff_t FlightTree_nodes = 0x18;
    inline constexpr std::ptrdiff_t FlightTree_size = 0x28;
    inline constexpr std::ptrdiff_t FlightType_always = 0x178;
    inline constexpr std::ptrdiff_t FlightType_animated = 0x180;
    inline constexpr std::ptrdiff_t FlightType_distanceCount = 0x154;
    inline constexpr std::ptrdiff_t FlightType_distances = 0x148;
    inline constexpr std::ptrdiff_t FlightType_kind = 0x44;
    inline constexpr std::ptrdiff_t FlightType_levels = 0x6C;
    inline constexpr std::ptrdiff_t FlightType_nodeCount = 0x10C;
    inline constexpr std::ptrdiff_t FlightType_nodeMatrix = 0x30;
    inline constexpr std::ptrdiff_t FlightType_nodeSize = 0x78;
    inline constexpr std::ptrdiff_t FlightType_nodes = 0x100;
    inline constexpr std::ptrdiff_t FlightType_reach = 0x3C;
    inline constexpr std::ptrdiff_t FlightType_solid = 0x179;
    inline constexpr std::ptrdiff_t FlightType_sphere = 0x88;
    inline constexpr std::ptrdiff_t FlightView_places = 0x78;
    inline constexpr std::ptrdiff_t Flight_DrawFlame_bytes = 0x228;
    inline constexpr std::ptrdiff_t Flight_DrawFlame_fingerprint = 0xE8A4FB9F;
    inline constexpr std::ptrdiff_t Flight_DrawMesh_bytes = 0x18E;
    inline constexpr std::ptrdiff_t Flight_DrawMesh_fingerprint = 0x9022465D;
    inline constexpr std::ptrdiff_t Flight_Drop_bytes = 0xC2;
    inline constexpr std::ptrdiff_t Flight_Drop_fingerprint = 0x8DA7925E;
    inline constexpr std::ptrdiff_t Flight_Entities_bytes = 0x1919;
    inline constexpr std::ptrdiff_t Flight_Entities_fingerprint = 0x1FB8FEFE;
    inline constexpr std::ptrdiff_t Flight_Fade_bytes = 0xC4;
    inline constexpr std::ptrdiff_t Flight_Fade_fingerprint = 0xFF9A2868;
    inline constexpr std::ptrdiff_t Flight_Finished_bytes = 0x4D;
    inline constexpr std::ptrdiff_t Flight_Finished_fingerprint = 0x59713199;
    inline constexpr std::ptrdiff_t Flight_Frame_bytes = 0x4E9;
    inline constexpr std::ptrdiff_t Flight_Frame_fingerprint = 0x24319320;
    inline constexpr std::ptrdiff_t Flight_Join_bytes = 0x5BC;
    inline constexpr std::ptrdiff_t Flight_Join_fingerprint = 0xCE1F63BC;
    inline constexpr std::ptrdiff_t Flight_LongestAxis_bytes = 0x60;
    inline constexpr std::ptrdiff_t Flight_LongestAxis_fingerprint = 0xD5745FC2;
    inline constexpr std::ptrdiff_t Flight_Multiply_bytes = 0x1E6;
    inline constexpr std::ptrdiff_t Flight_Multiply_fingerprint = 0xFE7804EC;
    inline constexpr std::ptrdiff_t Flight_NodeMatrix_bytes = 0xDE;
    inline constexpr std::ptrdiff_t Flight_NodeMatrix_fingerprint = 0x93E35AC2;
    inline constexpr std::ptrdiff_t Flight_PictureRate_bytes = 0x33;
    inline constexpr std::ptrdiff_t Flight_PictureRate_fingerprint = 0x28B41836;
    inline constexpr std::ptrdiff_t Flight_Place_bytes = 0x44D;
    inline constexpr std::ptrdiff_t Flight_Place_fingerprint = 0x53FCBFF0;
    inline constexpr std::ptrdiff_t Flight_PullFlame_bytes = 0x54;
    inline constexpr std::ptrdiff_t Flight_PullFlame_fingerprint = 0xCBE57D77;
    inline constexpr std::ptrdiff_t Flight_Seen_bytes = 0x109;
    inline constexpr std::ptrdiff_t Flight_Seen_fingerprint = 0xE4298F97;
    inline constexpr std::ptrdiff_t Flight_SetConstants_bytes = 0x89;
    inline constexpr std::ptrdiff_t Flight_SetConstants_fingerprint = 0x171265BE;
    inline constexpr std::ptrdiff_t Flight_SetRate_bytes = 0x170;
    inline constexpr std::ptrdiff_t Flight_SetRate_fingerprint = 0xD7E8B657;
    inline constexpr std::ptrdiff_t Flight_SetTransform_bytes = 0x95F;
    inline constexpr std::ptrdiff_t Flight_SetTransform_fingerprint = 0x19249953;
    inline constexpr std::ptrdiff_t Flight_Shade_bytes = 0x19F;
    inline constexpr std::ptrdiff_t Flight_Shade_fingerprint = 0xBE3ADD49;
    inline constexpr std::ptrdiff_t Flight_ShipPlace_bytes = 0x16A;
    inline constexpr std::ptrdiff_t Flight_ShipPlace_fingerprint = 0x3BBFF0D2;
    inline constexpr std::ptrdiff_t Flight_ShotEnd_bytes = 0x237;
    inline constexpr std::ptrdiff_t Flight_ShotEnd_fingerprint = 0x2DE44E6E;
    inline constexpr std::ptrdiff_t Flight_ShotErase_bytes = 0x204;
    inline constexpr std::ptrdiff_t Flight_ShotErase_fingerprint = 0xDB9673AF;
    inline constexpr std::ptrdiff_t Flight_Shot_bytes = 0x102;
    inline constexpr std::ptrdiff_t Flight_Shot_fingerprint = 0x7828FC51;
    inline constexpr std::ptrdiff_t Flight_SpeedStep_bytes = 0xC3;
    inline constexpr std::ptrdiff_t Flight_SpeedStep_fingerprint = 0x62213247;
    inline constexpr std::ptrdiff_t Flight_Sphere_bytes = 0x114;
    inline constexpr std::ptrdiff_t Flight_Sphere_fingerprint = 0x72E4BD55;
    inline constexpr std::ptrdiff_t Flight_StrayErase_bytes = 0x115;
    inline constexpr std::ptrdiff_t Flight_StrayErase_fingerprint = 0x33FBA636;
    inline constexpr std::ptrdiff_t Flight_ToPicture_bytes = 0x82;
    inline constexpr std::ptrdiff_t Flight_ToPicture_fingerprint = 0xE935662A;
    inline constexpr std::ptrdiff_t Flight_TrailSegment_bytes = 0x1B4;
    inline constexpr std::ptrdiff_t Flight_TrailSegment_fingerprint = 0x267B4918;
    inline constexpr std::ptrdiff_t Flight_Trail_bytes = 0x263;
    inline constexpr std::ptrdiff_t Flight_Trail_fingerprint = 0xDD76D7FD;
    inline constexpr std::ptrdiff_t Flight_TreeAdd_bytes = 0x17B;
    inline constexpr std::ptrdiff_t Flight_TreeAdd_fingerprint = 0x9E10F850;
    inline constexpr std::ptrdiff_t Flight_TurnStep_bytes = 0x89;
    inline constexpr std::ptrdiff_t Flight_TurnStep_fingerprint = 0x37CB2A96;
    inline constexpr std::ptrdiff_t Flight_Update_bytes = 0x2CB;
    inline constexpr std::ptrdiff_t Flight_Update_fingerprint = 0x816226EC;
    inline constexpr std::ptrdiff_t Flight_constantBytes = 0x88;
    inline constexpr std::ptrdiff_t Flight_idMask = 0xFFFFFF;
    inline constexpr std::ptrdiff_t Flight_idlerDay = 0x1018;
    inline constexpr std::ptrdiff_t Flight_idlerPaused = 0x594;
    inline constexpr std::ptrdiff_t Flight_idlerSystem = 0x48C;
    inline constexpr std::ptrdiff_t Flight_idlerView = 0x198;
    inline constexpr std::ptrdiff_t Flight_moved = 0x6;
    inline constexpr std::ptrdiff_t Flight_systemId = 0x8;
    inline constexpr std::ptrdiff_t Flight_vtArrayFree = 0x3;
    inline constexpr std::ptrdiff_t Flight_vtCoordinate = 0x1;
    inline constexpr std::ptrdiff_t Flight_vtShipValid = 0x4;
    inline constexpr std::ptrdiff_t Flight_vtSpeed = 0x4;
    inline constexpr std::ptrdiff_t Flight_vtValid = 0x1;
    inline constexpr std::ptrdiff_t Galaxy_GuiGet_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_GuiGet_fingerprint = 0x169BD0D9;
    inline constexpr std::ptrdiff_t Galaxy_GuiObject = 0xB50;
    inline constexpr std::ptrdiff_t Galaxy_GuiSlot = 0x1F8;
    inline constexpr std::ptrdiff_t Galaxy_branchByte = 0x108;
    inline constexpr std::ptrdiff_t Galaxy_branchFn_bytes = 0x8;
    inline constexpr std::ptrdiff_t Galaxy_branchFn_fingerprint = 0x1F041361;
    inline constexpr std::ptrdiff_t Galaxy_branchSlot = 0x2B8;
    inline constexpr std::ptrdiff_t Galaxy_contextAt = 0x2A0;
    inline constexpr std::ptrdiff_t Galaxy_contextCount = 0x10;
    inline constexpr std::ptrdiff_t Galaxy_contexts = 0x8;
    inline constexpr std::ptrdiff_t Galaxy_deltaCapRva = 0x27A31E0;
    inline constexpr std::ptrdiff_t Galaxy_drawIndexed_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_drawIndexed_fingerprint = 0xDFDE7230;
    inline constexpr std::ptrdiff_t Galaxy_drawInstanced_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_drawInstanced_fingerprint = 0xD2D07074;
    inline constexpr std::ptrdiff_t Galaxy_draw_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_draw_fingerprint = 0xD41E8EA7;
    inline constexpr std::ptrdiff_t Galaxy_dustSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_dustSite_fingerprint = 0x27B5EE7A;
    inline constexpr std::ptrdiff_t Galaxy_fleetID = 0x438;
    inline constexpr std::ptrdiff_t Galaxy_fleetUpdate_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_fleetUpdate_fingerprint = 0xABC0818D;
    inline constexpr std::ptrdiff_t Galaxy_iconLocal = 0x14;
    inline constexpr std::ptrdiff_t Galaxy_iconRoot = 0x8;
    inline constexpr std::ptrdiff_t Galaxy_iconSlot = 0x18;
    inline constexpr std::ptrdiff_t Galaxy_iconTarget = 0x74;
    inline constexpr std::ptrdiff_t Galaxy_iconVisible = 0x8C;
    inline constexpr std::ptrdiff_t Galaxy_iconWorld = 0x58;
    inline constexpr std::ptrdiff_t Galaxy_iconsArray = 0x40;
    inline constexpr std::ptrdiff_t Galaxy_iconsN = 0x4C;
    inline constexpr std::ptrdiff_t Galaxy_indexCount = 0x4;
    inline constexpr std::ptrdiff_t Galaxy_instancedDispatch_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_instancedDispatch_fingerprint = 0xFC9EE6B2;
    inline constexpr std::ptrdiff_t Galaxy_instancedReturn_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_instancedReturn_fingerprint = 0x7A0C5FDD;
    inline constexpr std::ptrdiff_t Galaxy_nebulaSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_nebulaSite_fingerprint = 0x811D9D6D;
    inline constexpr std::ptrdiff_t Galaxy_panelIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_panelIp_fingerprint = 0xF9BD1245;
    inline constexpr std::ptrdiff_t Galaxy_pinSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_pinSite_fingerprint = 0x7A4B027C;
    inline constexpr std::ptrdiff_t Galaxy_portraitAIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_portraitAIp_fingerprint = 0xC968471B;
    inline constexpr std::ptrdiff_t Galaxy_portraitBIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_portraitBIp_fingerprint = 0xA805184C;
    inline constexpr std::ptrdiff_t Galaxy_postCameraIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_postCameraIp_fingerprint = 0x64C24C07;
    inline constexpr std::ptrdiff_t Galaxy_present_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_present_fingerprint = 0x55421C33;
    inline constexpr std::ptrdiff_t Galaxy_primIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_primIp_fingerprint = 0x10A16DB6;
    inline constexpr std::ptrdiff_t Galaxy_regionSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_regionSite_fingerprint = 0x63F7831E;
    inline constexpr std::ptrdiff_t Galaxy_restoreSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_restoreSite_fingerprint = 0xCA28F68D;
    inline constexpr std::ptrdiff_t Galaxy_rootUpdate_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_rootUpdate_fingerprint = 0x91D07C79;
    inline constexpr std::ptrdiff_t Galaxy_showByte = 0xB9;
    inline constexpr std::ptrdiff_t Galaxy_showFn_bytes = 0x8;
    inline constexpr std::ptrdiff_t Galaxy_showFn_fingerprint = 0x3B599F13;
    inline constexpr std::ptrdiff_t Galaxy_showSlot = 0x78;
    inline constexpr std::ptrdiff_t Galaxy_sibling = 0x78;
    inline constexpr std::ptrdiff_t Galaxy_skySite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_skySite_fingerprint = 0x36178671;
    inline constexpr std::ptrdiff_t Galaxy_starID = 0x1E0;
    inline constexpr std::ptrdiff_t Galaxy_stormID = 0x90;
    inline constexpr std::ptrdiff_t Galaxy_stormSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_stormSite_fingerprint = 0xD928F37A;
    inline constexpr std::ptrdiff_t Galaxy_stormUpdate_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_stormUpdate_fingerprint = 0xD0CC2631;
    inline constexpr std::ptrdiff_t Galaxy_swapChain = 0x48;
    inline constexpr std::ptrdiff_t Galaxy_textPrimIp_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_textPrimIp_fingerprint = 0xC5973AD2;
    inline constexpr std::ptrdiff_t Galaxy_textSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_textSite_fingerprint = 0xD148FEA0;
    inline constexpr std::ptrdiff_t Galaxy_updateRva_bytes = 0x20;
    inline constexpr std::ptrdiff_t Galaxy_updateRva_fingerprint = 0x7E63CFAF;
    inline constexpr std::ptrdiff_t Galaxy_updateSite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_updateSite_fingerprint = 0xD0A7E37F;
    inline constexpr std::ptrdiff_t Galaxy_vertexCount = 0x8;
    inline constexpr std::ptrdiff_t Galaxy_vpOffset = 0x80;
    inline constexpr std::ptrdiff_t Galaxy_waySite_bytes = 0xC;
    inline constexpr std::ptrdiff_t Galaxy_waySite_fingerprint = 0xA0E81C29;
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
    inline constexpr std::ptrdiff_t Market_CHasCivicTrigger_vtable = 0x27550F0;
    inline constexpr std::ptrdiff_t Market_CHasCrisisPerkTrigger_vtable = 0x2753D40;
    inline constexpr std::ptrdiff_t Market_CHasValidCivicTrigger_vtable = 0x27551E0;
    inline constexpr std::ptrdiff_t Market_CIsCountryTypeTrigger_vtable = 0x2758750;
    inline constexpr std::ptrdiff_t Market_CScriptedTrigger_vtable = 0x2767AE8;
    inline constexpr std::ptrdiff_t Market_base_civic = 0x5;
    inline constexpr std::ptrdiff_t Market_base_perk = 0x0;
    inline constexpr std::ptrdiff_t Market_base_type = 0x1;
    inline constexpr std::ptrdiff_t Market_base_valid = 0x0;
    inline constexpr std::ptrdiff_t Market_buy_bytes = 0x65;
    inline constexpr std::ptrdiff_t Market_buy_fingerprint = 0x769D6F84;
    inline constexpr std::ptrdiff_t Market_call_opcode = 0xE8;
    inline constexpr std::ptrdiff_t Market_call_size = 0x5;
    inline constexpr std::ptrdiff_t Market_check_perk_bytes = 0x6A;
    inline constexpr std::ptrdiff_t Market_check_perk_fingerprint = 0x1177875B;
    inline constexpr std::ptrdiff_t Market_civic_count = 0x34;
    inline constexpr std::ptrdiff_t Market_civic_data = 0x28;
    inline constexpr std::ptrdiff_t Market_country_bytes = 0x1D0;
    inline constexpr std::ptrdiff_t Market_country_crisis = 0x35B8;
    inline constexpr std::ptrdiff_t Market_country_fingerprint = 0x373DF0DC;
    inline constexpr std::ptrdiff_t Market_country_government = 0x1DB0;
    inline constexpr std::ptrdiff_t Market_country_type = 0x2F28;
    inline constexpr std::ptrdiff_t Market_extended_civic = 0x0;
    inline constexpr std::ptrdiff_t Market_extended_perk = 0x1;
    inline constexpr std::ptrdiff_t Market_extended_type = 0x3;
    inline constexpr std::ptrdiff_t Market_extended_valid = 0x5;
    inline constexpr std::ptrdiff_t Market_jump_opcode = 0xE9;
    inline constexpr std::ptrdiff_t Market_level_count = 0x24;
    inline constexpr std::ptrdiff_t Market_level_data = 0x18;
    inline constexpr std::ptrdiff_t Market_parent_return = 0x1C0;
    inline constexpr std::ptrdiff_t Market_perk_bytes = 0x93;
    inline constexpr std::ptrdiff_t Market_perk_fingerprint = 0x988FAA40;
    inline constexpr std::ptrdiff_t Market_predicate_definition = 0x78;
    inline constexpr std::ptrdiff_t Market_rel32_offset = 0x1;
    inline constexpr std::ptrdiff_t Market_resource_bytes = 0x18A;
    inline constexpr std::ptrdiff_t Market_resource_fingerprint = 0x5F115FE6;
    inline constexpr std::ptrdiff_t Market_rule_index = 0x50;
    inline constexpr std::ptrdiff_t Market_script_direct = 0x1;
    inline constexpr std::ptrdiff_t MeshApplication_device = 0x10;
    inline constexpr std::ptrdiff_t MeshApplication_effects = 0x50;
    inline constexpr std::ptrdiff_t MeshAsset_levels = 0x60;
    inline constexpr std::ptrdiff_t MeshBuffer_count = 0x50;
    inline constexpr std::ptrdiff_t MeshConstants_size = 0xE0;
    inline constexpr std::ptrdiff_t MeshConstants_slot = 0x1;
    inline constexpr std::ptrdiff_t MeshEffects_count = 0x18;
    inline constexpr std::ptrdiff_t MeshItem_level = 0x0;
    inline constexpr std::ptrdiff_t MeshItem_mesh = 0x8;
    inline constexpr std::ptrdiff_t MeshItem_size = 0x50;
    inline constexpr std::ptrdiff_t MeshItem_spare = 0x4;
    inline constexpr std::ptrdiff_t MeshItem_world = 0x10;
    inline constexpr std::ptrdiff_t MeshLevel_count = 0x14;
    inline constexpr std::ptrdiff_t MeshLevel_parts = 0x8;
    inline constexpr std::ptrdiff_t MeshLevel_size = 0x18;
    inline constexpr std::ptrdiff_t MeshList_size = 0x18;
    inline constexpr std::ptrdiff_t MeshObject_alpha = 0x78;
    inline constexpr std::ptrdiff_t MeshObject_asset = 0x60;
    inline constexpr std::ptrdiff_t MeshObject_bones = 0x70;
    inline constexpr std::ptrdiff_t MeshObject_constantBytes = 0xB8;
    inline constexpr std::ptrdiff_t MeshObject_constants = 0xB0;
    inline constexpr std::ptrdiff_t MeshObject_levelCount = 0xD4;
    inline constexpr std::ptrdiff_t MeshObject_levels = 0xC8;
    inline constexpr std::ptrdiff_t MeshObject_textureCount = 0x6;
    inline constexpr std::ptrdiff_t MeshObject_textureSlot = 0x128;
    inline constexpr std::ptrdiff_t MeshObject_textures = 0xF8;
    inline constexpr std::ptrdiff_t MeshObject_values = 0x48;
    inline constexpr std::ptrdiff_t MeshPart_size = 0x38;
    inline constexpr std::ptrdiff_t MeshPass_itemOffset = 0x58;
    inline constexpr std::ptrdiff_t MeshProgram_pixel = 0x10;
    inline constexpr std::ptrdiff_t MeshProgram_vertex = 0x8;
    inline constexpr std::ptrdiff_t Mesh_BindConstants_bytes = 0x7F;
    inline constexpr std::ptrdiff_t Mesh_BindConstants_fingerprint = 0x29D3EF62;
    inline constexpr std::ptrdiff_t Mesh_Context_bytes = 0xFF;
    inline constexpr std::ptrdiff_t Mesh_Context_fingerprint = 0x56ACD5B5;
    inline constexpr std::ptrdiff_t Mesh_DrawIndexed_bytes = 0x37;
    inline constexpr std::ptrdiff_t Mesh_DrawIndexed_fingerprint = 0x8B099CA9;
    inline constexpr std::ptrdiff_t Mesh_MakePixelShader_bytes = 0x10B;
    inline constexpr std::ptrdiff_t Mesh_MakePixelShader_fingerprint = 0x3E0199F5;
    inline constexpr std::ptrdiff_t Mesh_MakeVertexShader_bytes = 0xD6;
    inline constexpr std::ptrdiff_t Mesh_MakeVertexShader_fingerprint = 0xFF2EB4B3;
    inline constexpr std::ptrdiff_t Mesh_Pass_bytes = 0x802;
    inline constexpr std::ptrdiff_t Mesh_Pass_fingerprint = 0x67FFD424;
    inline constexpr std::ptrdiff_t Mesh_ReloadEffects_bytes = 0x248;
    inline constexpr std::ptrdiff_t Mesh_ReloadEffects_fingerprint = 0x5C8943E9;
    inline constexpr std::ptrdiff_t Mesh_SetBlend_bytes = 0x59;
    inline constexpr std::ptrdiff_t Mesh_SetBlend_fingerprint = 0xC1AFE7F;
    inline constexpr std::ptrdiff_t Mesh_SetDepth_bytes = 0x53;
    inline constexpr std::ptrdiff_t Mesh_SetDepth_fingerprint = 0x2C49EACD;
    inline constexpr std::ptrdiff_t Mesh_SetIndexBuffer_bytes = 0x3E;
    inline constexpr std::ptrdiff_t Mesh_SetIndexBuffer_fingerprint = 0x5BE9CB2B;
    inline constexpr std::ptrdiff_t Mesh_SetProgram_bytes = 0x7A;
    inline constexpr std::ptrdiff_t Mesh_SetProgram_fingerprint = 0xF704C792;
    inline constexpr std::ptrdiff_t Mesh_SetRaster_bytes = 0x50;
    inline constexpr std::ptrdiff_t Mesh_SetRaster_fingerprint = 0xEE962B25;
    inline constexpr std::ptrdiff_t Mesh_SetTextures_bytes = 0x200;
    inline constexpr std::ptrdiff_t Mesh_SetTextures_fingerprint = 0xD4283422;
    inline constexpr std::ptrdiff_t Mesh_SetVertexBuffers_bytes = 0x10A;
    inline constexpr std::ptrdiff_t Mesh_SetVertexBuffers_fingerprint = 0x9F7104F3;
    inline constexpr std::ptrdiff_t Mesh_Upload_bytes = 0x165;
    inline constexpr std::ptrdiff_t Mesh_Upload_fingerprint = 0xFD8A5862;
    inline constexpr std::ptrdiff_t Micro_CraftLimit_bytes = 0x1C3;
    inline constexpr std::ptrdiff_t Micro_CraftLimit_fingerprint = 0x9A077853;
    inline constexpr std::ptrdiff_t Micro_Craft_bytes = 0x3B7;
    inline constexpr std::ptrdiff_t Micro_Craft_fingerprint = 0x695182EB;
    inline constexpr std::ptrdiff_t Micro_Destroy_bytes = 0xFC;
    inline constexpr std::ptrdiff_t Micro_Destroy_fingerprint = 0xC787C17C;
    inline constexpr std::ptrdiff_t Micro_Find_bytes = 0xB1;
    inline constexpr std::ptrdiff_t Micro_Find_fingerprint = 0xCC137C6D;
    inline constexpr std::ptrdiff_t Micro_GetModifier_bytes = 0x8;
    inline constexpr std::ptrdiff_t Micro_GetModifier_fingerprint = 0xDE9967D;
    inline constexpr std::ptrdiff_t Micro_Insert_bytes = 0x315;
    inline constexpr std::ptrdiff_t Micro_Insert_fingerprint = 0x4363238A;
    inline constexpr std::ptrdiff_t Micro_Move_bytes = 0x201;
    inline constexpr std::ptrdiff_t Micro_Move_fingerprint = 0x8BDDC1CF;
    inline constexpr std::ptrdiff_t Micro_SwapArray_bytes = 0x2D;
    inline constexpr std::ptrdiff_t Micro_SwapArray_fingerprint = 0xA6192C3D;
    inline constexpr std::ptrdiff_t Micro_callLength = 0x5;
    inline constexpr std::ptrdiff_t ModifierIdLookup_PairedValue_bytes = 0x138;
    inline constexpr std::ptrdiff_t ModifierIdLookup_PairedValue_fingerprint = 0x8D7543D2;
    inline constexpr std::ptrdiff_t ModifierIdLookup_stride = 0x10;
    inline constexpr std::ptrdiff_t ModifierIdLookup_values = 0x38;
    inline constexpr std::ptrdiff_t Participant_array = 0x18;
    inline constexpr std::ptrdiff_t Participant_count = 0x10;
    inline constexpr std::ptrdiff_t Participant_hashBasis = 0x811C9DC5;
    inline constexpr std::ptrdiff_t Participant_hashPrime = 0x1000193;
    inline constexpr std::ptrdiff_t Participant_key = 0x8;
    inline constexpr std::ptrdiff_t Participant_limit = 0x1C;
    inline constexpr std::ptrdiff_t Participant_mask = 0x14;
    inline constexpr std::ptrdiff_t Participant_maxProbe = 0x18;
    inline constexpr std::ptrdiff_t Participant_probe = 0x4;
    inline constexpr std::ptrdiff_t Participant_result = 0x8;
    inline constexpr std::ptrdiff_t Participant_slots = 0x8;
    inline constexpr std::ptrdiff_t Participant_stride = 0xC0;
    inline constexpr std::ptrdiff_t Participant_tail = 0xA8;
    inline constexpr std::ptrdiff_t Participant_value = 0x10;
    inline constexpr std::ptrdiff_t ParticleAttachment_parent = 0x20;
    inline constexpr std::ptrdiff_t ParticleEmitter_flags = 0x68;
    inline constexpr std::ptrdiff_t ParticleEmitter_instance = 0x70;
    inline constexpr std::ptrdiff_t ParticleEmitter_matrix = 0x8;
    inline constexpr std::ptrdiff_t ParticleEmitter_scale = 0x78;
    inline constexpr std::ptrdiff_t ParticleFlush_definition = 0xC0;
    inline constexpr std::ptrdiff_t ParticleFrame_backup = 0x4;
    inline constexpr std::ptrdiff_t ParticleFrame_scale = 0x18;
    inline constexpr std::ptrdiff_t ParticleInstance_count = 0x1C;
    inline constexpr std::ptrdiff_t ParticleInstance_index = 0x1E;
    inline constexpr std::ptrdiff_t ParticleInstance_matrix = 0x40;
    inline constexpr std::ptrdiff_t ParticleInstance_scale = 0x48;
    inline constexpr std::ptrdiff_t ParticleInstance_states = 0x10;
    inline constexpr std::ptrdiff_t ParticleRecord_data = 0x48;
    inline constexpr std::ptrdiff_t ParticleRecord_layer = 0x58;
    inline constexpr std::ptrdiff_t ParticleRecord_n = 0x40;
    inline constexpr std::ptrdiff_t ParticleRecord_size = 0x60;
    inline constexpr std::ptrdiff_t ParticleRecord_stride = 0x50;
    inline constexpr std::ptrdiff_t ParticleStaging_bytes = 0x8;
    inline constexpr std::ptrdiff_t ParticleStaging_n = 0x10;
    inline constexpr std::ptrdiff_t ParticleStaging_size = 0x18;
    inline constexpr std::ptrdiff_t ParticleStaging_stride = 0xC;
    inline constexpr std::ptrdiff_t ParticleState_data = 0x20;
    inline constexpr std::ptrdiff_t ParticleState_n = 0x48;
    inline constexpr std::ptrdiff_t ParticleState_size = 0x88;
    inline constexpr std::ptrdiff_t ParticleState_stride = 0x28;
    inline constexpr std::ptrdiff_t ParticleType_layers = 0x60;
    inline constexpr std::ptrdiff_t ParticleType_params = 0x78;
    inline constexpr std::ptrdiff_t Particle_Append_bytes = 0x2CF;
    inline constexpr std::ptrdiff_t Particle_Append_fingerprint = 0x539692F7;
    inline constexpr std::ptrdiff_t Particle_Check_bytes = 0xD8;
    inline constexpr std::ptrdiff_t Particle_Check_fingerprint = 0xE858589C;
    inline constexpr std::ptrdiff_t Particle_CollectOne_bytes = 0x334;
    inline constexpr std::ptrdiff_t Particle_CollectOne_fingerprint = 0x19D4A953;
    inline constexpr std::ptrdiff_t Particle_Collect_bytes = 0x23C;
    inline constexpr std::ptrdiff_t Particle_Collect_fingerprint = 0x36E791DA;
    inline constexpr std::ptrdiff_t Particle_DrawList_bytes = 0x47C;
    inline constexpr std::ptrdiff_t Particle_DrawList_fingerprint = 0x706809DF;
    inline constexpr std::ptrdiff_t Particle_EntityUpdate_bytes = 0x1919;
    inline constexpr std::ptrdiff_t Particle_EntityUpdate_fingerprint = 0x1FB8FEFE;
    inline constexpr std::ptrdiff_t Particle_Flush_bytes = 0x381;
    inline constexpr std::ptrdiff_t Particle_Flush_fingerprint = 0xA87DBA2D;
    inline constexpr std::ptrdiff_t Particle_MatrixScale_bytes = 0x60;
    inline constexpr std::ptrdiff_t Particle_MatrixScale_fingerprint = 0xD5745FC2;
    inline constexpr std::ptrdiff_t Particle_SetScale_bytes = 0x54;
    inline constexpr std::ptrdiff_t Particle_SetScale_fingerprint = 0xCBE57D77;
    inline constexpr std::ptrdiff_t Particle_SubEntityUpdate_bytes = 0x1312;
    inline constexpr std::ptrdiff_t Particle_SubEntityUpdate_fingerprint = 0x93EB3CAC;
    inline constexpr std::ptrdiff_t Particle_layerBytes = 0x20000;
    inline constexpr std::ptrdiff_t Particle_matrices = 0x32;
    inline constexpr std::ptrdiff_t Particle_matrixSize = 0x40;
    inline constexpr std::ptrdiff_t Research_Nation_bytes = 0x5AD;
    inline constexpr std::ptrdiff_t Research_Nation_fingerprint = 0xB35B9178;
    inline constexpr std::ptrdiff_t Research_Upgrade_bytes = 0xF65;
    inline constexpr std::ptrdiff_t Research_Upgrade_fingerprint = 0x3FD1BA39;
    inline constexpr std::ptrdiff_t Research_call_size = 0x5;
    inline constexpr std::ptrdiff_t Research_component_count = 0x5C;
    inline constexpr std::ptrdiff_t Research_from = 0x8000000000;
    inline constexpr std::ptrdiff_t Research_section_count = 0x24;
    inline constexpr std::ptrdiff_t Research_sections = 0x18;
    inline constexpr std::ptrdiff_t Research_self = 0x4;
    inline constexpr std::ptrdiff_t SArgumentData_end = 0x34;
    inline constexpr std::ptrdiff_t SArgumentData_size = 0x68;
    inline constexpr std::ptrdiff_t SArgumentData_start = 0x30;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_owner = 0x60;
    inline constexpr std::ptrdiff_t SDatabaseObjectReference_size = 0xA8;
    inline constexpr std::ptrdiff_t SDistanceJumpInfo_cost = 0x0;
    inline constexpr std::ptrdiff_t SDistanceJumpInfo_jumps = 0x8;
    inline constexpr std::ptrdiff_t SFleetPathfindData_bytes = 0x20;
    inline constexpr std::ptrdiff_t SLatestShipDesign_size = 0x8;
    inline constexpr std::ptrdiff_t SceneCamera_inverseView = 0xC0;
    inline constexpr std::ptrdiff_t SceneCamera_projection = 0x40;
    inline constexpr std::ptrdiff_t SceneCamera_system = 0x274;
    inline constexpr std::ptrdiff_t ScenePicture_ship = 0x1C;
    inline constexpr std::ptrdiff_t ScenePicture_stateCount = 0x54;
    inline constexpr std::ptrdiff_t Scene_PlaceFind_bytes = 0xCE;
    inline constexpr std::ptrdiff_t Scene_PlaceFind_fingerprint = 0x4C797E5F;
    inline constexpr std::ptrdiff_t Scene_PlaceOf_bytes = 0x193;
    inline constexpr std::ptrdiff_t Scene_PlaceOf_fingerprint = 0xC30CC310;
    inline constexpr std::ptrdiff_t Scene_ShipUpdate_bytes = 0x826;
    inline constexpr std::ptrdiff_t Scene_ShipUpdate_fingerprint = 0x8C72390;
    inline constexpr std::ptrdiff_t Sensor_CallDisplacement = 0x1;
    inline constexpr std::ptrdiff_t Sensor_CallOpcode = 0xE8;
    inline constexpr std::ptrdiff_t Sensor_CallSize = 0x5;
    inline constexpr std::ptrdiff_t Sensor_ParallelHead = 0x4808588948C48B48;
    inline constexpr std::ptrdiff_t Sensor_RuleHead = 0x74894808245C8948;
    inline constexpr std::ptrdiff_t Sensor_RuleIndex = 0x9E;
    inline constexpr std::ptrdiff_t Sensor_SystemCount = 0x38C;
    inline constexpr std::ptrdiff_t Sensor_Systems = 0x380;
    inline constexpr std::ptrdiff_t Sensor_UpdateHead = 0x4156415441575540;
    inline constexpr std::ptrdiff_t SimPF_Aura_bytes = 0x179;
    inline constexpr std::ptrdiff_t SimPF_Aura_fingerprint = 0x1A7EC684;
    inline constexpr std::ptrdiff_t SimPF_Collect_bytes = 0x87;
    inline constexpr std::ptrdiff_t SimPF_Collect_count = 0x344;
    inline constexpr std::ptrdiff_t SimPF_Collect_data = 0x338;
    inline constexpr std::ptrdiff_t SimPF_Collect_fingerprint = 0xE6B7C08F;
    inline constexpr std::ptrdiff_t SimPF_Fleet_CombatSpan = 0x7E8;
    inline constexpr std::ptrdiff_t SimPF_Fleet_OrderCount = 0x1224;
    inline constexpr std::ptrdiff_t SimPF_Fleet_bytes = 0x2BF;
    inline constexpr std::ptrdiff_t SimPF_Fleet_fingerprint = 0x65B208C5;
    inline constexpr std::ptrdiff_t SimPF_Planet_bytes = 0x11B;
    inline constexpr std::ptrdiff_t SimPF_Planet_count = 0x4C;
    inline constexpr std::ptrdiff_t SimPF_Planet_data = 0x40;
    inline constexpr std::ptrdiff_t SimPF_Planet_fingerprint = 0x26238BC2;
    inline constexpr std::ptrdiff_t SimPF_Planet_firstQueueCount = 0x59C;
    inline constexpr std::ptrdiff_t SimPF_Planet_secondQueueCount = 0x6CC;
    inline constexpr std::ptrdiff_t SimPF_Post_bytes = 0x532;
    inline constexpr std::ptrdiff_t SimPF_Post_fingerprint = 0xAB4C188;
    inline constexpr std::ptrdiff_t SimPF_Ship_bytes = 0xF0;
    inline constexpr std::ptrdiff_t SimPF_Ship_craftCount = 0x7C;
    inline constexpr std::ptrdiff_t SimPF_Ship_fingerprint = 0xE21BB6D;
    inline constexpr std::ptrdiff_t SimPF_Ship_idCount = 0x344;
    inline constexpr std::ptrdiff_t SimPF_Ship_ids = 0x338;
    inline constexpr std::ptrdiff_t SimPF_Ship_sectionCount = 0xA7C;
    inline constexpr std::ptrdiff_t SimPF_Ship_sections = 0xA70;
    inline constexpr std::ptrdiff_t SlotAux_any = 0xB;
    inline constexpr std::ptrdiff_t SlotAux_bytes = 0x11B1;
    inline constexpr std::ptrdiff_t SlotAux_count = 0x74;
    inline constexpr std::ptrdiff_t SlotAux_db_home = 0xF0;
    inline constexpr std::ptrdiff_t SlotAux_family = 0x7F0;
    inline constexpr std::ptrdiff_t SlotAux_fingerprint = 0x2C8B0B68;
    inline constexpr std::ptrdiff_t SlotAux_initial = 0x90;
    inline constexpr std::ptrdiff_t SlotAux_kind = 0xEC;
    inline constexpr std::ptrdiff_t SlotAux_rows = 0x68;
    inline constexpr std::ptrdiff_t SlotAux_size = 0x228;
    inline constexpr std::ptrdiff_t SpeciesScratch_Borrow_bytes = 0xC3;
    inline constexpr std::ptrdiff_t SpeciesScratch_Borrow_fingerprint = 0xA9A2978C;
    inline constexpr std::ptrdiff_t SpeciesScratch_Enumerate_bytes = 0x111;
    inline constexpr std::ptrdiff_t SpeciesScratch_Enumerate_fingerprint = 0x2AC5FF84;
    inline constexpr std::ptrdiff_t SpeciesScratch_Eval_bytes = 0x30A;
    inline constexpr std::ptrdiff_t SpeciesScratch_Eval_fingerprint = 0x8776F49D;
    inline constexpr std::ptrdiff_t SpeciesScratch_Reserve_bytes = 0x87;
    inline constexpr std::ptrdiff_t SpeciesScratch_Reserve_fingerprint = 0x876B222;
    inline constexpr std::ptrdiff_t SpeciesScratch_Return_bytes = 0x1AD;
    inline constexpr std::ptrdiff_t SpeciesScratch_Return_fingerprint = 0x27EDBAC;
    inline constexpr std::ptrdiff_t SpeciesScratch_callBytes = 0x5;
    inline constexpr std::ptrdiff_t SpeciesScratch_capacity = 0x10;
    inline constexpr std::ptrdiff_t SpeciesScratch_childBytes = 0x6;
    inline constexpr std::ptrdiff_t SpeciesScratch_count = 0x14;
    inline constexpr std::ptrdiff_t SpeciesScratch_data = 0x8;
    inline constexpr std::ptrdiff_t SpeciesScratch_header = 0x18;
    inline constexpr std::ptrdiff_t SpeciesScratch_joinBytes = 0x7;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_capacity = 0x20;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_object = 0x8;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slot_size = 0x10;
    inline constexpr std::ptrdiff_t TPdxRefDatabase_slots = 0x18;
    inline constexpr std::ptrdiff_t TPdxRef_index_mask = 0xFFFFFF;
    inline constexpr std::ptrdiff_t TurretAsset_nodes = 0x168;
    inline constexpr std::ptrdiff_t TurretBones_clip = 0x48;
    inline constexpr std::ptrdiff_t TurretBones_mixed = 0xB8;
    inline constexpr std::ptrdiff_t TurretBones_pose = 0x10;
    inline constexpr std::ptrdiff_t TurretComponents_count = 0x64;
    inline constexpr std::ptrdiff_t TurretComponents_list = 0x58;
    inline constexpr std::ptrdiff_t TurretEffects_charging = 0x150;
    inline constexpr std::ptrdiff_t TurretEffects_stateA = 0xBC;
    inline constexpr std::ptrdiff_t TurretEffects_stateB = 0xC4;
    inline constexpr std::ptrdiff_t TurretEffects_stateC = 0xCC;
    inline constexpr std::ptrdiff_t TurretEntity_fading = 0x124;
    inline constexpr std::ptrdiff_t TurretEntity_follows = 0x15B;
    inline constexpr std::ptrdiff_t TurretEntity_how = 0xE4;
    inline constexpr std::ptrdiff_t TurretEntity_left = 0x118;
    inline constexpr std::ptrdiff_t TurretEntity_list = 0xF0;
    inline constexpr std::ptrdiff_t TurretEntity_node = 0xE0;
    inline constexpr std::ptrdiff_t TurretNode_bone = 0x70;
    inline constexpr std::ptrdiff_t TurretPart_angle = 0x90;
    inline constexpr std::ptrdiff_t TurretPart_effect = 0x88;
    inline constexpr std::ptrdiff_t TurretPart_entity = 0x38;
    inline constexpr std::ptrdiff_t TurretPart_entityIndex = 0x2C;
    inline constexpr std::ptrdiff_t TurretPart_second = 0x40;
    inline constexpr std::ptrdiff_t TurretPart_section = 0x24;
    inline constexpr std::ptrdiff_t TurretPart_ship = 0x10;
    inline constexpr std::ptrdiff_t TurretPart_shots = 0x20;
    inline constexpr std::ptrdiff_t TurretPart_side = 0x34;
    inline constexpr std::ptrdiff_t TurretPart_size = 0xA8;
    inline constexpr std::ptrdiff_t TurretPart_weapon = 0x28;
    inline constexpr std::ptrdiff_t TurretReference_id = 0x14;
    inline constexpr std::ptrdiff_t TurretReference_type = 0x10;
    inline constexpr std::ptrdiff_t TurretSection_entities = 0x40;
    inline constexpr std::ptrdiff_t TurretSection_entityCount = 0x4C;
    inline constexpr std::ptrdiff_t TurretSection_partCount = 0x34;
    inline constexpr std::ptrdiff_t TurretSection_parts = 0x28;
    inline constexpr std::ptrdiff_t TurretSection_size = 0x58;
    inline constexpr std::ptrdiff_t TurretSlot_angle = 0x78;
    inline constexpr std::ptrdiff_t TurretSlot_type = 0x38;
    inline constexpr std::ptrdiff_t TurretState_entity = 0x8;
    inline constexpr std::ptrdiff_t TurretState_next = 0x28;
    inline constexpr std::ptrdiff_t TurretState_sectionCount = 0x24;
    inline constexpr std::ptrdiff_t TurretState_sections = 0x18;
    inline constexpr std::ptrdiff_t TurretTarget_graphics = 0xFEC;
    inline constexpr std::ptrdiff_t TurretTarget_kind = 0x8;
    inline constexpr std::ptrdiff_t TurretWeapon_charge = 0x38;
    inline constexpr std::ptrdiff_t TurretWeapon_fixed = 0xC0;
    inline constexpr std::ptrdiff_t TurretWeapon_id = 0x48;
    inline constexpr std::ptrdiff_t TurretWeapon_shots = 0x4C;
    inline constexpr std::ptrdiff_t TurretWeapon_slot = 0x58;
    inline constexpr std::ptrdiff_t TurretWeapon_target = 0x8;
    inline constexpr std::ptrdiff_t TurretWeapon_template = 0x50;
    inline constexpr std::ptrdiff_t Turret_Aim_bytes = 0x1B4;
    inline constexpr std::ptrdiff_t Turret_Aim_fingerprint = 0x531E227F;
    inline constexpr std::ptrdiff_t Turret_Components_bytes = 0xF3;
    inline constexpr std::ptrdiff_t Turret_Components_fingerprint = 0x702B9792;
    inline constexpr std::ptrdiff_t Turret_Culture_bytes = 0x33;
    inline constexpr std::ptrdiff_t Turret_Culture_fingerprint = 0x4C005154;
    inline constexpr std::ptrdiff_t Turret_EffectOf_bytes = 0xCB;
    inline constexpr std::ptrdiff_t Turret_EffectOf_fingerprint = 0x18165B55;
    inline constexpr std::ptrdiff_t Turret_Effects_bytes = 0x27;
    inline constexpr std::ptrdiff_t Turret_Effects_fingerprint = 0x2492D6E6;
    inline constexpr std::ptrdiff_t Turret_EntityDtor_bytes = 0x8F5;
    inline constexpr std::ptrdiff_t Turret_EntityDtor_fingerprint = 0x72FFA82C;
    inline constexpr std::ptrdiff_t Turret_Lists_bytes = 0x194;
    inline constexpr std::ptrdiff_t Turret_Lists_fingerprint = 0xBE8A504F;
    inline constexpr std::ptrdiff_t Turret_MakeEntity_bytes = 0x19C;
    inline constexpr std::ptrdiff_t Turret_MakeEntity_fingerprint = 0xF0D3BC04;
    inline constexpr std::ptrdiff_t Turret_Muzzle_bytes = 0x1F8;
    inline constexpr std::ptrdiff_t Turret_Muzzle_fingerprint = 0x4DEFB3EE;
    inline constexpr std::ptrdiff_t Turret_One_bytes = 0xA4B;
    inline constexpr std::ptrdiff_t Turret_One_fingerprint = 0x19620160;
    inline constexpr std::ptrdiff_t Turret_Pick_bytes = 0x1EE;
    inline constexpr std::ptrdiff_t Turret_Pick_fingerprint = 0xDE6749FE;
    inline constexpr std::ptrdiff_t Turret_Rotate_bytes = 0x16D;
    inline constexpr std::ptrdiff_t Turret_Rotate_fingerprint = 0xFAD5DAE9;
    inline constexpr std::ptrdiff_t Turret_SetActive_bytes = 0xF7;
    inline constexpr std::ptrdiff_t Turret_SetActive_fingerprint = 0x980593B0;
    inline constexpr std::ptrdiff_t Turret_SetConstants_bytes = 0x89;
    inline constexpr std::ptrdiff_t Turret_SetConstants_fingerprint = 0x171265BE;
    inline constexpr std::ptrdiff_t Turret_SetState_bytes = 0x46;
    inline constexpr std::ptrdiff_t Turret_SetState_fingerprint = 0x6F6E31FF;
    inline constexpr std::ptrdiff_t Turret_SetTextureSlot_bytes = 0x6F;
    inline constexpr std::ptrdiff_t Turret_SetTextureSlot_fingerprint = 0x5912EC5E;
    inline constexpr std::ptrdiff_t Turret_SetTextures_bytes = 0xAC;
    inline constexpr std::ptrdiff_t Turret_SetTextures_fingerprint = 0xDE8F1640;
    inline constexpr std::ptrdiff_t Turret_SpotPosition_bytes = 0x109;
    inline constexpr std::ptrdiff_t Turret_SpotPosition_fingerprint = 0xC4BBB67F;
    inline constexpr std::ptrdiff_t Turret_Spot_bytes = 0xD1;
    inline constexpr std::ptrdiff_t Turret_Spot_fingerprint = 0x25BBB733;
    inline constexpr std::ptrdiff_t Turret_States_bytes = 0x34;
    inline constexpr std::ptrdiff_t Turret_States_fingerprint = 0xC595A4FB;
    inline constexpr std::ptrdiff_t Turret_SubEntityUpdate_bytes = 0x1312;
    inline constexpr std::ptrdiff_t Turret_SubEntityUpdate_fingerprint = 0x93EB3CAC;
    inline constexpr std::ptrdiff_t Turret_Target_bytes = 0x48;
    inline constexpr std::ptrdiff_t Turret_Target_fingerprint = 0x36E43C07;
    inline constexpr std::ptrdiff_t Turret_Tree_bytes = 0x628;
    inline constexpr std::ptrdiff_t Turret_Tree_fingerprint = 0x7AE17F06;
    inline constexpr std::ptrdiff_t Turret_vtEffectsValid = 0x1;
    inline constexpr std::ptrdiff_t Turret_vtSpotKey = 0x2;
    inline constexpr std::ptrdiff_t Turret_vtTargetThere = 0xE;
    inline constexpr std::ptrdiff_t Turret_vtTargetValid = 0xF;
    inline constexpr std::ptrdiff_t ViewBuffer_arraySize = 0x18;
    inline constexpr std::ptrdiff_t ViewBuffer_arrays = 0x3;
    inline constexpr std::ptrdiff_t ViewBuffer_count = 0x54;
    inline constexpr std::ptrdiff_t ViewBuffer_current = 0x48;
    inline constexpr std::ptrdiff_t ViewBuffer_dynamic = 0x58;
    inline constexpr std::ptrdiff_t ViewBuffer_frame = 0x60;
    inline constexpr std::ptrdiff_t ViewBuffer_size = 0x70;
    inline constexpr std::ptrdiff_t ViewBuffer_stride = 0x50;
    inline constexpr std::ptrdiff_t ViewCallback_destroy = 0x20;
    inline constexpr std::ptrdiff_t ViewCallback_function = 0x8;
    inline constexpr std::ptrdiff_t ViewCallback_pointer = 0x40;
    inline constexpr std::ptrdiff_t ViewCallback_size = 0x48;
    inline constexpr std::ptrdiff_t ViewContext_d3d = 0x2A0;
    inline constexpr std::ptrdiff_t ViewContext_frame = 0x18;
    inline constexpr std::ptrdiff_t ViewCraft_id = 0x74;
    inline constexpr std::ptrdiff_t ViewCraft_trail = 0x110;
    inline constexpr std::ptrdiff_t ViewCraft_vertexCount = 0x80;
    inline constexpr std::ptrdiff_t ViewCraft_vertexStride = 0x14;
    inline constexpr std::ptrdiff_t ViewCrafts_count = 0x1C;
    inline constexpr std::ptrdiff_t ViewCrafts_list = 0x10;
    inline constexpr std::ptrdiff_t ViewInstances_count = 0x1C;
    inline constexpr std::ptrdiff_t ViewInstances_data = 0x10;
    inline constexpr std::ptrdiff_t ViewMeshAsset_callbacks = 0x160;
    inline constexpr std::ptrdiff_t ViewRefDatabase_count = 0x20;
    inline constexpr std::ptrdiff_t ViewRefDatabase_entries = 0x18;
    inline constexpr std::ptrdiff_t ViewRefDatabase_entrySize = 0x10;
    inline constexpr std::ptrdiff_t ViewRefDatabase_object = 0x8;
    inline constexpr std::ptrdiff_t ViewRegistry_array = 0x78;
    inline constexpr std::ptrdiff_t ViewRegistry_owner = 0xE8;
    inline constexpr std::ptrdiff_t ViewRenderer_context = 0x10;
    inline constexpr std::ptrdiff_t ViewTrail_buffer = 0xA20;
    inline constexpr std::ptrdiff_t ViewTrail_count = 0xA14;
    inline constexpr std::ptrdiff_t ViewTrail_topology = 0x4;
    inline constexpr std::ptrdiff_t ViewTrail_vertices = 0x14;
    inline constexpr std::ptrdiff_t View_ArrayRemove_bytes = 0x91;
    inline constexpr std::ptrdiff_t View_ArrayRemove_fingerprint = 0xBA652832;
    inline constexpr std::ptrdiff_t View_BufferUpload_bytes = 0x258;
    inline constexpr std::ptrdiff_t View_BufferUpload_fingerprint = 0xDD958BBE;
    inline constexpr std::ptrdiff_t View_CallbackMove_bytes = 0x7E;
    inline constexpr std::ptrdiff_t View_CallbackMove_fingerprint = 0x2A13312B;
    inline constexpr std::ptrdiff_t View_CraftAdd_bytes = 0x14F;
    inline constexpr std::ptrdiff_t View_CraftAdd_fingerprint = 0xE7D87784;
    inline constexpr std::ptrdiff_t View_CraftCtor_bytes = 0x2C2;
    inline constexpr std::ptrdiff_t View_CraftCtor_fingerprint = 0x66F414E8;
    inline constexpr std::ptrdiff_t View_CraftDtor_bytes = 0xC3;
    inline constexpr std::ptrdiff_t View_CraftDtor_fingerprint = 0x6552E003;
    inline constexpr std::ptrdiff_t View_CraftFind_bytes = 0xA5;
    inline constexpr std::ptrdiff_t View_CraftFind_fingerprint = 0xEDB8AE;
    inline constexpr std::ptrdiff_t View_CraftFrame_bytes = 0x4E9;
    inline constexpr std::ptrdiff_t View_CraftFrame_fingerprint = 0x24319320;
    inline constexpr std::ptrdiff_t View_CraftReturned_bytes = 0x130;
    inline constexpr std::ptrdiff_t View_CraftReturned_fingerprint = 0x660ED82B;
    inline constexpr std::ptrdiff_t View_CraftUpdate_bytes = 0x2CB;
    inline constexpr std::ptrdiff_t View_CraftUpdate_fingerprint = 0x816226EC;
    inline constexpr std::ptrdiff_t View_DrawVertices_bytes = 0x34;
    inline constexpr std::ptrdiff_t View_DrawVertices_fingerprint = 0xFF816ADB;
    inline constexpr std::ptrdiff_t View_FreeVertexBuffer_bytes = 0xAD;
    inline constexpr std::ptrdiff_t View_FreeVertexBuffer_fingerprint = 0xD713F983;
    inline constexpr std::ptrdiff_t View_InstanceKill_bytes = 0xFB;
    inline constexpr std::ptrdiff_t View_InstanceKill_fingerprint = 0x63B5E0D3;
    inline constexpr std::ptrdiff_t View_MakeVertexBuffer_bytes = 0x1D0;
    inline constexpr std::ptrdiff_t View_MakeVertexBuffer_fingerprint = 0xD29B49E9;
    inline constexpr std::ptrdiff_t View_MapTeardown_bytes = 0xD8B;
    inline constexpr std::ptrdiff_t View_MapTeardown_fingerprint = 0xCF98353C;
    inline constexpr std::ptrdiff_t View_MeshAssetDtor_bytes = 0x1BC;
    inline constexpr std::ptrdiff_t View_MeshAssetDtor_fingerprint = 0x8A68D7A3;
    inline constexpr std::ptrdiff_t View_MeshDrop_bytes = 0x135;
    inline constexpr std::ptrdiff_t View_MeshDrop_fingerprint = 0x3F32A082;
    inline constexpr std::ptrdiff_t View_ParticleDtor_bytes = 0x54;
    inline constexpr std::ptrdiff_t View_ParticleDtor_fingerprint = 0x201475AA;
    inline constexpr std::ptrdiff_t View_SetTopology_bytes = 0x43;
    inline constexpr std::ptrdiff_t View_SetTopology_fingerprint = 0x4C204FEA;
    inline constexpr std::ptrdiff_t View_SetVertexBuffers_bytes = 0x10A;
    inline constexpr std::ptrdiff_t View_SetVertexBuffers_fingerprint = 0x9F7104F3;
    inline constexpr std::ptrdiff_t View_ShipsClear_bytes = 0x149;
    inline constexpr std::ptrdiff_t View_ShipsClear_fingerprint = 0xCF6B4650;
    inline constexpr std::ptrdiff_t View_ShipsSync_bytes = 0x33E;
    inline constexpr std::ptrdiff_t View_ShipsSync_fingerprint = 0x85729A6;
    inline constexpr std::ptrdiff_t View_TrailDraw_bytes = 0x157;
    inline constexpr std::ptrdiff_t View_TrailDraw_fingerprint = 0x3941B1A0;
    inline constexpr std::ptrdiff_t View_TrailUpdate_bytes = 0x263;
    inline constexpr std::ptrdiff_t View_TrailUpdate_fingerprint = 0xDD76D7FD;
}  // namespace rt

namespace vt {
    inline constexpr uintptr_t AutoBuild_andTable = 0x2534830;
    inline constexpr uintptr_t AutoBuild_techTable = 0x2750D10;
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
    inline constexpr int Craft_getModifier = 18;
}  // namespace vt

namespace fn {
    inline constexpr uintptr_t Application_Update = 0x1C0FE90;
    inline constexpr uintptr_t AuraFleet_Allied = 0x7E9D20;
    inline constexpr uintptr_t AuraFleet_Body = 0xEB4910;
    inline constexpr uintptr_t AuraFleet_Controller = 0xDC4260;
    inline constexpr uintptr_t AuraFleet_Hostile = 0x7D4460;
    inline constexpr uintptr_t AuraFleet_Run = 0xEB5CA0;
    inline constexpr uintptr_t AuraFleet_Update = 0xEB37B0;
    inline constexpr uintptr_t AuraFleet_Worker = 0xEB7600;
    inline constexpr uintptr_t AutoBuild_actual = 0x1B0E8F0;
    inline constexpr uintptr_t AutoBuild_maskAny = 0x16E390;
    inline constexpr uintptr_t AutoBuild_maskCountry = 0x41F390;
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
    inline constexpr uintptr_t CCanBuyOnMarketTrigger_ActualEvaluate = 0x1B7B200;
    inline constexpr uintptr_t CColony_CalculateModifier = 0xED3F00;
    inline constexpr uintptr_t CColony_InvalidateModifier = 0xED35F0;
    inline constexpr uintptr_t CColony_MicroUpdateCachedValues = 0xEFEBE0;
    inline constexpr uintptr_t CColony_MonthlyUpdateSerial = 0xEEB840;
    inline constexpr uintptr_t CContextTrigger_Evaluate = 0x1AFF860;
    inline constexpr uintptr_t CCountry_BypassDistance = 0x83C920;
    inline constexpr uintptr_t CCountry_CalcOurOpinionOfOther = 0x7D7010;
    inline constexpr uintptr_t CCountry_GetLatestShipDesign = 0x7E0A30;
    inline constexpr uintptr_t CCountry_HasCrisisPerk = 0x8043A0;
    inline constexpr uintptr_t CCountry_UpdateBorderDistancePair = 0x76BA20;
    inline constexpr uintptr_t CCountry_UpdateFleetsInSensorRange = 0x7E5D90;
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
    inline constexpr uintptr_t CGameRules_CanForceSeeFleetsInSystem = 0x642AD0;
    inline constexpr uintptr_t CGameRules_EvaluateWithCountryAsThis = 0x629840;
    inline constexpr uintptr_t CGameRules_Lookup = 0x64BB90;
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
    inline constexpr uintptr_t CHasCivicTrigger_ActualEvaluate = 0x1B63290;
    inline constexpr uintptr_t CHasCrisisPerkTrigger_ActualEvaluate = 0x1BE24F0;
    inline constexpr uintptr_t CHasFlagTrigger_ActualEvaluate = 0x1B108C0;
    inline constexpr uintptr_t CHasValidCivicTrigger_ActualEvaluate = 0x1B64780;
    inline constexpr uintptr_t CInGameIdler_IsRenderNeeded = 0xA44970;
    inline constexpr uintptr_t CInGameIdler_SaveGame = 0xA43E20;
    inline constexpr uintptr_t CInGameIdler_Select = 0xA33670;
    inline constexpr uintptr_t CInGameIdler_SetGameSpeed = 0xA44830;
    inline constexpr uintptr_t CInGameIdler_SetPaused = 0xA44F20;
    inline constexpr uintptr_t CInGameIdler_Update = 0xA388C0;
    inline constexpr uintptr_t CIsCountryTypeTrigger_ActualEvaluate = 0x1B400A0;
    inline constexpr uintptr_t CIsInsideStormTrigger_ActualEvaluate = 0x1B750B0;
    inline constexpr uintptr_t CMarket_IsValidResource = 0xA0ACF0;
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
    inline constexpr uintptr_t CPdxSignalQueue_Notify = 0x1D062A0;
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
    inline constexpr uintptr_t CombatTargets_AddTasks = 0xBB9E40;
    inline constexpr uintptr_t CombatTargets_Build = 0xBB60B0;
    inline constexpr uintptr_t CombatTargets_Run = 0xBB9AB0;
    inline constexpr uintptr_t CountryBypass_Cost = 0x854040;
    inline constexpr uintptr_t CountryBypass_Emplace = 0x852000;
    inline constexpr uintptr_t CountryBypass_Finish = 0x84D920;
    inline constexpr uintptr_t CountryBypass_Search = 0x841CF0;
    inline constexpr uintptr_t CountryBypass_ValidateEdge = 0x84DF90;
    inline constexpr uintptr_t Diplomacy_CalcBorderDistanceBetween = 0xBC5940;
    inline constexpr uintptr_t Flame_Event = 0x10BE9F0;
    inline constexpr uintptr_t Flame_New = 0x1C69BC0;
    inline constexpr uintptr_t Flame_Step = 0x1E8FC00;
    inline constexpr uintptr_t Flame_StepAll = 0x1E93D20;
    inline constexpr uintptr_t Flame_StepSome = 0x1E90AA0;
    inline constexpr uintptr_t FleetBypass_Finish = 0xF89740;
    inline constexpr uintptr_t FleetBypass_Search = 0xF83CF0;
    inline constexpr uintptr_t Flight_DrawFlame = 0x1C492B0;
    inline constexpr uintptr_t Flight_DrawMesh = 0x1C450A0;
    inline constexpr uintptr_t Flight_Join = 0x10BF6B0;
    inline constexpr uintptr_t Flight_PictureRate = 0xA45AA0;
    inline constexpr uintptr_t Flight_SetRate = 0x10C9740;
    inline constexpr uintptr_t Flight_TreeAdd = 0x10C0340;
    inline constexpr uintptr_t Galaxy_GuiGet = 0x1DDDAD0;
    inline constexpr uintptr_t Galaxy_branchFn = 0xFD35A0;
    inline constexpr uintptr_t Galaxy_draw = 0x1EB5870;
    inline constexpr uintptr_t Galaxy_drawIndexed = 0x1EB58B0;
    inline constexpr uintptr_t Galaxy_drawInstanced = 0x1EB58F0;
    inline constexpr uintptr_t Galaxy_fleetUpdate = 0x178C640;
    inline constexpr uintptr_t Galaxy_instancedDispatch = 0x1EAA9D0;
    inline constexpr uintptr_t Galaxy_panelIp = 0x1E38A10;
    inline constexpr uintptr_t Galaxy_portraitAIp = 0x14FFFC0;
    inline constexpr uintptr_t Galaxy_portraitBIp = 0x15002B0;
    inline constexpr uintptr_t Galaxy_postCameraIp = 0x177AB50;
    inline constexpr uintptr_t Galaxy_present = 0x1EB5520;
    inline constexpr uintptr_t Galaxy_primIp = 0x1E1EF60;
    inline constexpr uintptr_t Galaxy_rootUpdate = 0x1797B30;
    inline constexpr uintptr_t Galaxy_showFn = 0xFD36D0;
    inline constexpr uintptr_t Galaxy_stormUpdate = 0x17AAD80;
    inline constexpr uintptr_t Galaxy_textPrimIp = 0x1E528F0;
    inline constexpr uintptr_t Galaxy_updateRva = 0x1066A30;
    inline constexpr uintptr_t Gate_Append = 0x21D6C0;
    inline constexpr uintptr_t Gate_Collect = 0xC09A80;
    inline constexpr uintptr_t GetDynamicFlag = 0xB06B00;
    inline constexpr uintptr_t Gui_Update = 0x1DCF320;
    inline constexpr uintptr_t Market_ZeroMask = 0x16E390;
    inline constexpr uintptr_t Mesh_BindConstants = 0x1EB7FE0;
    inline constexpr uintptr_t Mesh_Context = 0x1EB3180;
    inline constexpr uintptr_t Mesh_MakePixelShader = 0x1EB6C70;
    inline constexpr uintptr_t Mesh_MakeVertexShader = 0x1EB6AA0;
    inline constexpr uintptr_t Mesh_Pass = 0x1C45740;
    inline constexpr uintptr_t Mesh_ReloadEffects = 0x1EA5230;
    inline constexpr uintptr_t Mesh_SetBlend = 0x1EB8280;
    inline constexpr uintptr_t Mesh_SetDepth = 0x1EB8400;
    inline constexpr uintptr_t Mesh_SetIndexBuffer = 0x1EB7C80;
    inline constexpr uintptr_t Mesh_SetProgram = 0x1EB5F70;
    inline constexpr uintptr_t Mesh_SetRaster = 0x1EB85C0;
    inline constexpr uintptr_t Mesh_SetTextures = 0x1EB98D0;
    inline constexpr uintptr_t Mesh_Upload = 0x1EB7E70;
    inline constexpr uintptr_t Micro_Craft = 0x72FFD0;
    inline constexpr uintptr_t Micro_CraftLimit = 0xBC3E40;
    inline constexpr uintptr_t Micro_Destroy = 0x2EF350;
    inline constexpr uintptr_t Micro_Find = 0x352670;
    inline constexpr uintptr_t Micro_GetModifier = 0x1CADC0;
    inline constexpr uintptr_t Micro_Insert = 0x364800;
    inline constexpr uintptr_t Micro_Move = 0x34F7A0;
    inline constexpr uintptr_t Micro_SwapArray = 0x16B5D0;
    inline constexpr uintptr_t ModifierIdLookup_PairedValue = 0xE49A80;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate = 0xF6F850;
    inline constexpr uintptr_t NFleetUtil_CanAffordUpgrade = 0xF9B510;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs = 0xC37D30;
    inline constexpr uintptr_t Particle_Append = 0x1C4B200;
    inline constexpr uintptr_t Particle_Check = 0x1C4B120;
    inline constexpr uintptr_t Particle_Collect = 0x1E96640;
    inline constexpr uintptr_t Particle_DrawList = 0x1C4B4D0;
    inline constexpr uintptr_t Particle_EntityUpdate = 0x10C3100;
    inline constexpr uintptr_t Particle_Flush = 0x1C4AD90;
    inline constexpr uintptr_t Particle_MatrixScale = 0x10D8860;
    inline constexpr uintptr_t Particle_SubEntityUpdate = 0x10C1B50;
    inline constexpr uintptr_t Research_Nation = 0x814D60;
    inline constexpr uintptr_t Research_Upgrade = 0x815310;
    inline constexpr uintptr_t Sensor_ParallelFor = 0x349D80;
    inline constexpr uintptr_t SlotAux_Pick = 0xE5FA30;
    inline constexpr uintptr_t SpeciesScratch_Borrow = 0x1AFA970;
    inline constexpr uintptr_t SpeciesScratch_Enumerate = 0x19A4490;
    inline constexpr uintptr_t SpeciesScratch_Eval = 0x1AA9570;
    inline constexpr uintptr_t SpeciesScratch_Reserve = 0x28D7F0;
    inline constexpr uintptr_t SpeciesScratch_Return = 0x298780;
    inline constexpr uintptr_t Turret_Aim = 0x152DB30;
    inline constexpr uintptr_t Turret_MakeEntity = 0x152D890;
    inline constexpr uintptr_t Turret_Pick = 0x10CA6E0;
    inline constexpr uintptr_t Turret_SetActive = 0x10CAE30;
    inline constexpr uintptr_t Turret_SetState = 0x10C9040;
    inline constexpr uintptr_t Turret_SetTextureSlot = 0x10C96D0;
    inline constexpr uintptr_t Turret_SetTextures = 0x10C9620;
    inline constexpr uintptr_t UpdateAIParallel = 0xC9A3A0;
    inline constexpr uintptr_t View_ArrayRemove = 0x496620;
    inline constexpr uintptr_t View_BufferUpload = 0x1EB7120;
    inline constexpr uintptr_t View_CraftAdd = 0x11C5780;
    inline constexpr uintptr_t View_CraftCtor = 0x11C3EC0;
    inline constexpr uintptr_t View_CraftDtor = 0x11C4190;
    inline constexpr uintptr_t View_CraftFind = 0x11C5A00;
    inline constexpr uintptr_t View_CraftFrame = 0x11C4850;
    inline constexpr uintptr_t View_CraftReturned = 0x11C58D0;
    inline constexpr uintptr_t View_CraftUpdate = 0x11C5350;
    inline constexpr uintptr_t View_FreeVertexBuffer = 0x1EB7070;
    inline constexpr uintptr_t View_InstanceKill = 0x1E96200;
    inline constexpr uintptr_t View_MakeVertexBuffer = 0x1EB6EA0;
    inline constexpr uintptr_t View_MapTeardown = 0x107DCF0;
    inline constexpr uintptr_t View_MeshAssetDtor = 0x1C2E7A0;
    inline constexpr uintptr_t View_MeshDrop = 0x1C32CD0;
    inline constexpr uintptr_t View_ParticleDtor = 0x1C491D0;
    inline constexpr uintptr_t View_SetTopology = 0x1EB5770;
    inline constexpr uintptr_t View_SetVertexBuffers = 0x1EB76B0;
    inline constexpr uintptr_t View_ShipsClear = 0x10B5D30;
    inline constexpr uintptr_t View_TrailDraw = 0x11C5620;
    inline constexpr uintptr_t View_TrailUpdate = 0x11C5D50;
}  // namespace fn

namespace site {
    inline constexpr uintptr_t AuraFleet_AlliedCall = 0xEB5092;
    inline constexpr uintptr_t AuraFleet_ControllerCall = 0xEB4F60;
    inline constexpr uintptr_t AuraFleet_HostileCall = 0xEB4F72;
    inline constexpr uintptr_t AuraFleet_RunCall = 0xEB3AB4;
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
    inline constexpr uintptr_t CGameIdler_UpdateCall = 0x3D0766;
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
    inline constexpr uintptr_t CombatTargets_Micro = 0x2EFC78;
    inline constexpr uintptr_t CombatTargets_NotifyAll = 0xBBA048;
    inline constexpr uintptr_t CombatTargets_NotifyOne = 0xBBA056;
    inline constexpr uintptr_t CombatTargets_Parallel = 0xBB712A;
    inline constexpr uintptr_t CombatTargets_Publish = 0xBB9C67;
    inline constexpr uintptr_t CombatTargets_Wait = 0xBB9D32;
    inline constexpr uintptr_t CountryBypass_Connected = 0x84E097;
    inline constexpr uintptr_t CountryBypass_Materialize = 0x84271F;
    inline constexpr uintptr_t CountryBypass_SourceUsable = 0x84E0B7;
    inline constexpr uintptr_t CountryBypass_TargetUsable = 0x84E0D1;
    inline constexpr uintptr_t FleetBypass_Connected = 0xF89931;
    inline constexpr uintptr_t FleetBypass_Materialize = 0xF8470E;
    inline constexpr uintptr_t Galaxy_dustSite = 0x150F065;
    inline constexpr uintptr_t Galaxy_instancedReturn = 0x1EAAB05;
    inline constexpr uintptr_t Galaxy_nebulaSite = 0x150EE5E;
    inline constexpr uintptr_t Galaxy_pinSite = 0x12577A0;
    inline constexpr uintptr_t Galaxy_regionSite = 0x1257608;
    inline constexpr uintptr_t Galaxy_restoreSite = 0xFCC5EB;
    inline constexpr uintptr_t Galaxy_skySite = 0xFCC7F0;
    inline constexpr uintptr_t Galaxy_stormSite = 0x16FC3ED;
    inline constexpr uintptr_t Galaxy_textSite = 0x1E30D63;
    inline constexpr uintptr_t Galaxy_updateSite = 0xA39337;
    inline constexpr uintptr_t Galaxy_waySite = 0x1508CDA;
    inline constexpr uintptr_t Gate_CopyRow = 0xC09B33;
    inline constexpr uintptr_t Gate_CountryRows = 0x842152;
    inline constexpr uintptr_t Market_Evaluate = 0x629A0B;
    inline constexpr uintptr_t Market_Lookup = 0x6299F4;
    inline constexpr uintptr_t Market_Ordinary = 0x7E3F0C;
    inline constexpr uintptr_t Market_PerkTail = 0x1BE257E;
    inline constexpr uintptr_t Market_Power = 0x7E52E9;
    inline constexpr uintptr_t Market_Query = 0xA0AE75;
    inline constexpr uintptr_t Market_Resource = 0x1B7B260;
    inline constexpr uintptr_t Market_Upgrade = 0x815E46;
    inline constexpr uintptr_t Micro_ClearCall = 0x2EFB2B;
    inline constexpr uintptr_t Micro_CraftCall = 0xDBCF3F;
    inline constexpr uintptr_t Micro_FindCall = 0x2F0242;
    inline constexpr uintptr_t Micro_InsertCall = 0x2EFD9F;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_0 = 0xF6F80E;
    inline constexpr uintptr_t NColonyUpdate_DailyUpdatePopJobs_UpdatePopJobs_1 = 0xF6F836;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_0 = 0xF6FA39;
    inline constexpr uintptr_t NColonyUpdate_MonthlyUpdate_UpdatePopJobs_1 = 0xF6FA5E;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_0 = 0xC487CB;
    inline constexpr uintptr_t NPlanetJobs_AssignPopsToJobs_NodeUpdate_1 = 0xC487D4;
    inline constexpr uintptr_t NPlanetJobs_UpdatePopJobs_ColonyNodeUpdate = 0xC37DDD;
    inline constexpr uintptr_t ParallelFor_ChunkPoll = 0x2DB510;
    inline constexpr uintptr_t Research_Apply = 0x8150B3;
    inline constexpr uintptr_t Research_Dry = 0x814E9C;
    inline constexpr uintptr_t Research_Scan = 0x815E46;
    inline constexpr uintptr_t Sensor_Daily = 0x2FB782;
    inline constexpr uintptr_t Sensor_Evaluate = 0x642E5F;
    inline constexpr uintptr_t Sensor_Lookup = 0x642E47;
    inline constexpr uintptr_t Sensor_Rule = 0x7E5E5A;
    inline constexpr uintptr_t Sensor_Serial = 0x362DCD;
    inline constexpr uintptr_t Sensor_Worker = 0x39F078;
    inline constexpr uintptr_t SlotAux_Call = 0x7E46C5;
    inline constexpr uintptr_t SlotAux_Head = 0xE6027A;
    inline constexpr uintptr_t SlotAux_Keep = 0xE602FA;
    inline constexpr uintptr_t SpeciesScratch_ChildCall = 0x1AA96EA;
    inline constexpr uintptr_t SpeciesScratch_FillCall = 0x1AA95F1;
    inline constexpr uintptr_t SpeciesScratch_GrowCall = 0x1AA95C2;
    inline constexpr uintptr_t UpdateAIParallel_Poll = 0xC9AB25;
    inline constexpr uintptr_t View_ParticleDtor_Kill = 0x1C491ED;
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
    inline constexpr std::ptrdiff_t ship_design_implementation = 0x518;  // tok 0x454e persistent
    inline constexpr std::ptrdiff_t fleet = 0xA58;  // tok 0x2c7c u32
    inline constexpr std::ptrdiff_t hitpoints = 0xB00;  // tok 0x3a78 u64
}
}  // namespace ent

}  // namespace sdk
