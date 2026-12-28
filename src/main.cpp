// main.cpp - SKSE entry: load order of every install step, console commands, save and load
#include "PCH.h"
#include "SceneGate.h"
#include "YoungRace.h"
#include "Hooks.h"
#include "EpochRule.h"
#include "PPBHook.h"   // kPreLoadGame teardown: bind-rel cache + statue set
#include "PivFix.h"    // kPreLoadGame teardown: per-actor pivot state
#include "Tuning.h"    // ObjectHold::InitHeelFixDefault / ToggleHeelFix
#include "DeviceGesture.h"
#include "HoldPool.h"
#include "HiggsDropTag.h"
#include "OutfitGuard.h"   // Actor::HasOutfitItems guard — a hold-pool NPC is never re-issued her outfit (2026-09-06)
#include "Ini.h"           // PPB.ini [Features] — the FOMOD feature switches (2026-09-11)
#include "CapFix.h"    // CapFixConsole — the in-game hand-capsule editor
#include "CapsuleDescriptor.h"
#include "Natives.h"
#include "HoldGuard.h"
#include "PpbRestraintAPI.h"
#include "Restraint.h"
#include "PpbApi.h"     // public touch API: plugin-message listener + load teardown   // PPB_Native.SetStatuePose / SetHeelFix / ToggleHeelFix
#include "PushStep.h"   // PushStep::ClearOnLoad — v11.1b: drop the engine hand-travel anchors across a load
#include "PoseSmooth.h"
#include "Interop.h"   // Interop::AcquireHiggs — the PivFix grab gate's HIGGS handshake
#include "PerfSys.h"
#include "RayTel.h"    // RayTel — kPreLoadGame counter reset (the vtable patch itself lives in the EXE image)
#include "FsmpLink.h"   // SMP engine plugin-interface handshake (stage 1, 2026-07-11)   // PerfSys::RegisterHiggs / ClearOnLoad — the collision perf system
#include "Probe.h"     // Probe::DumpActorState — the `probe` console command
#include "Diag.h"      // Diag — the read-only perf/contact/census instrument (`perf` + `capdis`)
#include "DressGate.h"
#include "NpcFingerTest.h"  // NpcFinger — the `nfing` console command + kPreLoadGame teardown
#include "butt/HavokButt.h"
#include "lips/HavokLips.h"
#include "pelvis/HavokPelvis.h"
#include "tail/HavokTail.h"
#include "shlong/HavokShlong.h"
#include "OStrandsLink.h"
#include "RmTagPin.h"
#include "HandBox.h"
#include "RagFrame.h"   // RAGFRAME onset receipt — kPreLoadGame teardown
#include "DismemberGuard.h"  // DF/NGD ↔ PLANCK guard: death-grace ignore + head-clone exclusion (2026-07-26)
#include "FrameLanes.h"
#include "Orifice.h"    // Orifice::ClearOnLoad — restore every held bone ring before a load

#include <Windows.h>  // GetModuleHandleA — sibling-mod presence checks for the trace
#include "breast/Softbody.h"
#include "breast/OwnSkin.h"
#include "breast/SkinMesh.h"
#include "breast/PrivateWorld.h"
#include "PpbCheck.h"
#include "GameFile.h"
#include "SkelIniRule.h"
#include "PcwCheck.h"
#include "MtpProbe.h"
#include "LegSet.h"
#include "WcBody.h"
#include "RigWorld.h"
#include "TestSeq.h"
#include "HavokMeter.h"
#include "HopLog.h"
#include "WeaponSwing.h"
#include "AirMovers.h"
#include <cstdio>     // snprintf — the environment fingerprint line
#include <cstring>
#include <intrin.h>
#include <bit>
#include <cstdlib>    // strtoul — PPB_skeletons.txt npcCap FormID parse
#include <algorithm>  // std::find — npcName distinct-race collection
#include <fstream>    // PPB_skeletons.txt reader
#include <sstream>    // line tokenizer
#include <string>
#include <vector>     // npcName mapped-race list
#include <array>
#include <unordered_map>
#include <filesystem>
#include <system_error>

namespace logger = SKSE::log;

SKSEPluginInfo(
    .Version              = { 3, 0, 0 },
    .Name                 = "PPB",
    .Author               = "mad72",
    .StructCompatibility  = SKSE::StructCompatibility::Independent,
    .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary
)

// PPB.log lives in <Documents>\My Games\Skyrim VR\SKSE\ (same dir as every
// other C++ spdlog plugin). Identical setup to AIHands: one file sink,
// truncate-on-launch (a fresh log every run), info level, flush every line so
// nothing is lost on a CTD, [HH:MM:SS.mmm] [level] message pattern.
static void InitLogging()
{
    auto path = SKSE::log::log_directory();
    if (!path) {
        return;
    }
    *path /= "PPB.log";

    std::string kept;
    std::string shifted;
    {

        for (int i = 3; i >= 0; --i) {
            const std::filesystem::path from = path->parent_path() / fmt::format("PPB.log{}", i);
            const std::filesystem::path to   = path->parent_path() / fmt::format("PPB.log{}", i + 1);
            std::error_code             e1;
            if (!std::filesystem::exists(from, e1)) continue;
            std::error_code e2;
            std::filesystem::rename(from, to, e2);
            if (e2) {
                std::error_code e3;
                std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, e3);
                if (e3) shifted += fmt::format(" | PPB.log{} NOT kept as PPB.log{}: the rename failed ({}) and the copy failed ({})", i, i + 1,
                                               e2.message(), e3.message());
            }
        }
        std::error_code             ec;
        const std::filesystem::path log0 = path->parent_path() / "PPB.log0";
        if (!std::filesystem::exists(*path, ec))
            kept = ec ? fmt::format("the previous session's PPB.log was NOT kept as PPB.log0: it could not be looked at ({})", ec.message())
                      : std::string("the previous session's PPB.log was NOT kept as PPB.log0: there was none");
        else {
            const auto        bytes = std::filesystem::file_size(*path, ec);
            const std::string size  = ec ? std::string("its size not read") : fmt::format("{} bytes", bytes);
            std::error_code   ecRename;
            std::filesystem::rename(*path, log0, ecRename);
            if (!ecRename)
                kept = fmt::format("the previous session's PPB.log was kept as PPB.log0 ({})", size);
            else {
                std::error_code ecCopy;
                std::filesystem::copy_file(*path, log0, std::filesystem::copy_options::overwrite_existing, ecCopy);
                kept = !ecCopy ? fmt::format("the previous session's PPB.log was kept as PPB.log0 ({}) - by a copy: the rename failed ({})", size,
                                             ecRename.message())
                               : fmt::format("the previous session's PPB.log was NOT kept as PPB.log0: the rename failed ({}) and the copy "
                                             "failed ({})", ecRename.message(), ecCopy.message());
            }
        }
    }

    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
    auto log  = std::make_shared<spdlog::logger>("PPB", sink);
    log->set_level(spdlog::level::info);
    log->flush_on(spdlog::level::info);
    spdlog::set_default_logger(std::move(log));
    spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
    spdlog::info("{} | the last 5 sessions are kept: PPB.log0 (the previous) ... PPB.log4 (the oldest){}", kept, shifted);
}

// ── Console command: HeelFix (alias hf) ──────────────────────────────────────
// SkyrimVR's console has no cgf/CallGlobalFunction, so runtime toggles get REAL
// console commands instead (user rule 2026-07-02: in-game controls, never file
// edits). Standard technique: repurpose an unused vanilla console-command slot
// ("TestSeenData") — rewrite its name/help/executeFunction at kDataLoaded.
static bool HeelFixConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                               RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                               double&, std::uint32_t&)
{
    const bool on = ObjectHold::ToggleHeelFix();
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print(on ? "PPB: HEEL FIX ON - every heeled NPC's ragdoll is raised to match her body."
                          : "PPB: HEEL FIX OFF - ragdolls back at barefoot height.");
    logger::info("HeelFix toggled {} (console command)", on ? "ON" : "OFF");
    return true;
}

// Console command: CapFix — ALL in-game, no file (user rule). Click the NPC in the console, then:
//   capfix                       → print her current R-hand collision capsule (A, B, radius)
//   capfix ax ay az bx by bz r   → rewrite it NOW (body-local skyrim units); other driven NPCs follow.
static RE::SCRIPT_PARAMETER kCapFixParams[] = {
    { "ax", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "ay", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "az", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "bx", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "by", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "bz", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "r",  RE::SCRIPT_PARAM_TYPE::kFloat, true },
};

static bool CapFixConsoleExec(const RE::SCRIPT_PARAMETER* a_paramInfo, RE::SCRIPT_FUNCTION::ScriptData* a_scriptData,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR* a_containingObj, RE::Script* a_scriptObj,
                              RE::ScriptLocals* a_locals, double&, std::uint32_t& a_opcodeOffsetPtr)
{
    constexpr float kUnset = 3.0e8f;
    float ax = kUnset, ay = kUnset, az = kUnset, bx = kUnset, by = kUnset, bz = kUnset, r = kUnset;
    RE::Script::ParseParameters(a_paramInfo, a_scriptData, a_opcodeOffsetPtr, a_thisObj, a_containingObj,
                                a_scriptObj, a_locals, &ax, &ay, &az, &bx, &by, &bz, &r);
    const bool haveAll = (ax < 1.0e8f && ay < 1.0e8f && az < 1.0e8f &&
                          bx < 1.0e8f && by < 1.0e8f && bz < 1.0e8f && r < 1.0e8f);
    auto* actor = a_thisObj ? a_thisObj->As<RE::Actor>() : nullptr;
    // Entry log — 2026-07-02: a console session showed ZERO CapFix log lines after args were typed,
    // meaning the command died in the console compiler before reaching us. Log EVERY arrival.
    logger::info("CapFix console exec: thisObj={:08X} haveAll={} args=[{:.2f} {:.2f} {:.2f} | {:.2f} {:.2f} {:.2f} | {:.2f}]",
                 a_thisObj ? a_thisObj->GetFormID() : 0, haveAll,
                 ax < 1.0e8f ? ax : -999.f, ay < 1.0e8f ? ay : -999.f, az < 1.0e8f ? az : -999.f,
                 bx < 1.0e8f ? bx : -999.f, by < 1.0e8f ? by : -999.f, bz < 1.0e8f ? bz : -999.f,
                 r < 1.0e8f ? r : -999.f);
    char msg[512] = {};
    GrabDiag::CapFixConsole(actor, haveAll, ax, ay, az, bx, by, bz, r, msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

// Console command: statue — the ESP-FREE way to drive the calibration statue (bind-pose stomp) that
// auto-seat measures against. The A-pose spell (Precision Physic Bodies.esp) does the same via
// PPB_Native.SetStatuePose, but a plain console command needs no plugin, no addspell, no FE-id hunt —
// same recipe as trf/trg: referenceFunction=false + zero params + pull the console's SELECTED ref.
static RE::Actor* StatueTargetActor(RE::TESObjectREFR* a_thisObj)
{
    if (a_thisObj) if (auto* a = a_thisObj->As<RE::Actor>()) return a;
    if (auto* ui = RE::UI::GetSingleton(); ui) {
        if (auto console = ui->GetMenu<RE::Console>(); console) {
            auto handle = RE::Console::GetSelectedRef();
            if (auto ref = handle.get(); ref) return ref->As<RE::Actor>();
        }
    }
    return nullptr;
}

static bool StatueConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                              double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    logger::info("statue console exec: thisObj={:08X} resolvedActor={:08X}",
                 a_thisObj ? a_thisObj->GetFormID() : 0, actor ? actor->GetFormID() : 0);
    if (!actor) {
        if (auto* console = RE::ConsoleLog::GetSingleton())
            console->Print("PPB: no NPC selected - click one in the console first, then type 'statue'.");
        return true;
    }
    const bool on = ArmIK::ToggleStatuePose(actor);
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print(on ? "PPB: STATUE ON %08X - bind-pose held; auto-seat will walk the joints onto their bones."
                          : "PPB: STATUE OFF %08X - released (auto-seat measurement stays sticky).",
                       actor->GetFormID());
    return true;
}

// Console command: probe — read-only state dump of the console-selected NPC to PPB.log (per-body
// motion type/velocity/worldZ, ragdoll/knock/life/sitsleep/killmove states, bAnimationDriven,
// occupied furniture, charController support, heel/statue context). Zero writes anywhere.
static bool ProbeConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                             RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                             double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    if (!actor) {
        if (auto* console = RE::ConsoleLog::GetSingleton())
            console->Print("PPB: no NPC selected - click one in the console first, then type 'probe'.");
        return true;
    }
    Probe::DumpActorState(actor);
    if (auto* console = RE::ConsoleLog::GetSingleton()) {
        auto* base = actor->GetActorBase();
        const char* nm = (base && base->GetFullName()) ? base->GetFullName() : "<unnamed>";
        console->Print("PROBE %s (%08X) -> full state dumped to PPB.log", nm, actor->GetFormID());
    }
    return true;
}

struct HcScanAsk {
    std::uint32_t size;
    std::uint32_t actorFormId;
    std::uint32_t steps;
    std::uint32_t flags;           // 0
    char*         reply;
    std::uint32_t replyCap;
    std::uint32_t reserved;        // 0
};
static_assert(sizeof(HcScanAsk) == 32 && offsetof(HcScanAsk, steps) == 8 && offsetof(HcScanAsk, reply) == 16 && offsetof(HcScanAsk, replyCap) == 24,
              "HcScanAsk = the Havok Converter's 32-byte layout (their letter sec. 2.1)");
static const char* s_scanName = "scan";
static bool ScanConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                            RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                            double&, std::uint32_t&)
{
    auto* actor   = StatueTargetActor(a_thisObj);
    auto* console = RE::ConsoleLog::GetSingleton();
    if (!actor) {
        if (console) console->Print("PPB: no NPC selected - click one in the console first, then type '%s'.", s_scanName);
        return true;
    }

    const std::uint32_t steps       = static_cast<std::uint32_t>(ObjectHold::ScanStepsCount());
    char                hcLine[160] = "";
    HcScanAsk           ask{ sizeof(HcScanAsk), actor->GetFormID(), steps, 0, hcLine, sizeof(hcLine), 0 };
    const auto*         mi    = SKSE::GetMessagingInterface();
    const bool          hcGot = mi && mi->Dispatch(0x43534348  , &ask, static_cast<std::uint32_t>(sizeof(ask)), "HavokConverter");
    hcLine[sizeof(hcLine) - 1] = '\0';
    const bool          record = ObjectHold::RigWorldOn();
    RigWorld::ScanRwAsk(actor->GetFormID(), steps, hcLine, hcGot, record);
    std::string reply;
    ArmIK::PassengerScanRequest(actor->GetFormID(), &reply);
    if (console) {
        auto* base = actor->GetActorBase();
        const char* nm = (base && base->GetFullName()) ? base->GetFullName() : "<unnamed>";
        if (record)
            console->Print("SCAN %s %08X: %s | her rig world: %u step(s) from PPB's next window - see PPB.log", nm, actor->GetFormID(), reply.c_str(), steps);
        else
            console->Print("SCAN %s %08X: %s | her rig world: none to record (rigWorld 0) - see PPB.log", nm, actor->GetFormID(), reply.c_str());
        console->Print("SCAN %08X HavokConverter: %s", actor->GetFormID(),
                       hcLine[0] ? hcLine : (hcGot ? "received the message, wrote no line" : "did not answer (older / absent)"));
    }
    return true;
}

static bool ConsoleNameTaken(const char* a_name)
{
    auto* cmds = RE::SCRIPT_FUNCTION::GetFirstConsoleCommand();
    if (!cmds) return false;
    for (std::uint16_t i = 0; i < RE::SCRIPT_FUNCTION::Commands::kConsoleCommandsEnd; ++i) {
        const char* f = cmds[i].functionName;
        const char* s = cmds[i].shortName;
        if ((f && _stricmp(f, a_name) == 0) || (s && _stricmp(s, a_name) == 0)) return true;
    }
    return false;
}

static void ReleaseMovementDispatch(RE::Actor* actor, int mode, const char* verb)
{
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm) {
        logger::info("RELEASE {:08X} {}: no VM — nothing dispatched", actor->GetFormID(), verb);
        return;
    }
    auto* args = RE::MakeFunctionArguments(static_cast<std::int32_t>(actor->GetFormID()),
                                           static_cast<std::int32_t>(mode));
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
    vm->DispatchStaticCall("PPB_DeviceEquip", "ReleaseMovement", args, cb);
    delete args;
    logger::info("RELEASE {:08X} {} -> PPB_DeviceEquip.ReleaseMovement(mode {}) dispatched: {}. Watch whether "
                 "she walks; `probe` her after. If THIS verb frees her, the leak is that hold.",
                 actor->GetFormID(), verb, mode,
                 mode == 1 ? "Actor.SetDontMove(false)" : "Actor.SetRestrained(false)");
}

static bool UnfreezeConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                                RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                                double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    auto* console = RE::ConsoleLog::GetSingleton();
    if (!actor) {
        if (console) console->Print("PPB: no NPC selected - click one in the console first, then type 'unfreeze'.");
        return true;
    }
    ReleaseMovementDispatch(actor, 1, "unfreeze");
    if (console) console->Print("PPB unfreeze %08X -> Actor.SetDontMove(false) dispatched. Does she walk now?", actor->GetFormID());
    return true;
}

static bool UnrestrainConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                                  RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                                  double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    auto* console = RE::ConsoleLog::GetSingleton();
    if (!actor) {
        if (console) console->Print("PPB: no NPC selected - click one in the console first, then type 'unrestrain'.");
        return true;
    }
    ReleaseMovementDispatch(actor, 2, "unrestrain");
    if (console) console->Print("PPB unrestrain %08X -> Actor.SetRestrained(false) dispatched. Does she walk now?", actor->GetFormID());
    return true;
}

static bool HsbConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                           RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                           double&, std::uint32_t&)
{
    const bool hidden = PpbBreast::Softbody::ToggleHidden();
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print(hidden ? "PPB: breast spheres HIDDEN - her spine2 breast capsules (C11/C12 + C19-C24) stay. Type 'hsb' again to bring the breasts back."
                              : "PPB: breast spheres SHOWN - they are rebuilt within a second.");
    return true;
}

static bool HsbPerfConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                               RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                               double&, std::uint32_t&)
{
    char msg[512] = {};
    PpbBreast::Softbody::BenchToggle(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static bool PcwTestConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                               RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                               double&, std::uint32_t&)
{
    char msg[512] = {};
    TestSeq::ConsoleToggle(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}
static bool PcwNextConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                               RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                               double&, std::uint32_t&)
{
    char msg[256] = {};
    TestSeq::ConsoleNext(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static RE::SCRIPT_PARAMETER kSdmPinParams[] = {
    { "mode", RE::SCRIPT_PARAM_TYPE::kFloat, true },
};
static bool SdmPinConsoleExec(const RE::SCRIPT_PARAMETER* a_paramInfo, RE::SCRIPT_FUNCTION::ScriptData* a_scriptData,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR* a_containingObj, RE::Script* a_scriptObj,
                              RE::ScriptLocals* a_locals, double&, std::uint32_t& a_opcodeOffsetPtr)
{
    constexpr float kUnset = 3.0e8f;
    float fmode = kUnset;
    RE::Script::ParseParameters(a_paramInfo, a_scriptData, a_opcodeOffsetPtr, a_thisObj, a_containingObj,
                                a_scriptObj, a_locals, &fmode);
    const int mode = (fmode < 1.0e8f) ? static_cast<int>(fmode + 0.5f) : 0;
    const std::string msg = HoldGuard::DevPin(StatueTargetActor(a_thisObj), mode);
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg.c_str());
    return true;
}

static bool HavokMsConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                               RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                               double&, std::uint32_t&)
{
    char msg[256] = {};
    HavokMeter::ConsoleToggle(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static bool JitRecConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                              double&, std::uint32_t&)
{
    char msg[1024] = {};
    JitRec::ConsoleToggle(StatueTargetActor(a_thisObj), msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static bool TrkConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                           RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                           double&, std::uint32_t&)
{
    char msg[256] = {};
    ObjectHold::WcGhostVizTrk(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static bool PcwAbConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                             RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                             double&, std::uint32_t&)
{
    char msg[512] = {};
    TestSeq::ConsoleAb(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static bool PcwCheckConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                                RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                                double&, std::uint32_t&)
{
    char msg[900] = {};
    PcwCheck::ConsoleCheck(msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

// Console command: perf — the read-only wave-2 gating instrument (zero params, referenceFunction=false,
// the trf/trg/statue recipe). 1st press: reset + arm the contact counter + step timer, dump the census +
// collision-filter for the selected NPC. 2nd press: disarm + dump maxPointsInOnePair (the ship gate),
// step ms, and the projection table to PPB.log. Select an NPC before the FIRST press so the census runs.
static bool PerfConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                            RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                            double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    char msg[512] = {};
    Diag::TogglePerf(actor, msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

// Console command: nfing — the NPC FINGER TEST toggle (2026-07-09). Click the NPC in the console,
// then `nfing`: 4 runtime DYNAMIC capsules attach to her right-hand fingers on her next driven
// frame; `nfing` again removes them. Zero params + referenceFunction=false (the trf/trg recipe);
// pulls the console-SELECTED ref like `statue`/`probe`. The knob path (npcFingerEnable 1 -> nearest
// driven NPC) is the guaranteed entry if every donor below turns out to be missing.
static bool NpcFingerConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                                 RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                                 double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    logger::info("nfing console exec: thisObj={:08X} resolvedActor={:08X}",
                 a_thisObj ? a_thisObj->GetFormID() : 0, actor ? actor->GetFormID() : 0);
    if (!actor) {
        if (auto* console = RE::ConsoleLog::GetSingleton())
            console->Print("PPB: no NPC selected - click one in the console first, then type 'nfing'.");
        return true;
    }
    const bool on = NpcFinger::RequestToggle(actor);
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print(on ? "PPB: NPC FINGER TEST pinned %08X - 4 dynamic capsules attach on her next driven frame."
                          : "PPB: NPC FINGER TEST unpinned %08X - capsules removed on the next frame.",
                       actor->GetFormID());
    return true;
}

// Console command: jtrack — read-only Havok-joint vs XP32-node correlation dump of the console-selected
// NPC to PPB.log (per-joint pivot-vs-bone gap for all 17 ragdoll joints + a scale-law summary). Settles
// the actor-scale pivot-drift question. Writes NOTHING to any constraint. Zero params + referenceFunction
// =false (the trf/trg recipe); pulls the console-SELECTED ref like `statue`/`probe`.
static bool JTrackConsoleExec(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR*, RE::Script*, RE::ScriptLocals*,
                              double&, std::uint32_t&)
{
    auto* actor = StatueTargetActor(a_thisObj);
    if (!actor) {
        if (auto* console = RE::ConsoleLog::GetSingleton())
            console->Print("PPB: no NPC selected - click one in the console first, then type 'jtrack'.");
        return true;
    }
    ObjectHold::PivJointTrackDump(actor);
    if (auto* console = RE::ConsoleLog::GetSingleton()) {
        auto* base = actor->GetActorBase();
        const char* nm = (base && base->GetFullName()) ? base->GetFullName() : "<unnamed>";
        console->Print("JTRACK %s (%08X) -> joint-vs-bone correlation dumped to PPB.log", nm, actor->GetFormID());
    }
    return true;
}

// Console command: capdis — GATED live disableChild spike. `capdis` (no args) = children 3,4,5 of R Thigh
// (slot 8, mask 56); `capdis <slot> <mask>` = arbitrary. mask bit i set -> child i DISABLED; mask 0 =
// re-enable all. NOTHING happens unless `lodSpike 1` is set in PPB_tuning.txt. referenceFunction=true +
// 2 float params (the arg'd-command recipe).
static RE::SCRIPT_PARAMETER kCapDisParams[] = {
    { "slot", RE::SCRIPT_PARAM_TYPE::kFloat, true },
    { "mask", RE::SCRIPT_PARAM_TYPE::kFloat, true },
};
static bool CapDisConsoleExec(const RE::SCRIPT_PARAMETER* a_paramInfo, RE::SCRIPT_FUNCTION::ScriptData* a_scriptData,
                              RE::TESObjectREFR* a_thisObj, RE::TESObjectREFR* a_containingObj, RE::Script* a_scriptObj,
                              RE::ScriptLocals* a_locals, double&, std::uint32_t& a_opcodeOffsetPtr)
{
    constexpr float kUnset = 3.0e8f;
    float fslot = kUnset, fmask = kUnset;
    RE::Script::ParseParameters(a_paramInfo, a_scriptData, a_opcodeOffsetPtr, a_thisObj, a_containingObj,
                                a_scriptObj, a_locals, &fslot, &fmask);
    auto* actor = a_thisObj ? a_thisObj->As<RE::Actor>() : nullptr;
    const int          slot = (fslot < 1.0e8f) ? static_cast<int>(fslot + 0.5f) : 8;                        // default R Thigh
    const std::uint32_t mask = (fmask < 1.0e8f) ? static_cast<std::uint32_t>(fmask + 0.5f) : 56u;           // default children 3,4,5
    char msg[512] = {};
    Diag::CapDisRequest(actor, slot, mask, msg, sizeof(msg));
    if (auto* console = RE::ConsoleLog::GetSingleton())
        console->Print("%s", msg);
    return true;
}

static void RegisterConsoleCommands()
{
    // statue — try a list of unused vanilla donor slots; the first one present wins (guards against a
    // wrong donor name leaving the command unregistered). NONE overlap the four already in use
    // (TestSeenData/DumpNiUpdates here, ToggleMagicStats/ToggleCombatStats in collviz_markers).
    {
        static const char* kStatueDonors[] = { "ShowScenegraph", "TestAllCells", "ToggleWaterSystem", "ShowQuestStages" };
        bool done = false;
        for (const char* donor : kStatueDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "Statue";
                cmd->shortName           = "statue";
                cmd->helpString          = "Select an NPC, then 'statue' — toggle the PPB bind-pose calibration statue (auto-seat stance)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &StatueConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'statue' (on donor '{}') — select an NPC, type 'statue' to toggle.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'statue' all missing - use the 'PPB Statue Toggle' spell instead.");
    }

    // probe — registered AFTER statue (donor sharing: statue's first hit renames its slot, so
    // LocateConsoleCommand on that original name fails here and the fallback walk skips it).
    {
        static const char* kProbeDonors[] = { "TestAllCells", "ToggleWaterSystem", "ShowQuestStages" };
        bool done = false;
        for (const char* donor : kProbeDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBProbe";
                cmd->shortName           = "probe";
                cmd->helpString          = "Select an NPC, then 'probe' — dump her full physics/animation state to PPB.log";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &ProbeConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'probe' (on donor '{}') — select an NPC, type 'probe' to dump her state.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'probe' all missing - command unavailable.");
    }

    {
        static const char* kHfDonors[] = { "TestSeenData", "CollisionMesh", "CellInfo", "Polygons", "FunctionToggleVolumetricLightingTemporalAccumulation" };
        bool done = false;
        for (const char* donor : kHfDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "HeelFix";
                cmd->shortName           = "hf";
                cmd->helpString          = "Toggle PPB heel fix (heeled NPCs' ragdolls raised to match their bodies)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters
                cmd->executeFunction     = &HeelFixConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'HeelFix' (alias 'hf') (on donor '{}') — type it in the console to toggle.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'HeelFix' all missing (TestSeenData, CollisionMesh, CellInfo, Polygons, FunctionToggleVolumetricLightingTemporalAccumulation) — 'HeelFix' command unavailable.");
    }

    if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand("DumpNiUpdates")) {  // second unused donor slot
        cmd->functionName        = "CapFix";
        cmd->shortName           = "capfix";
        cmd->helpString          = "Select an NPC, then: capfix [ax ay az bx by bz r] — show/edit her hand collision capsule";
        cmd->referenceFunction   = true;                    // operates on the console-SELECTED reference
        cmd->SetParameters(kCapFixParams);                  // 7 optional floats
        cmd->executeFunction     = &CapFixConsoleExec;
        cmd->conditionFunction   = nullptr;
        cmd->editorFilter        = false;
        cmd->invalidatesCellList = false;
        logger::info("Console command registered: 'CapFix' — select an NPC, 'capfix' shows, 'capfix ax ay az bx by bz r' edits.");
    } else {
        logger::info("Console-command donor 'DumpNiUpdates' NOT found — 'CapFix' command unavailable.");
    }

    // perf — the read-only wave-2 gate (zero params, referenceFunction=false). Donor ToggleWaterSystem
    // (fallback ShowQuestStages). These are the two donors the report reserved: statue took ShowScenegraph
    // and probe took TestAllCells, so ToggleWaterSystem/ShowQuestStages remain free (and collviz owns
    // ToggleMagicStats/ToggleCombatStats — no collision).
    {
        static const char* kPerfDonors[] = { "ToggleWaterSystem", "ShowQuestStages" };
        bool done = false;
        for (const char* donor : kPerfDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBPerf";
                cmd->shortName           = "perf";
                cmd->helpString          = "Select an NPC, then 'perf' — arm the read-only contact/step instrument; 'perf' again dumps the ship gate";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &PerfConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'perf' (on donor '{}') — select an NPC, 'perf' to arm, 'perf' again to dump.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'perf' all missing — perf command unavailable.");
    }

    // capdis — the GATED disableChild spike (referenceFunction=true, 2 float params). Donor ShowQuestStages
    // (perf took ToggleWaterSystem above; its rename makes LocateConsoleCommand skip it here automatically).
    {
        static const char* kCapDisDonors[] = { "ShowQuestStages", "ToggleWaterSystem" };
        bool done = false;
        for (const char* donor : kCapDisDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBCapDis";
                cmd->shortName           = "capdis";
                cmd->helpString          = "GATED (needs lodSpike 1): select an NPC, capdis [slot mask] — disableChild spike; default = R Thigh children 3,4,5";
                cmd->referenceFunction   = true;            // operates on the console-SELECTED reference
                cmd->SetParameters(kCapDisParams);          // 2 optional floats (slot, mask)
                cmd->executeFunction     = &CapDisConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'capdis' (on donor '{}') — GATED live disableChild spike.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'capdis' all missing — capdis command unavailable.");
    }

    // nfing — the NPC finger test toggle (zero params, referenceFunction=false). All six VERIFIED
    // donors are consumed (statue/probe/hf/capfix/perf/capdis here, ToggleMagicStats/ToggleCombatStats
    // in collviz), so these candidates are UNVERIFIED (spec §5) — the walk logs and degrades
    // gracefully; the npcFingerEnable knob is the guaranteed entry either way.
    {
        static const char* kNfingDonors[] = { "ShowFullQuestLog", "DumpAniBindings", "TestPath" };
        bool done = false;
        for (const char* donor : kNfingDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBNpcFinger";
                cmd->shortName           = "nfing";
                cmd->helpString          = "Select an NPC, then 'nfing' — toggle the 4 dynamic finger-test capsules on her right hand";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &NpcFingerConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'nfing' (on donor '{}') — select an NPC, type 'nfing' to toggle.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'nfing' all missing — use npcFingerEnable 1 in PPB_tuning.txt instead.");
    }

    // jtrack — the read-only joint-vs-bone audit (zero params, referenceFunction=false). Shares nfing's
    // UNVERIFIED donor pool (spec §5) and registers AFTER nfing: nfing's first hit renames its slot, so
    // LocateConsoleCommand on that original name fails here and the fallback walk skips it (the same
    // donor-sharing mechanism probe uses with statue). Every VERIFIED donor is already consumed; if the
    // whole pool is missing the command degrades gracefully (jtrack is a dev-only diagnostic).
    {
        static const char* kJTrackDonors[] = { "DumpAniBindings", "TestPath", "ShowFullQuestLog" };
        bool done = false;
        for (const char* donor : kJTrackDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBJTrack";
                cmd->shortName           = "jtrack";
                cmd->helpString          = "Select an NPC, then 'jtrack' — dump Havok-joint vs XP32-bone gaps for all 17 ragdoll joints (READ-ONLY) to PPB.log";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &JTrackConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'jtrack' (on donor '{}') — select an NPC, type 'jtrack' to dump joint-vs-bone gaps.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'jtrack' all missing — joint-track command unavailable.");
    }

    {
        static const char* kUnfreezeDonors[] = { "StartTrackPlayerDoors", "ToggleTrijuice", "TestLocalMap" };
        bool done = false;
        for (const char* donor : kUnfreezeDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBUnfreeze";
                cmd->shortName           = "unfreeze";
                cmd->helpString          = "Select an NPC, then 'unfreeze' — release a leaked Actor.SetDontMove(true) on her (moonwalk test, report 45)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();
                cmd->executeFunction     = &UnfreezeConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'unfreeze' (on donor '{}') — select an NPC, type 'unfreeze' to call SetDontMove(false).", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'unfreeze' all missing — command unavailable.");
    }
    {
        static const char* kUnrestrainDonors[] = { "StopTrackPlayerDoors", "ShowRenderPasses", "TogglePathLine" };
        bool done = false;
        for (const char* donor : kUnrestrainDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBUnrestrain";
                cmd->shortName           = "unrestrain";
                cmd->helpString          = "Select an NPC, then 'unrestrain' — release a leaked Actor.SetRestrained(true) on her (moonwalk test, report 45)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();
                cmd->executeFunction     = &UnrestrainConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'unrestrain' (on donor '{}') — select an NPC, type 'unrestrain' to call SetRestrained(false).", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'unrestrain' all missing — command unavailable.");
    }

    if (Ini::FeatureHavokBreast()) {
        static const char* kHsbDonors[] = { "TestLocalMap", "ToggleTrijuice", "TogglePathLine", "ShowRenderPasses" };
        bool done = false;
        for (const char* donor : kHsbDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBHavokBreast";
                cmd->shortName           = "hsb";
                cmd->helpString          = "'hsb' - hide / show the Havok breast spheres; her spine2 breast capsules (C11/C12 + C19-C24) stay visible";
                cmd->referenceFunction   = false;
                cmd->SetParameters();
                cmd->executeFunction     = &HsbConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'hsb' (on donor '{}') — type 'hsb' to hide / show the Havok breast spheres.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'hsb' all missing — command unavailable.");
    }

    if (Ini::FeatureHavokBreast() && Ini::GetBool("Diagnostics", "bBreastBench", false)) {
        static const char* kHsbPerfDonors[] = { "DumpTexturePalette", "ToggleCellNode", "OutputAllocations", "ShowRenderPasses" };
        bool done = false;
        for (const char* donor : kHsbPerfDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBHavokBreastBench";
                cmd->shortName           = "hsbperf";
                cmd->helpString          = "'hsbperf' - run the self-running Havok breast bench (about 3.6 min, results in PPB_bench.log); again = stop";
                cmd->referenceFunction   = false;
                cmd->SetParameters();
                cmd->executeFunction     = &HsbPerfConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'hsbperf' (on donor '{}') — the Havok breast bench (results in PPB_bench.log).", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::info("Console-command donors for 'hsbperf' all missing — command unavailable.");
    }

    if (Ini::GetBool("Diagnostics", "bTestSeq", false)) {
        struct C { const char* fn; const char* sh; const char* help; RE::SCRIPT_FUNCTION::Execute_t* exec; const char* donors[4]; };
        static const C kCmds[] = {
            { "PPBTestSeq",     "pcwtest", "'pcwtest' - start the test script PPB.ini [Diagnostics] sTestSeqScript names; again = stop, every knob back",
              &PcwTestConsoleExec, { "BeginTrace", "GetLegalDocs", "GetSubscribedList", "GetFollowedList" } },
            { "PPBTestSeqNext", "pcwnext", "'pcwnext' - end the waiting step of the running test script now",
              &PcwNextConsoleExec, { "RequestOTP", "IsLoggedIn", "BNetLogout", "ForceFileCache" } },
        };
        const char* got[2] = { nullptr, nullptr };
        for (int i = 0; i < 2; ++i) {
            for (const char* donor : kCmds[i].donors) {
                if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                    cmd->functionName        = kCmds[i].fn;
                    cmd->shortName           = kCmds[i].sh;
                    cmd->helpString          = kCmds[i].help;
                    cmd->referenceFunction   = false;
                    cmd->SetParameters();
                    cmd->executeFunction     = kCmds[i].exec;
                    cmd->conditionFunction   = nullptr;
                    cmd->editorFilter        = false;
                    cmd->invalidatesCellList = false;
                    logger::info("Console command registered: '{}' (on donor '{}') — the test sequencer (DEV; PPB.ini [Diagnostics] bTestSeq=1).",
                                 kCmds[i].sh, donor);
                    got[i] = donor;
                    break;
                }
            }
            if (!got[i]) logger::info("Console-command donors for '{}' all missing — command unavailable.", kCmds[i].sh);
        }
        TestSeq::Arm(got[0], got[1]);

        {
            static const char* kSdmPinDonors[] = { "BNetUnlinkAccount", "VerifyOTP", "BNetCreateAccount", "BuildBNetModArchive" };
            bool done = false;
            for (const char* donor : kSdmPinDonors) {
                if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                    cmd->functionName        = "PPBSdmPin";
                    cmd->shortName           = "sdmpin";
                    cmd->helpString          = "DEV: select an NPC - 'sdmpin' = the engine's SetDontMove(true) pin (PPB's gate not asked); 'sdmpin 1' / 2 / 3 = Actor.SetDontMove / SetRestrained / SetUnconscious(true) through Papyrus";
                    cmd->referenceFunction   = true;            // operates on the console-SELECTED reference
                    cmd->SetParameters(kSdmPinParams);
                    cmd->executeFunction     = &SdmPinConsoleExec;
                    cmd->conditionFunction   = nullptr;
                    cmd->editorFilter        = false;
                    cmd->invalidatesCellList = false;
                    logger::info("Console command registered: 'sdmpin' (on donor '{}') - DEV (PPB.ini [Diagnostics] bTestSeq=1): select an NPC, 'sdmpin' = the "
                                 "engine's SetDontMove(true) pin, 'sdmpin 1' / 2 / 3 = SetDontMove / SetRestrained / SetUnconscious(true) through Papyrus.", donor);
                    done = true;
                    break;
                }
            }
            if (!done) logger::info("Console-command donors for 'sdmpin' all missing - command unavailable.");
        }
    }

    {
        static const char* kHavokMsDonors[] = { "BNetLinkAccount", "BNetLoginSSO", "GetFollowedList", "GetSubscribedList" };
        bool done = false;
        for (const char* donor : kHavokMsDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBHavokMs";
                cmd->shortName           = "havokms";
                cmd->helpString          = "'havokms' - switch the Havok millisecond meter on / off (a line on the HUD and in PPB.log while it is on)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &HavokMsConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'havokms' (on donor '{}') — type 'havokms' to switch the Havok millisecond meter on / off.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::warn("Console-command donors for 'havokms' all missing — command unavailable.");
    }

    {
        static const char* kPcwAbDonors[] = { "GetLegalDocs", "GetSubscribedList", "GetFollowedList", "BeginTrace" };
        const char* got = nullptr;
        for (const char* donor : kPcwAbDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBPcwAb";
                cmd->shortName           = "pcwab";
                cmd->helpString          = "'pcwab' - the PCW self-test (about 5 min at one spot: PCW on / off / on; the numbers in PPB.log); again = stop";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &PcwAbConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'pcwab' (on donor '{}') - the PCW self-test (PCWAB RESULT in PPB.log).", donor);
                got = donor;
                break;
            }
        }
        if (!got) logger::warn("Console-command donors for 'pcwab' all missing - command unavailable.");
        TestSeq::ArmAb(got);
    }

    {
        static const char* kJitRecDonors[] = { "ToggleStippleFade", "ToggleLandFade", "ToggleStairsGeometry", "ToggleMaterialGeometry" };
        bool done = false;
        for (const char* donor : kJitRecDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBJitRec";
                cmd->shortName           = "jitrec";
                cmd->helpString          = "'jitrec' - record the selected (else nearest) driven NPC's chin - node and Havok body - every frame and step to a CSV beside PPB.log; again = stop";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &JitRecConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'jitrec' (on donor '{}') - the jitter recorder: type jitrec to start, again to stop (a CSV beside PPB.log).", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::warn("Console-command donors for 'jitrec' all missing - command unavailable.");
    }

    {
        static const char* kTrkDonors[] = { "ToggleLensFlare", "ToggleFullScreenMotionBlur", "OutputLocalMapPictures", "UninstallMemoryTracker" };
        bool done = false;
        for (const char* donor : kTrkDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBWcGhosts";
                cmd->shortName           = "trk";
                cmd->helpString          = "'trk' - PPB's World Collider ghosts on / off (yellow in the Collision Visualizer: trd); held until trk again, a tuning-file change of wcGhostViz or the game closes";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &TrkConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'trk' (on donor '{}') - type trk to show / hide PPB's World Collider ghosts (yellow, layer 63; the "
                             "Collision Visualizer's trd draws them); held in memory, the tuning file is never written.", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::warn("Console-command donors for 'trk' all missing - command unavailable (the tuning knob wcGhostViz still works).");
    }

    {
        static const char* kScanDonors[] = { "Polygons", "FunctionToggleVolumetricLightingTemporalAccumulation", "CellInfo" };
        const bool         taken         = ConsoleNameTaken("scan");
        s_scanName                       = taken ? "pscan" : "scan";
        bool done = false;
        for (const char* donor : kScanDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBScan";
                cmd->shortName           = s_scanName;
                cmd->helpString          = "Select an NPC, then 'scan' - ONE SCAN block in PPB.log: her PLANCK passenger state, bodies, drives, heel, PCW floor, foot IK, the windmill measure";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &ScanConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: '{}' (on donor '{}') - select an NPC, type '{}': one SCAN block in PPB.log (her passenger / float state){}",
                             s_scanName, donor, s_scanName, taken ? " | 'scan' already answers in the console (another plugin's): PPB's is 'pscan'" : "");
                done = true;
                break;
            }
        }
        if (!done) logger::warn("Console-command donors for 'scan' all missing (Polygons, FunctionToggleVolumetricLightingTemporalAccumulation, CellInfo) - command unavailable.");
    }

    {
        static const char* kPcwCheckDonors[] = { "OutputFixedStringTable", "SaveDebugTextPages", "ResetPerformanceTimers", "ForceOutOfMemory" };
        bool done = false;
        for (const char* donor : kPcwCheckDonors) {
            if (auto* cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(donor)) {
                cmd->functionName        = "PPBPcwCheck";
                cmd->shortName           = "pcwcheck";
                cmd->helpString          = "'pcwcheck' - PPB's private physics: the last start check's answer, then a new check (about one second; it can crash the game if the last one did)";
                cmd->referenceFunction   = false;
                cmd->SetParameters();                       // zero parameters (the trf/trg recipe)
                cmd->executeFunction     = &PcwCheckConsoleExec;
                cmd->conditionFunction   = nullptr;
                cmd->editorFilter        = false;
                cmd->invalidatesCellList = false;
                logger::info("Console command registered: 'pcwcheck' (on donor '{}') - the PCW's start check asked again (PCW CHECK in PPB.log).", donor);
                done = true;
                break;
            }
        }
        if (!done) logger::warn("Console-command donors for 'pcwcheck' all missing - command unavailable.");
    }

    // (Console donor recipe, for the record: arg'd commands need referenceFunction=true; zero-param
    // toggles must use referenceFunction=false — the ref+zero-param combo silently dies in the console
    // compiler (the trf/trg v1 lesson). PPB's donors: TestSeenData→hf, DumpNiUpdates→capfix. The trf/trg
    // visualizer toggles live in their own DLL on donors ToggleMagicStats/ToggleCombatStats — no collision.)
}

class ObodyEventSink : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* ev,
                                          RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
    {
        if (ev && ev->sender && ev->eventName.c_str() &&
            _stricmp(ev->eventName.c_str(), "Obody_ApplyMorph") == 0)
            if (auto* a = ev->sender->As<RE::Actor>())
                GrabDiag::InvalidateBodyScale(a->GetFormID());   // CapFix.h's legacy namespace
        return RE::BSEventNotifyControl::kContinue;
    }
};
static ObodyEventSink g_obodySink;

class EquipEventSink : public RE::BSTEventSink<RE::TESEquipEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* ev,
                                          RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        if (!ev || !ev->actor) return RE::BSEventNotifyControl::kContinue;
        auto* a = ev->actor->As<RE::Actor>();
        if (!a || a->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;

        if (const auto l = a->GetLifeState();
            l == RE::ACTOR_LIFE_STATE::kDead || l == RE::ACTOR_LIFE_STATE::kDying)
            return RE::BSEventNotifyControl::kContinue;
        // only ARMOUR changes geometry; weapons, ammo, potions, spells change nothing we measure
        auto* armo = RE::TESForm::LookupByID<RE::TESObjectARMO>(ev->baseObject);
        if (!armo) return RE::BSEventNotifyControl::kContinue;

        ArmIK::PassengerNoteEquip(a->GetFormID(), ev->baseObject, ev->equipped, static_cast<std::uint32_t>(armo->GetSlotMask().underlying()));

        DressGate::NoteEquip(a->GetFormID());
        // ... and only armour that can cover a MEASURED surface. Rings, amulets, circlets,
        // shields and helmets change nothing ReShape reads; skipping them saves a 4 ms latch each.
        {
            const std::uint32_t sm = static_cast<std::uint32_t>(armo->GetSlotMask().underlying());
            constexpr std::uint32_t kBodySlots =
                (1u << (32-30)) | (1u << (33-30)) | (1u << (34-30)) | (1u << (37-30)) | (1u << (38-30)) |
                (1u << (39-30)) | (1u << (40-30)) | (1u << (46-30)) | (1u << (49-30)) | (1u << (52-30)) |
                (1u << (53-30)) | (1u << (54-30)) | (1u << (56-30)) | (1u << (58-30)) | (1u << (59-30)) |
                (1u << (60-30));
            if ((sm & kBodySlots) == 0) return RE::BSEventNotifyControl::kContinue;
        }
        const std::uint32_t id = a->GetFormID();
        const auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> g(m_mx);
            auto it = m_last.find(id);
            if (it != m_last.end() && now - it->second < std::chrono::seconds(3)) {
                // inside the window: do NOT drop it - book a TRAILING re-measure so the state after
                // the LAST piece of an outfit swap is the one that gets measured (audit 2026-09-04)
                GrabDiag::InvalidateBodyScaleAt(id, 3.0f);
                return RE::BSEventNotifyControl::kContinue;
            }
            if (m_last.size() > 128) m_last.clear();
            m_last[id] = now;
        }
        GrabDiag::InvalidateBodyScale(id);
        return RE::BSEventNotifyControl::kContinue;
    }
private:
    std::mutex m_mx;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> m_last;
};
static EquipEventSink g_equipSink;

static std::atomic<int>  g_sceneDepth{ 0 };
static std::atomic<bool> g_sceneGateRecheckPending{ false };
class SceneEventSink : public RE::BSTEventSink<SKSE::ModCallbackEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* ev,
                                          RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
    {
        if (!ev || !ev->eventName.c_str()) return RE::BSEventNotifyControl::kContinue;
        const char* n = ev->eventName.c_str();
        // ★ 2026-08-25: NPC-vs-NPC SCENES WERE NEVER COVERED.
        // `ostim_start`/`ostim_end` are the PLAYER's scene. OStim also fires THREAD-scoped events
        // for every scene it runs, and the NPC addon (OStim NPCs) registers for exactly those —
        // `ostim_thread_start` / `ostim_thread_end`. Listening only to the player pair meant two
        // NPCs going at it beside you kept full dynamic physics: the same broken alignment the
        // player's scenes had, with nothing to trigger the gate.
        const bool start = _stricmp(n, "ostim_start") == 0 || _stricmp(n, "ostim_thread_start") == 0
                        || _stricmp(n, "StartSexLabAnimation") == 0 || _stricmp(n, "AnimationStart") == 0;
        const bool end   = _stricmp(n, "ostim_end")   == 0 || _stricmp(n, "ostim_thread_end")   == 0
                        || _stricmp(n, "EndSexLabAnimation")   == 0 || _stricmp(n, "AnimationEnd") == 0;
        if (!start && !end) return RE::BSEventNotifyControl::kContinue;

        // ★ COUNT, do not latch. Scenes can overlap — an NPC pair in the corner while the player
        // is in their own, or several NPC threads at once. With a bare boolean the FIRST scene to
        // end would restore everyone to dynamic while other scenes were still running, which is
        // exactly the broken-alignment bug again and would be maddening to reproduce.
        int depth;
        if (start) depth = g_sceneDepth.fetch_add(1, std::memory_order_relaxed) + 1;
        else {
            depth = g_sceneDepth.fetch_sub(1, std::memory_order_relaxed) - 1;
            if (depth < 0) { depth = 0; g_sceneDepth.store(0, std::memory_order_relaxed); }  // unmatched end
        }
        const bool active = depth > 0;
        HandBox::SetSceneSuspended(active);
        SceneGate::NoteEdge(start, depth);

        if (auto* task = SKSE::GetTaskInterface())
            task->AddTask([]() {
                if (auto* pc = RE::PlayerCharacter::GetSingleton())
                    GrabDiag::SceneCollisionGate(pc, pc->GetFormID());
            });
        logger::info("SCENE: '{}' depth={} -> hand colliders {} (sceneSuspendHands {})", n, depth,
                     active ? "SUSPENDED" : "restored",
                     ObjectHold::SceneSuspendHandsMode() == 0 ? "0 - tracked but NOT acted on"
                     : ObjectHold::SceneSuspendHandsMode() == 1 ? "1 - whole scene"
                                                               : "2 - third person only");
        return RE::BSEventNotifyControl::kContinue;
    }
};
static SceneEventSink g_sceneSink;

static void SceneGateLoadFailsafe(const char* why)
{
    const int  prevDepth = g_sceneDepth.exchange(0, std::memory_order_relaxed);
    const bool wasSusp   = HandBox::IsSceneSuspended();
    if (prevDepth <= 0 && !wasSusp) return;
    HandBox::SetSceneSuspended(false);
    g_sceneGateRecheckPending.store(true, std::memory_order_relaxed);
    SceneGate::NoteEdge(false, 0);
    logger::info("SCENE: load fail-safe ({}) — scene counter was {} with hand colliders {} and no scene END seen "
                 "(a load ends OStim/SexLab scenes without their end event) -> counter reset to 0, hand colliders "
                 "RESTORED (recreated on the next frame)",
                 why, prevDepth, wasSusp ? "SUSPENDED" : "not suspended");
}

static int SlotIndexByName(const std::string& s)
{
    if (s == "hand")   return 0;
    if (s == "forearm")return 1;
    if (s == "upperarm")return 2;
    if (s == "head")   return 3;
    if (s == "spine0") return 4;
    if (s == "spine1") return 5;
    if (s == "spine2") return 6;
    if (s == "neck")   return 7;
    if (s == "thigh")  return 8;
    if (s == "calf")   return 9;
    if (s == "foot")   return 10;
    if (s == "com")    return 11;
    return -1;
}

static void ApplySkeletonIni()
{
    static const char* kPaths[] = {
        "D:/Games/My Skyrim/mods/Precision Physic Bodies/SKSE/Plugins/PPB_Skeletons_Added_Race.ini",  // dev
        "Data/SKSE/Plugins/PPB_Skeletons_Added_Race.ini",                                             // shipped
        // Legacy name (pre-2026-07-26) — read so an unrenamed copy keeps working; the log names
        // which file won so a stale duplicate is visible at a glance.
        "D:/Games/My Skyrim/mods/Precision Physic Bodies/SKSE/Plugins/PPB_Skeletons.ini",
        "Data/SKSE/Plugins/PPB_Skeletons.ini",
    };
    std::ifstream f;
    const char* used = nullptr;
    for (const char* p : kPaths) { f.open(p); if (f.is_open()) { used = p; break; } f.clear(); }
    if (!used) {
        logger::info("SKELINI: no PPB_Skeletons_Added_Race.ini — every race keeps its VANILLA "
                     "skeleton (PPB stays inert on them by design).");
        return;
    }

    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) { logger::info("SKELINI: no TESDataHandler — skipped."); return; }
    auto& races = dh->GetFormArray<RE::TESRace>();

    std::unordered_map<const RE::TESRace*, std::array<std::string, 2>> ownSkel;
    for (auto* rc : races) {
        if (!rc) continue;
        const char* m0 = rc->skeletonModels[RE::SEXES::kMale].GetModel();
        const char* m1 = rc->skeletonModels[RE::SEXES::kFemale].GetModel();
        ownSkel.emplace(rc, std::array<std::string, 2>{ std::string(m0 ? m0 : ""), std::string(m1 ? m1 : "") });
    }
    SkelIniRule::Gate skelGate;

    // ── MALE SUPPORT (2026-08-18) ────────────────────────────────────────────────────────
    // The skeleton is a per-SEX race field, so assigning a male skeleton is the same write on
    // the other index. Sex is inferred from the KEY used, which keeps every existing ini line
    // byte-for-byte backward compatible:
    //     race / femaleModelContains / npc / npcName  -> kFemale   (unchanged)
    //     maleRace / maleModelContains                -> kMale     (new)
    // ⚠ Assigning a male skeleton does NOT switch on male GEOMETRY. The geometry writers stay
    // refused by the `maleGeometry` gate (CapFix ActorCarriesBake) until a male neutral and male
    // UV landmarks exist — otherwise female-dialled knobs and the CBBE female UV atlas would be
    // written onto male bodies (doc 21 §5, the 2026-07-15 regression).
    auto setSkelSex = [&skelGate, &ownSkel](RE::TESRace* rc, const std::string& path, RE::SEXES::SEX sex) -> const char* {
        if (!rc) return nullptr;
        auto& m = rc->skeletonModels[sex];
        static std::string before; before = m.GetModel() ? m.GetModel() : "";
        if (skelGate.skip) {
            const auto own = ownSkel.find(rc);
            if (own == ownSkel.end()) return before.c_str();
            m.SetModel(SkelIniRule::Target(skelGate, path, own->second[sex]).c_str());
            const char* ed = rc->GetFormEditorID();
            skelGate.Kept(ed && *ed ? std::string(ed) : fmt::format("{:08X}", rc->GetFormID()));
            return before.c_str();
        }
        m.SetModel(path.c_str());
        return before.c_str();
    };
    auto setSkel = [&setSkelSex](RE::TESRace* rc, const std::string& path) -> const char* {
        return setSkelSex(rc, path, RE::SEXES::kFemale);
    };
    auto lower = [](std::string s) {
        for (auto& c : s) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        return s;
    };

    auto excludedRace = [](RE::TESRace* rc) -> bool {
        if (!rc) return true;
        if (rc->IsChildRace()) return true;                    // RACE_DATA::Flag::kChild
        if (YoungRace::Is(rc)) return true;
        const char* ed = rc->GetFormEditorID();
        return ed && _stricmp(ed, "ManakinRace") == 0;
    };
    int nChildSkipped = 0;

    std::string line, section;
    int nApplied = 0, nBad = 0, nSec = 0;
    while (std::getline(f, line)) {
        if (const auto h = line.find_first_of(";#"); h != std::string::npos) line.erase(h);
        const auto b = line.find_first_not_of(" \t\r");
        if (b == std::string::npos) continue;
        const auto e = line.find_last_not_of(" \t\r");
        line = line.substr(b, e - b + 1);
        if (line.empty()) continue;

        if (line.front() == '[') {                       // ── section = target skeleton path
            const auto close = line.find(']');
            if (close == std::string::npos) { ++nBad; continue; }
            if (const std::string done = skelGate.Close(); !done.empty()) logger::info("{}", done);
            section = line.substr(1, close - 1);
            ++nSec;

            if (!skelGate.Enter(section, [](const std::string& a_path) { return GameFile::Has(a_path); })) {
                logger::info("{}", SkelIniRule::HeadText(section));
                continue;
            }
            logger::info("SKELINI: section -> '{}'", section);
            continue;
        }

        {
            const auto eqg = line.find('=');
            if (eqg != std::string::npos) {
                std::string k = line.substr(0, eqg), v = line.substr(eqg + 1);
                auto trimg = [](std::string& s) {
                    const auto x = s.find_first_not_of(" \t\r\n"); if (x == std::string::npos) { s.clear(); return; }
                    const auto y = s.find_last_not_of(" \t\r\n"); s = s.substr(x, y - x + 1);
                };
                trimg(k); trimg(v);
                std::string kl = k; for (auto& c : kl) c = (char)::tolower((unsigned char)c);
                if (kl == "contactlog") {
                    const bool on = !(v == "0" || v == "false" || v == "off" || v == "no");
                    ObjectHold::SetContactLogIni(on);
                    logger::info("SKELINI: contactLog = {} — every touch contact will {}be "
                                 "written to PPB.log (debug aid; turn it off for normal play).",
                                 on ? "ON" : "OFF", on ? "" : "NOT ");
                    continue;
                }
            }
        }
        if (section.empty()) { ++nBad; continue; }

        const auto eq = line.find('=');
        if (eq == std::string::npos) { ++nBad; continue; }
        std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            const auto x = s.find_first_not_of(" \t\r"); if (x == std::string::npos) { s.clear(); return; }
            const auto y = s.find_last_not_of(" \t\r"); s = s.substr(x, y - x + 1);
        };
        trim(key); trim(val);
        if (key.empty() || val.empty()) { ++nBad; continue; }

        if (key == "race") {
            auto* rc = RE::TESForm::LookupByEditorID<RE::TESRace>(val);
            if (!rc) { logger::info("SKELINI:   race '{}' NOT FOUND — skipped", val); ++nBad; continue; }
            if (rc->IsChildRace() || YoungRace::Is(rc)) {
                logger::info("SKELINI:   race {} is a CHILD race — REFUSED: never an adult skeleton, not even by name", val);
                ++nChildSkipped;
                continue;
            }
            if (excludedRace(rc))
                logger::info("SKELINI:   race {} is a mannequin race — mapped because it is named explicitly; "
                             "touch, push and gestures stay OFF for it", val);
            const char* was = setSkel(rc, section);
            logger::info("SKELINI:   race {} : '{}' -> {}", val, was ? was : "?", SkelIniRule::Dest(skelGate));
            ++nApplied;
        } else if (key == "femaleModelContains") {
            const std::string needle = lower(val);
            int hit = 0;
            for (auto* rc : races) {
                if (!rc) continue;
                const char* cur = rc->skeletonModels[RE::SEXES::kFemale].GetModel();
                if (!cur || !*cur) continue;
                if (lower(cur).find(needle) == std::string::npos) continue;
                if (excludedRace(rc)) { ++nChildSkipped; continue; }   // 2026-09-13: children / mannequins never by catch-all
                setSkel(rc, section);
                ++hit;
            }
            logger::info("SKELINI:   femaleModelContains '{}' -> {} race(s) {}", val, hit, SkelIniRule::Done(skelGate));
            nApplied += hit;
        } else if (key == "maleRace") {
            auto* rc = RE::TESForm::LookupByEditorID<RE::TESRace>(val);
            if (!rc) { logger::info("SKELINI:   maleRace '{}' NOT FOUND — skipped", val); ++nBad; continue; }
            if (rc->IsChildRace() || YoungRace::Is(rc)) {
                logger::info("SKELINI:   maleRace {} is a CHILD race — REFUSED: never an adult skeleton, not even by name", val);
                ++nChildSkipped;
                continue;
            }
            if (excludedRace(rc))
                logger::info("SKELINI:   maleRace {} is a mannequin race — mapped because it is named explicitly; "
                             "touch, push and gestures stay OFF for it", val);
            const char* was = setSkelSex(rc, section, RE::SEXES::kMale);
            logger::info("SKELINI:   maleRace {} : '{}' -> {} (MALE slot)", val, was ? was : "?", SkelIniRule::Dest(skelGate));
            ++nApplied;
        } else if (key == "maleModelContains") {
            const std::string needle = lower(val);
            int hit = 0;
            for (auto* rc : races) {
                if (!rc) continue;
                const char* cur = rc->skeletonModels[RE::SEXES::kMale].GetModel();
                if (!cur || !*cur) continue;
                if (lower(cur).find(needle) == std::string::npos) continue;
                if (excludedRace(rc)) { ++nChildSkipped; continue; }   // 2026-09-13: children / mannequins never by catch-all
                setSkelSex(rc, section, RE::SEXES::kMale);
                ++hit;
            }
            logger::info("SKELINI:   maleModelContains '{}' -> {} race(s) {} (MALE slot)", val, hit, SkelIniRule::Done(skelGate));
            nApplied += hit;
        } else if (key == "childFemaleModelContains" || key == "childMaleModelContains") {

            const bool male = key == "childMaleModelContains";
            const auto sex = male ? RE::SEXES::kMale : RE::SEXES::kFemale;
            const std::string needle = lower(val);
            int hit = 0;
            for (auto* rc : races) {
                if (!rc || !rc->IsChildRace()) continue;
                const char* cur = rc->skeletonModels[sex].GetModel();
                if (!cur || !*cur) continue;
                if (lower(cur).find(needle) == std::string::npos) continue;
                const char* ed = rc->GetFormEditorID();
                const char* was = setSkelSex(rc, section, sex);
                logger::info("SKELINI:   {} child race {} ({:08X}) : '{}' -> {} ({} slot)", key, ed && *ed ? ed : "?",
                             rc->GetFormID(), was ? was : "?", SkelIniRule::Dest(skelGate), male ? "MALE" : "FEMALE");
                ++hit;
            }
            logger::info("SKELINI:   {} '{}' -> {} child race(s) {} ({} slot)", key, val, hit, SkelIniRule::Done(skelGate), male ? "MALE" : "FEMALE");
            nApplied += hit;
        } else if (key == "npc") {
            // A skeleton is a RACE-level field — an NPC cannot carry her own without an exclusive
            // race. So we map HER race and report how many others ride it, rather than pretending
            // to be per-NPC (and rather than swapping paths at 3D load, which races the async
            // loader — Report 10 §8.2).
            const auto bar = val.find('|');
            if (bar == std::string::npos) { logger::info("SKELINI:   npc '{}' needs <local>|<Plugin.esp>", val); ++nBad; continue; }
            const std::string plugin = val.substr(bar + 1);
            std::uint32_t local = 0;
            try { local = static_cast<std::uint32_t>(std::stoul(val.substr(0, bar), nullptr, 16)); }
            catch (...) { ++nBad; continue; }
            auto* npc = dh->LookupForm<RE::TESNPC>(local, plugin);
            if (!npc || !npc->GetRace()) { logger::info("SKELINI:   npc '{}' NOT FOUND — skipped", val); ++nBad; continue; }
            auto* rc = npc->GetRace();
            if (excludedRace(rc)) {
                logger::info("SKELINI:   npc {} is on a CHILD / mannequin race — not mapped by an npc line "
                             "(name the race explicitly with race = if that is really wanted)", val);
                ++nChildSkipped;
                continue;
            }
            int shared = 0;
            for (auto* other : dh->GetFormArray<RE::TESNPC>())
                if (other && other->GetRace() == rc) ++shared;
            setSkel(rc, section);
            logger::info("SKELINI:   npc {} -> {} '{}' (SHARED by {} NPC(s) — "
                         "they all {})", val, SkelIniRule::HerRace(skelGate),
                         rc->GetFormEditorID() ? rc->GetFormEditorID() : "?", shared, SkelIniRule::TheyAll(skelGate));
            ++nApplied;
        } else if (key == "npcName") {
            // BY-NAME assignment (2026-07-26, user request): users know "Lydia", not FormIDs.
            // Case-insensitive EXACT full-name match over every TESNPC record. A skeleton is
            // still RACE-level (same constraint as the npc key above), so each DISTINCT race
            // among the matches is mapped once, with the shared-rider receipt per race. A
            // generic name ("Bandit") legitimately maps every race its bearers use — the log
            // makes that visible rather than silently narrowing to the first hit.
            int hits = 0;
            std::vector<RE::TESRace*> mappedRaces;
            for (auto* npc : dh->GetFormArray<RE::TESNPC>()) {
                if (!npc) continue;
                const char* fn = npc->GetFullName();
                if (!fn || !*fn || _stricmp(fn, val.c_str()) != 0) continue;
                ++hits;
                auto* rc = npc->GetRace();
                if (!rc) continue;
                if (excludedRace(rc)) { ++nChildSkipped; continue; }   // 2026-09-13: never a child / mannequin by name
                if (std::find(mappedRaces.begin(), mappedRaces.end(), rc) != mappedRaces.end()) continue;
                mappedRaces.push_back(rc);
                int shared = 0;
                for (auto* other : dh->GetFormArray<RE::TESNPC>())
                    if (other && other->GetRace() == rc) ++shared;
                setSkel(rc, section);
                logger::info("SKELINI:   npcName '{}' -> {} '{}' (SHARED by {} NPC(s) — "
                             "they all {})", val, SkelIniRule::TheRace(skelGate),
                             rc->GetFormEditorID() ? rc->GetFormEditorID() : "?", shared, SkelIniRule::TheyAll(skelGate));
                ++nApplied;
            }
            if (!hits) {
                logger::info("SKELINI:   npcName '{}' matched NO NPC — skipped", val);
                ++nBad;
            } else if (mappedRaces.size() > 1) {
                logger::info("SKELINI:   npcName '{}' matched {} NPC(s) across {} races — "
                             "ALL of those races were mapped (use race= lines to narrow)",
                             val, hits, mappedRaces.size());
            }
        } else { ++nBad; continue; }
    }
    if (const std::string done = skelGate.Close(); !done.empty()) logger::info("{}", done);
    logger::info("SKELINI: '{}' — {} section(s), {} race assignment(s), {} bad line(s), {} child/mannequin race "
                 "match(es) skipped.", used, nSec, nApplied - skelGate.writes, nBad, nChildSkipped);
    if (!skelGate.skipped.empty()) logger::info("{}", SkelIniRule::SummaryText(skelGate));
    PpbCheck::NoteSkelSkipped(skelGate.skipped);
}

static void ApplySkeletonMap()
{
    static const char* kPaths[] = {
        "D:/Games/My Skyrim/mods/Precision Physic Bodies/SKSE/Plugins/PPB_skeletons.txt",  // dev live-edit
        "Data/SKSE/Plugins/PPB_skeletons.txt",                                             // shipped (USVFS)
    };
    std::ifstream f;
    const char* used = nullptr;
    for (const char* p : kPaths) {
        f.open(p);
        if (f.is_open()) { used = p; break; }
        f.clear();
    }
    if (!used) { logger::info("SKELMAP: no PPB_skeletons.txt — runtime skeleton map inactive."); return; }

    ObjectHold::ClearNpcCapOverrides();
    ObjectHold::ClearNpcSkipMesh();
    ObjectHold::SetSculptTarget("", -1);             // gate defaults OFF each parse
    int nRace = 0, nNpc = 0, nNpcRole = 0, nSkip = 0, nBad = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (const auto h = line.find('#'); h != std::string::npos) line.erase(h);
        std::istringstream ls(line);
        std::string kind;
        if (!(ls >> kind)) continue;

        if (kind == "raceBias") {
            std::string edid; float mult = 1.f;
            if (!(ls >> edid >> mult) || mult < 0.5f || mult > 1.5f) { ++nBad; continue; }
            auto* rcb = RE::TESForm::LookupByEditorID<RE::TESRace>(edid);
            if (!rcb) {
                logger::info("SKELMAP: raceBias race '{}' not found — line skipped.", edid);
                ++nBad; continue;
            }
            ObjectHold::AddRaceBias(rcb, mult);
            logger::info("SKELMAP: raceBias {} x{:.3f} (flat capsule bias — fur-race measurement correction)",
                         edid, mult);
            continue;
        }
        if (kind == "race") {
            std::string edid, path;
            if (!(ls >> edid)) { ++nBad; continue; }
            // Path = the REST of the line: skeleton paths contain spaces ("Character Assets
            // Female"), so `>>` truncated at the first space and repointed races at a
            // nonexistent NIF — actors whose skeleton can't load never build 3D (the
            // 2026-07-17 invisible-M'rissi bug; the SKELMAP receipt showed the cut path).
            std::getline(ls, path);
            const auto pb = path.find_first_not_of(" \t\r");
            if (pb == std::string::npos) { ++nBad; continue; }
            const auto pe = path.find_last_not_of(" \t\r");
            path = path.substr(pb, pe - pb + 1);
            auto* race = RE::TESForm::LookupByEditorID<RE::TESRace>(edid);
            if (!race) {
                logger::info("SKELMAP: race '{}' not found — line skipped.", edid);
                ++nBad; continue;
            }
            // COPY the old path before SetModel: for a custom race this BSFixedString may be
            // the pool's only reference — SetModel releases it, and logging the raw pointer
            // afterwards reads freed memory (review 2026-07-17).
            const char* beforeRaw = race->skeletonModels[RE::SEXES::kFemale].GetModel();
            const std::string before = beforeRaw ? beforeRaw : "<null>";
            race->skeletonModels[RE::SEXES::kFemale].SetModel(path.c_str());
            logger::info("SKELMAP: {} FEMALE skeleton '{}' -> '{}'", edid, before, path);
            ++nRace;
        } else if (kind == "sculpt") {
            // SCULPT GATE (2026-07-17): `sculpt <skeleton filename>` — during a capsule dial
            // session, global cap* knobs land ONLY on actors whose race female skeleton is this
            // NIF. Finished/baked work on every other skeleton stays untouched.
            std::string f;
            std::getline(ls, f);
            const auto fb = f.find_first_not_of(" \t\r");
            if (fb == std::string::npos) { ++nBad; continue; }
            const auto fe = f.find_last_not_of(" \t\r");
            f = f.substr(fb, fe - fb + 1);
            // Optional trailing SLOT name (`sculpt <nif> head`): gates only that slot, so
            // non-target actors keep their body dressing (review 2026-07-17). A token with a
            // '.' is part of the filename, never a slot.
            int sslot = -1;
            if (const auto sp = f.find_last_of(" \t");
                sp != std::string::npos && f.find('.', sp) == std::string::npos) {
                const std::string tok = f.substr(sp + 1);
                sslot = SlotIndexByName(tok);
                if (sslot < 0) {
                    logger::info("SKELMAP: sculpt slot '{}' unknown — line skipped.", tok);
                    ++nBad; continue;
                }
                f = f.substr(0, f.find_last_not_of(" \t", sp) + 1);
            }
            ObjectHold::SetSculptTarget(f.c_str(), sslot);
            logger::info("SKELMAP: SCULPT GATE ON — global cap* knobs ({}) apply ONLY to actors on '{}'",
                         sslot < 0 ? "ALL slots" : "one slot", f);
        } else if (kind == "npcCap") {
            std::string ref, slotName;
            int child = -1;
            float a[3], b[3], r;
            // Plugin names contain spaces ("Yvanni Follower.esp") — a plain `>>` truncates the ref
            // at the first space and LookupForm then fails (same class as the race-path bug).
            // Read tokens until the ref ends in an esp/esm/esl extension; the FormID's "LOCALHEX:"
            // prefix never has a space, so the boundary is unambiguous.
            if (!(ls >> ref)) { ++nBad; continue; }
            auto endsWithExt = [](const std::string& s) {
                if (s.size() < 4) return false;
                auto lc = [](char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; };
                return lc(s[s.size() - 4]) == '.' && lc(s[s.size() - 3]) == 'e' &&
                       lc(s[s.size() - 2]) == 's' &&
                       (lc(s[s.size() - 1]) == 'p' || lc(s[s.size() - 1]) == 'm' || lc(s[s.size() - 1]) == 'l');
            };
            std::string tok;
            while (!endsWithExt(ref) && (ls >> tok)) ref += " " + tok;
            if (!endsWithExt(ref)) { ++nBad; continue; }

            std::string childTok;
            if (!(ls >> slotName >> childTok >> a[0] >> a[1] >> a[2] >> b[0] >> b[1] >> b[2] >> r)) { ++nBad; continue; }
            const auto colon = ref.find(':');
            const int  slot  = SlotIndexByName(slotName);
            if (colon == std::string::npos || slot < 0) { ++nBad; continue; }
            bool isIndex = !childTok.empty() && childTok.size() < 4;
            for (const char ch : childTok)
                if (ch < '0' || ch > '9') { isIndex = false; break; }
            CapsuleDescriptor::Role role = CapsuleDescriptor::Role::None;
            if (isIndex) {
                child = std::atoi(childTok.c_str());
            } else {
                role = CapsuleDescriptor::RoleByName(childTok.c_str());
                int  rs = -1, rc = -1, nFam = 0;
                bool rl = false;
                const bool addr = role != CapsuleDescriptor::Role::None &&
                                  CapsuleDescriptor::RoleAddressNew(role, rs, rl, rc, &nFam);
                const char* why = role == CapsuleDescriptor::Role::None
                                      ? "is neither a child index nor a capsule role name (descriptor/role_enum.json)"
                                  : !addr ? (nFam ? "sits at different list places in the rebuilt skeletons (a descriptor defect)"
                                                  : "is in no rebuilt skeleton's ragdoll lists (a Havok body-part capsule is no npcCap target)")
                                  : rs != slot ? "lives on another slot (its role's own slot is printed)"
                                  : rl ? "is a LEFT-body role: write the RIGHT role (capMirrorL mirrors R -> L)"
                                       : nullptr;
                if (why) {
                    logger::info("SKELMAP: npcCap '{}' {} '{}' {}{} — line skipped.", ref, slotName, childTok, why,
                                 (addr && rs != slot) ? fmt::format(" [slot {}]", rs) : std::string());
                    ++nBad; continue;
                }
                child = rc;
            }
            const std::uint32_t local = std::strtoul(ref.substr(0, colon).c_str(), nullptr, 16);
            auto* dh   = RE::TESDataHandler::GetSingleton();
            auto* form = dh ? dh->LookupForm(local, ref.substr(colon + 1)) : nullptr;
            if (!form) {
                logger::info("SKELMAP: npcCap ref '{}' did not resolve — line skipped.", ref);
                ++nBad; continue;
            }
            if (isIndex) {
                ObjectHold::AddNpcCapOverride(form->GetFormID(), slot, child, a, b, r);
                logger::info("SKELMAP: npcCap {:08X} ({}) {}.C{} r={:.2f} (index form: legacy skeletons)", form->GetFormID(), ref,
                             slotName, child, r);
            } else {
                ObjectHold::AddNpcCapRoleOverride(form->GetFormID(), slot, static_cast<std::uint16_t>(role), a, b, r);
                logger::info("SKELMAP: npcCap {:08X} ({}) {}.{} r={:.2f} (role form: rebuilt skeletons, = {}.C{} there)",
                             form->GetFormID(), ref, slotName, CapsuleDescriptor::RoleName(role), r, slotName, child);
                ++nNpcRole;
            }
            ++nNpc;
        } else if (kind == "npcSkipMesh") {

            std::string ref;
            if (!(ls >> ref)) { ++nBad; continue; }
            auto endsWithExt = [](const std::string& s) {
                if (s.size() < 4) return false;
                auto lc = [](char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; };
                return lc(s[s.size() - 4]) == '.' && lc(s[s.size() - 3]) == 'e' &&
                       lc(s[s.size() - 2]) == 's' &&
                       (lc(s[s.size() - 1]) == 'p' || lc(s[s.size() - 1]) == 'm' || lc(s[s.size() - 1]) == 'l');
            };
            std::string tok;
            while (!endsWithExt(ref) && (ls >> tok)) ref += " " + tok;
            if (!endsWithExt(ref)) { ++nBad; continue; }
            std::string prefix;
            std::getline(ls, prefix);
            const auto pb = prefix.find_first_not_of(" \t\r");
            if (pb == std::string::npos) { ++nBad; continue; }
            const auto pe = prefix.find_last_not_of(" \t\r");
            prefix = prefix.substr(pb, pe - pb + 1);
            const auto colon = ref.find(':');
            if (colon == std::string::npos) { ++nBad; continue; }
            const std::uint32_t local = std::strtoul(ref.substr(0, colon).c_str(), nullptr, 16);
            auto* dh  = RE::TESDataHandler::GetSingleton();
            auto* npc = dh ? dh->LookupForm<RE::TESNPC>(local, ref.substr(colon + 1)) : nullptr;
            if (!npc) {
                logger::info("SKELMAP: npcSkipMesh '{}' is not an NPC record in the load order — line skipped.", ref);
                ++nBad; continue;
            }
            ObjectHold::AddNpcSkipMesh(npc->GetFormID(), prefix.c_str());
            logger::info("SKELMAP: npcSkipMesh {:08X} ('{}', {}) — shapes starting with '{}' are never MEASURED on her "
                         "(ReShape + the Havok breast fit; the breast output is unchanged)",
                         npc->GetFormID(), npc->GetName() ? npc->GetName() : "", ref, prefix);
            ++nSkip;
        } else {
            ++nBad;
        }
    }
    // SCULPT GATE receipt (review 2026-07-17): a typo'd/stale sculpt filename silently kills
    // every global dial for the session ("knobs do nothing"). Count matching races and say so.
    if (*ObjectHold::SculptTarget()) {
        int matched = 0;
        if (auto* dh = RE::TESDataHandler::GetSingleton())
            for (auto* rc : dh->GetFormArray<RE::TESRace>())
                if (rc)
                    if (const char* mm = rc->skeletonModels[RE::SEXES::kFemale].GetModel(); mm && *mm) {
                        const char* bb = mm;
                        for (const char* p = mm; *p; ++p)
                            if (*p == '\\' || *p == '/') bb = p + 1;
                        if (_stricmp(bb, ObjectHold::SculptTarget()) == 0) ++matched;
                    }
        if (matched == 0)
            logger::info("SKELMAP: !! SCULPT GATE matches NO race — every global cap* dial is DEAD "
                         "this session (typo'd filename?)");
        else
            logger::info("SKELMAP: sculpt gate covers {} race(s).", matched);
    } else {

        logger::info("SKELMAP: no sculpt gate - NO cap* capsule knob reaches any actor (knobs are sculpting-skeleton-only); every "
                     "NPC wears her baked skeleton + ReScale + ReShape. npcCap lines still apply.");
    }
    logger::info("SKELMAP: '{}' applied — {} race repoint(s), {} npcCap override(s) ({} by role), {} npcSkipMesh line(s), {} bad line(s).",
                 used, nRace, nNpc, nNpcRole, nSkip, nBad);
}

static void LogCpu()
{
    char brand[49] = {};
    int  r[4]      = {};
    __cpuid(r, static_cast<int>(0x80000000u));
    if (static_cast<unsigned>(r[0]) >= 0x80000004u)
        for (int i = 0; i < 3; ++i) {
            __cpuid(r, static_cast<int>(0x80000002u) + i);
            std::memcpy(brand + 16 * i, r, 16);
        }
    std::string model = brand;
    while (!model.empty() && model.front() == ' ') model.erase(model.begin());
    while (!model.empty() && model.back() == ' ') model.pop_back();
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &len);
    std::vector<std::uint8_t> buf(len ? len : 1);
    int cores = 0, lps = 0, smtCores = 0, groups = 0;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> l3;
    int effCount[256] = {};
    std::vector<std::pair<int, int>> effOfLp;
    if (len && GetLogicalProcessorInformationEx(RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
        for (DWORD off = 0; off + 8 <= len;) {
            auto* e = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
            if (!e->Size || off + e->Size > len) break;
            if (e->Relationship == RelationProcessorCore) {
                ++cores;
                for (WORD g = 0; g < e->Processor.GroupCount; ++g) lps += std::popcount(static_cast<std::uint64_t>(e->Processor.GroupMask[g].Mask));
                if (e->Processor.Flags & LTP_PC_SMT) ++smtCores;
                ++effCount[e->Processor.EfficiencyClass];
                if (e->Processor.GroupCount >= 1 && e->Processor.GroupMask[0].Group == 0 && e->Processor.GroupMask[0].Mask)
                    effOfLp.emplace_back(std::countr_zero(static_cast<std::uint64_t>(e->Processor.GroupMask[0].Mask)), e->Processor.EfficiencyClass);
            } else if (e->Relationship == RelationCache && e->Cache.Level == 3) {
                l3.emplace_back(e->Cache.GroupMask.Group == 0 ? static_cast<std::uint64_t>(e->Cache.GroupMask.Mask) : 0ull, e->Cache.CacheSize);
            } else if (e->Relationship == RelationGroup) {
                groups = e->Group.ActiveGroupCount;
            }
            off += e->Size;
        }
    }
    std::string l3t;
    for (const auto& [m, sz] : l3) {
        int c = 0;
        for (const auto& [lp, ec] : effOfLp) c += ((m >> lp) & 1ull) ? 1 : 0;
        l3t += fmt::format("{}{} MB ({} cores)", l3t.empty() ? "" : " + ", sz / (1024u * 1024u), c);
    }
    std::string types;
    int classes = 0, lowest = -1;
    for (int c = 0; c < 256; ++c)
        if (effCount[c]) {
            ++classes;
            if (lowest < 0) lowest = c;
            types += fmt::format("{}class {}: {} core(s)", types.empty() ? "" : ", ", c, effCount[c]);
        }
    std::string place;
    const std::vector<int> wl = PpbBreast::PrivateWorld::PlacementPreview(place);

    const float thr  = ObjectHold::EarlyReadKnob("sbPrivThreads", 0.f);
    const int   nThr = PpbBreast::PrivateWorld::WorkerThreads(thr);
    int onLow = 0;
    if (classes >= 2 && !wl.empty())
        for (int i = 0; i < nThr; ++i)
            for (const auto& [l, ec] : effOfLp)
                if (l == wl[static_cast<std::size_t>(i) % wl.size()] && ec == lowest) ++onLow;
    std::uint32_t build = 0;
    if (auto* nt = ::GetModuleHandleA("ntdll.dll"))
        if (auto* rgv = reinterpret_cast<LONG(WINAPI*)(PRTL_OSVERSIONINFOW)>(::GetProcAddress(nt, "RtlGetVersion"))) {
            RTL_OSVERSIONINFOW v{};
            v.dwOSVersionInfoSize = sizeof v;
            if (rgv(&v) == 0) build = v.dwBuildNumber;
        }
    logger::info("PPB CPU: '{}' | {} physical core(s), {} logical processor(s), SMT {} | L3: {} | core types: {}{} | processor group(s): {} | PCW worker "
                 "threads (started when a first private world is made): {}, placed {}{} | Windows build {}",
                 model.empty() ? std::string("unknown") : model, cores, lps, smtCores ? "on" : "off", l3t.empty() ? std::string("none read") : l3t,
                 types.empty() ? std::string("unknown") : types, classes >= 2 ? " (two or more kinds: a performance / efficiency CPU)" : " (one kind)",
                 groups, PpbBreast::PrivateWorld::WorkerThreadsWhy(thr), place.empty() ? std::string("?") : place,
                 classes >= 2 ? fmt::format(" - {} of the {} worker(s) would sit on efficiency cores", onLow, nThr) : std::string(), build);
}

namespace MtNgMsg {
    bool        g_loaded  = false;
    std::string g_version = "version not readable (no SKSEPlugin_Version record)";
    bool        g_below   = false;
    bool        g_ge120   = false;
    void Detect()
    {
        HMODULE h = ::GetModuleHandleA("MultithreadedPhysicsNG.dll");
        if (!h) return;
        g_loaded = true;
        MtpProbe::g_armed = true;
        if (const auto* d = reinterpret_cast<const std::uint32_t*>(::GetProcAddress(h, "SKSEPlugin_Version"))) {
            const std::uint32_t dv = d[0], pv = d[1];
            if (dv >= 1 && dv <= 8 && pv != 0) {
                const unsigned ma = pv >> 24, mi = (pv >> 16) & 0xFFu, pa = (pv >> 4) & 0xFFFu, bu = pv & 0xFu;
                g_version = bu ? fmt::format("version {}.{}.{}.{}", ma, mi, pa, bu) : fmt::format("version {}.{}.{}", ma, mi, pa);
                g_below   = ma < 1 || (ma == 1 && (mi < 1 || (mi == 1 && pa < 4)));
                g_ge120   = ma > 1 || (ma == 1 && mi >= 2);
            }
        }
        std::uint64_t size = 0;
        char          path[MAX_PATH]{};
        if (::GetModuleFileNameA(h, path, MAX_PATH)) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (::GetFileAttributesExA(path, GetFileExInfoStandard, &fad))
                size = (static_cast<std::uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        }
        std::uint32_t stamp = 0;
        auto*         base  = reinterpret_cast<const std::uint8_t*>(h);
        auto*         dos   = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) stamp = nt->FileHeader.TimeDateStamp;
        }
        logger::info("Environment: Multithreaded Physics NG (MultithreadedPhysicsNG.dll) = loaded, {}{} | {} bytes, linkstamp 0x{:08X} | PPB's private worlds are "
                     "not compatible with Multithreaded Physics NG (kDataLoaded says what that means this session)",
                     g_version, g_below ? " - below 1.1.4: its author fixed freezes in 1.1.4 (one names PLANCK); update it" : "", size, stamp);
    }
    void AtDataLoaded()
    {

        const bool keyOn   = ObjectHold::PcwWithMtpOn();
        const bool coexist = keyOn && g_ge120;
        PpbBreast::PrivateWorld::SetMtpCoexist(coexist);
        std::string why;
        const bool  imageOk = PpbBreast::PrivateWorld::ImageCheck(&why);
        const std::string ver = g_version + (g_below ? " - below 1.1.4: its author fixed freezes in 1.1.4 (one names PLANCK); update it" : "");
        std::uintptr_t stub = 0, hook = 0;
        const int      path = PpbBreast::PrivateWorld::MtpPath(&stub, &hook, nullptr);
        if (coexist && imageOk && path == 1) {
            const auto mod = reinterpret_cast<std::uintptr_t>(::GetModuleHandleA("MultithreadedPhysicsNG.dll"));
            logger::info("MULTITHREADED PHYSICS NG: Multithreaded Physics NG is active ({}) and pcwWithMtp 1: PPB's private worlds run BESIDE it - the engine "
                         "worker's router call at module+0xE966C1 leads to its hook (stub 0x{:X} -> MultithreadedPhysicsNG.dll+0x{:X}), accepted; the router "
                         "constructor proven by its own first 15 bytes and the game's thread object's call (module+0xE4DC37); every private world is built as "
                         "simulation type 2 (the game's settings read its type 3). The on-screen line follows at the first load", ver, stub,
                         (mod && hook > mod) ? hook - mod : hook);
            logger::info("PPB FEATURES: Multithreaded Physics NG = ACTIVE ({}) | PPB's private worlds (the PCW and the Havok breast's own world) = ON BESIDE it "
                         "(pcwWithMtp 1) | its MTP STEP (10 s) line says how many of the game's Havok steps ran on several threads", ver);
            RigWorld::MtNgArm(false, ver, why, true);
            return;
        }
        if (keyOn)
            logger::warn("MULTITHREADED PHYSICS NG: pcwWithMtp 1 is NOT used this session - {}",
                         !g_ge120 ? std::string("its version is below 1.2.0 or not readable (before 1.2.0 it locks every contact callback of every physics world)")
                         : !imageOk ? "PPB's image check refused: " + why
                                    : std::string("its router redirect is not in place (did it switch itself off at its load? its MultithreadedPhysicsNG.log "
                                                  "says why) - PPB's private worlds are decided as without the key"));
        if (!imageOk)
            logger::warn("MULTITHREADED PHYSICS NG: Multithreaded Physics NG is active: PPB's private worlds are off this session - hair, cloth and breast physics "
                         "run in the game's world ({}; PPB's image check refuses them: {}). PPB's private worlds are not compatible with Multithreaded Physics "
                         "NG; PPB changes nothing of that mod. The on-screen line follows at the first load", ver, why);
        logger::info("PPB FEATURES: Multithreaded Physics NG = ACTIVE ({}) | PPB's private worlds (the PCW and the Havok breast's own world) = {} | PPB's private "
                     "worlds are not compatible with Multithreaded Physics NG",
                     ver, imageOk ? "checked at the first private world (the game's simulation type: 3 = OFF for the session; PPB's image check passes with this "
                                    "version)"
                                  : "OFF this session - hair, cloth and breast physics run in the game's world");
        RigWorld::MtNgArm(!imageOk, ver, why, false);
    }
}

// Report which sibling mods PPB cooperates with are actually loaded, so the
// log makes "everything running smooth" obvious at a glance. By kPostPostLoad
// every SKSE plugin DLL is mapped, so GetModuleHandleA is reliable here.
static void LogEnvironment()
{
    auto present = [](const char* dll) -> const char* {
        return ::GetModuleHandleA(dll) ? "loaded" : "ABSENT";
    };
    logger::info("Environment: PLANCK(activeragdoll.dll)={}  HIGGS(higgs_vr.dll)={}  CBPC(cbp.dll)={}  AIHands(AIHands.dll)={}",
                 present("activeragdoll.dll"), present("higgs_vr.dll"), present("cbp.dll"), present("AIHands.dll"));
    logger::info("Environment (Body-Scale): SKEE(skeevr.dll)={} SKEE(skee64.dll)={}",
                 present("skeevr.dll"), present("skee64.dll"));
    // Fingerprints (Report 17A-14, the highest-leverage triage addition): file size +
    // PE link timestamp per sibling DLL — a behavior regression after a mod update
    // correlates instantly against the previous session's log header. (HIGGS also logs
    // its own build number via Interop::AcquireHiggs right after this.)
    auto detail = [](const char* dll) -> std::string {
        HMODULE h = ::GetModuleHandleA(dll);
        if (!h) return "ABSENT";
        std::uint64_t size = 0;
        char path[MAX_PATH]{};
        if (::GetModuleFileNameA(h, path, MAX_PATH)) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (::GetFileAttributesExA(path, GetFileExInfoStandard, &fad))
                size = (static_cast<std::uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        }
        std::uint32_t stamp = 0;
        auto* base = reinterpret_cast<const std::uint8_t*>(h);
        auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE) stamp = nt->FileHeader.TimeDateStamp;
        }
        char out[96];
        std::snprintf(out, sizeof out, "%llu bytes, linkstamp 0x%08X",
                      static_cast<unsigned long long>(size), stamp);
        return out;
    };
    logger::info("Environment fingerprints: PLANCK={}  HIGGS={}  CBPC={}  FSMP(hdtSMP64.dll)={}",
                 detail("activeragdoll.dll"), detail("higgs_vr.dll"), detail("cbp.dll"), detail("hdtSMP64.dll"));
    LogCpu();
    MtNgMsg::Detect();
}

static void OnAnyPluginMessage(SKSE::MessagingInterface::Message* msg);   // defined below

static void OnSKSEMessage(SKSE::MessagingInterface::Message* msg)
{
    // MESSAGE CENSUS (2026-08-01): SKSE's own log records "dispatch message (N)" without a
    // sender, so a plugin-sourced MSG_STARTUP (type 0) is indistinguishable from SKSE's own
    // kPostLoad (also 0) there. Name every message that reaches ANY of our listeners.
    if (msg) {
        static std::atomic<int> s_msgCensus{ 24 };
        if (s_msgCensus.fetch_sub(1, std::memory_order_relaxed) > 0)
            logger::info("SKSEMSG census: sender='{}' type={} data={}",
                         msg->sender ? msg->sender : "<null>", msg->type,
                         msg->data ? "present" : "null");
    }

    if (msg) TestSeq::OnSkseMessage(msg->type);
    switch (msg->type) {
    case SKSE::MessagingInterface::kPostLoad:
        logger::info("PostLoad.");
        // Re-assert the wildcard at kPostLoad. FSMP dispatches at kPostPostLoad and documents
        // "any plugin that registered during the PostLoad event", and by kPostLoad EVERY plugin
        // is loaded — so this pass reaches plugins that loaded after us, which the SKSEPluginLoad
        // pass structurally cannot (s_pluginListeners only holds plugins loaded so far).
        // SKSE de-duplicates per (listener, sender), so this is free where we already registered.
        if (auto* mi = SKSE::GetMessagingInterface())
            mi->RegisterListener(nullptr, OnAnyPluginMessage);
        break;

    case SKSE::MessagingInterface::kPostPostLoad:
        logger::info("PostPostLoad.");
        LogEnvironment();
        Interop::AcquireHiggs();   // grab-gate handshake (idempotent; retried at kDataLoaded)
        Interop::AcquireSkee();    // Body-Scale morph handshake (idempotent; retried at kDataLoaded)
        Interop::AcquireVrik();    // finger-pose handshake for the touch API (idempotent; retried at kDataLoaded)
        PerfSys::RegisterHiggs();  // perf filter + frame callback (idempotent; retried at kDataLoaded)
        DismemberGuard::AcquirePlanck();  // PLANCK ignore-API handshake (idempotent; retried at kDataLoaded)
        break;

    case SKSE::MessagingInterface::kInputLoaded:
        RmTagPin::AtInputLoaded(ObjectHold::EarlyReadKnob("rmTagPin", 1.f));
        break;

    case SKSE::MessagingInterface::kDataLoaded:
        // Install the chain-over hook at VR 0xB266AB — the CALL inside
        // BShkbAnimationGraph::UpdateAnimation to hkbRagdollDriver::driveToPose.
        //
        // MUST install at kDataLoaded, not SKSEPlugin_Load: PLANCK patches the
        // same site via Write5Call during its own SKSEPlugin_Load, so by
        // kDataLoaded write_call<5> picks up the current head of the chain
        // (PLANCK's hook, or AIHands' if it installed first) as the previous
        // target and we land ON TOP of the chain. Our hook runs first, then
        // tail-calls the saved head.
        logger::info("DataLoaded - installing PPB chain hooks.");
        PpbCheck::NoteTables(CapsuleDescriptor::SelfCheck());
        WcBody::DataSelfCheck();
        Hooks::InstallPreDriveHook();
        // READ-ONLY check of the post-physics seam address (no patch). See ADDR-CHECK lines.
        Hooks::VerifyPostPhysicsAddresses();
        // Heel fix v3: the inner hkaRagdollRigidBodyController::driveToPose call — the ONLY spot where a
        // worldFromModel bias actually reaches the bone targets (track/character writes proven no-ops).
        Hooks::InstallInnerDriveHook();
        // Heel fix v4: the compensation half — after postPhysics maps the raised ragdoll back into the
        // pose, subtract heelZ from the root bone so the rendered body stays planted on her heels.
        Hooks::InstallPostPhysicsDriverHook();
        // Diagnostic (2026-07-08): the physics-step timer. Chains ON TOP of HIGGS at 0xDFB722 with a
        // mandatory p[0]!=0xE8 self-abort — feeds Diag's step ms only while `perf` is armed. Read-only.
        Hooks::InstallPhysicsStepHook();

        Hooks::InstallTimerC3Hook();

        FrameLanes::Install();

        if (Ini::GetBool("Diagnostics", "bSecondSeat", true)) Hooks::InstallSecondSeatHook();

        GrabDiag::PrivateShapesInstall();
        Hooks::InstallPushWalkHook();      // PushWalk: pressure-driven planner-direct-control stepping
        ArmIK::PassengerInstall();
        Hooks::InstallMoveParamsHooks();   // v7: commanded walk speed becomes ACTUAL speed (PLANCK's params override)
        Interop::ApplyHiggsPokeFix("kDataLoaded");   // hand stays OPEN near grabbables (knob higgsPokeFix)
        PpbCheck::RegisterConsole();
        RegisterConsoleCommands();

        HoldGuard::Install();
        // RUNTIME SKELETON MAP (2026-07-17): repoint race female skeletons + load per-NPC capsule
        // overrides from PPB_skeletons.txt. Runs at kDataLoaded — every plugin's record winners are
        // final, no actor 3D exists yet, and nothing else in this load order writes skeleton paths.
        YoungRace::BuildAtLoad();
        ApplySkeletonIni();   // user-facing skeleton assignment (runs FIRST)
            ApplySkeletonMap();
        YoungRace::OnSkeletonsMapped();
        if (auto* mcSrc = SKSE::GetModCallbackEventSource()) {
            mcSrc->AddEventSink(&g_obodySink);   // OBody push re-fit (Obody_ApplyMorph)
            mcSrc->AddEventSink(&g_sceneSink);   // OStim/SexLab scene suspension (ostim_start/ostim_end)
        }
        // armour equip/unequip -> re-measure body shape (the same queue OBody feeds); engine event,
        // so it lives on the ScriptEventSourceHolder like DismemberGuard's death/hit sinks
        if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
            holder->AddEventSink<RE::TESEquipEvent>(&g_equipSink);
            logger::info("ReShape: TESEquipEvent sink registered (armour change -> re-measure, 3 s/actor)");
        }
        // ★ 2026-09-11 THE EQUIP FEATURE MASTER covers its SUPPORT modules too, not just the
        // gesture layer. HoldPool and OutfitGuard exist only to make a gesture-equipped item
        // persist; with the gestures inert they have no work — and OutfitGuard installs a DETOUR,
        // which is best simply not present when the feature is not shipped. (HoldPool::Hold()
        // already answers false when the pool was never resolved, so nothing downstream breaks.)
        if (Ini::FeatureEquipGestures()) {
            HoldPool::Install();

            if (Ini::FeatureOutfitGuard())
                OutfitGuard::Install(); // hook Actor::HasOutfitItems (runtime prologue check; fail closed)
            else
                logger::info("[FEATURES] OutfitGuard OFF (PPB_Options.ini bOutfitGuard=0) - no HasOutfitItems detour; an NPC a gesture dressed "
                             "or stripped follows the engine's own outfit rules (the hold pool still keeps a gesture-dressed generic persistent).");
        } else {
            logger::info("[FEATURES] equip gestures OFF - HoldPool and OutfitGuard not installed "
                         "(no quest resolve, no HasOutfitItems detour).");
        }
        Interop::AcquireHiggs();    // grab-gate handshake retry (the AIHands kPostPostLoad+kDataLoaded pattern)
        Interop::AcquireSkee();     // Body-Scale morph handshake retry (SKEE may register after kPostPostLoad)
        Interop::AcquireVrik();     // finger-pose handshake retry (same pattern)
        PerfSys::RegisterHiggs();   // perf filter + frame callback retry (idempotent)
        Diag::RegisterFrameCallback();  // wire the perf steps/frame boundary to HIGGS (idempotent; retried on perf-arm)
        ObjectHold::InitHeelFixDefault();  // startup state from the tuning file (heelFix 1 = auto-on for all NPCs)
        ArmIK::ResolveHeelsFix();          // Heels Fix (HeelsFix.esp) is the sole heel authority — resolve its spell now (no-op if absent)
        ArmIK::LogHeelsFixFeature();

        {
            const bool  censusHook = Ini::GetBool("Diagnostics", "bSkinCensusHook", false);
            const bool  ownSkin    = PpbBreast::OwnSkin::Install();
            std::string slot;
            const bool  gtBones    = PpbBreast::OwnSkin::GtBonesRead();
            const bool  hooked     = PpbBreast::SkinMesh::InstallLoadHook(censusHook, ownSkin || gtBones, &slot);
            if (ownSkin) PpbBreast::OwnSkin::LogOn(hooked, slot.c_str());
        }
        DismemberGuard::AcquirePlanck();   // retry (PLANCK registers its listener during its own load)
        DismemberGuard::AcquireDfNgd();    // DF + NGD plugin APIs (retried at kPostLoadGame below)
        DismemberGuard::Install();         // TESDeathEvent sink + DF ProcessDismemberment defer-hook
        RagFrame::Install();            // TESHitEvent sink — the H3 discriminator (read-only)
        PpbAir::InstallHitSink();
        DeviceGesture::Install();          // hand-gesture device layer (moved from the DD-ZaZ add-on)
        // ★ 2026-09-11 THE FEATURE RECEIPT. "Off" has to be OBSERVABLE, not assumed — the failure
        // mode for a feature switch is always something that runs anyway, and silence proves
        // nothing. Both halves are named separately so a surprise is attributable: the ini says
        // whether the feature SHIPPED, the knob is the dial, and the effective state is the AND.
        {
            const bool fPush  = Ini::FeaturePushShove();
            const bool fEquip = Ini::FeatureEquipGestures();
            const bool fFeet  = Ini::FeatureFeetLift();
            const bool ePush  = ObjectHold::PushStepEnabled();   // ini AND the pushStep knob
            const bool eFeet  = ePush && ObjectHold::PushStepLiftRagOn();
            logger::info("PPB FEATURES: push/shove = {}  [PPB.ini bPushShove={}{}]  |  "
                         "feet-lift ragdoll = {}  [PPB.ini bFeetLift={}{}]  |  "
                         "equip gestures = {}  [PPB.ini bEquipGestures={}]",
                         ePush ? "ON" : "OFF", fPush ? 1 : 0,
                         (fPush && !ePush) ? ", but the tuning knob pushStep is 0" : "",
                         eFeet ? "ON" : "OFF", fFeet ? 1 : 0,
                         !ePush ? ", moot: push is off" : ((fFeet && !eFeet) ? ", but the tuning knob pushStepLiftRag is 0" : ""),
                         fEquip ? "ON" : "OFF", fEquip ? 1 : 0);
            // 2.2.0: the three push sub-choices (moot when push is off)
            logger::info("PPB FEATURES: push, she steps back = {} [bPushWalk]  |  shove, she stumbles = {} [bPushStumble]  |  "
                         "trip, she falls down = {} [bShoveRagdoll]{}",
                         Ini::FeaturePushWalk() ? "ON" : "OFF", Ini::FeaturePushStumble() ? "ON" : "OFF",
                         Ini::FeatureShoveRagdoll() ? "ON" : "OFF", ePush ? "" : "  (moot: push is off)");

            {
                const bool  fGuard = Ini::FeatureSetDontMoveGuard();
                const bool  rGuard = Restraint::GuardRequired();
                const bool  eGuard = ObjectHold::HoldGuardOn();
                const float gMode  = ObjectHold::HoldGuardMode();
                char req[160] = "";
                if (rGuard) std::snprintf(req, sizeof req, ", REQUIRED by '%s'", Restraint::GuardRequester());
                logger::info("PPB FEATURES: SetDontMove guard = {}  [PPB.ini bSetDontMoveGuard={}{}{}]{}  |  SetRestrained "
                             "is never refused  |  every pin and every release is announced either way",
                             eGuard ? "ON" : "OFF", fGuard ? 1 : 0, req,
                             ((fGuard || rGuard) && !eGuard) ? ", but the tuning knob holdGuard is 0" : "",
                             !eGuard ? "" : (gMode >= 3.f ? "  |  refuses SetDontMove (holdGuard 3/4)"
                                                          : "  |  legacy defer/drop mode (holdGuard 1-2)"));
            }

            logger::info("PPB FEATURES: Havok breast = {}  [PPB_Options.ini bHavokBreast={}]  |  OutfitGuard = {}  [PPB_Options.ini bOutfitGuard={}{}]",
                         Ini::FeatureHavokBreast() ? "ON" : "OFF", Ini::FeatureHavokBreast() ? 1 : 0,
                         (fEquip && Ini::FeatureOutfitGuard() && ObjectHold::OutfitGuardOn()) ? "ON" : "OFF", Ini::FeatureOutfitGuard() ? 1 : 0,
                         !fEquip ? ", moot: equip gestures are off" : ((Ini::FeatureOutfitGuard() && !ObjectHold::OutfitGuardOn()) ? ", but the tuning knob outfitGuard is 0" : ""));

            {
                const bool  fTail = Ini::FeatureHavokTail();
                const float ht    = ObjectHold::g_tune.htEnabled;
                const bool  kTail = !((ht - ht) == 0.f) || ht >= 0.5f;
                logger::info("PPB FEATURES: Havok tail = {}  [PPB_Options.ini bHavokTail={}{}]  |  off = her tail stays animated, keeps its World "
                             "Collider and rig table 5's touch chords",
                             (fTail && kTail) ? "ON" : "OFF", fTail ? 1 : 0, (fTail && !kTail) ? ", but the tuning knob htEnabled is 0" : "");
            }

            {
                const bool  fOpen = Ini::FeatureHavokOpenings();
                const float pv    = ObjectHold::g_tune.pelvHavok;
                const bool  kOpen = !((pv - pv) == 0.f) || pv >= 0.5f;
                logger::info("PPB FEATURES: Havok openings = {}  [PPB_Options.ini bHavokOpenings={}{}]  |  independent of the Havok breast; off = Orifice / CBPC / FSMP keep "
                             "every woman's openings (B101) and no opening bone is added at load",
                             (fOpen && kOpen) ? "ON" : "OFF", fOpen ? 1 : 0, (fOpen && !kOpen) ? ", but the tuning knob pelvHavok is 0" : "");
            }
            PpbStrands::OnDataLoaded();

            {
                const bool eyeOn = ObjectHold::EyeTouchOn(), gz = ObjectHold::GhostZonesEnabled();

                const int wallM = ObjectHold::LipCornerWallMode();
                logger::info("PPB FEATURES: Havok Face: eye touch {} [PPB_tuning.txt eyeTouch{}] - adults, the mouth gate's tracked NPC; rod r {:.2f} halfW {:.2f} "
                             "dx {:+.2f} u; close {:.0f}/s [eyeCloseRate] + Mfg Fix NG's speed-0 call at each take {} [eyeMfgInstant] | the mouth: ENTER corner slack {:.2f} u "
                             "[PPB_tuning.txt mouthEnterCornerU; 0 = the raw corners] on the 5 families with the thin mouth corners | the lips: the corner wall {} "
                             "[PPB_tuning.txt lipCornerWall] | each finger its own touch {} [PPB_tuning.txt lipOwnTouch] | the lips on {} [PPB_tuning.txt sbOwnLips, read at launch]", (eyeOn && gz) ? "ON (PPB skeletons only)" : "OFF", !eyeOn ? " 0" : (!gz ? ", but ghostZones is 0" : ""),
                             ObjectHold::EyeSensorR(), ObjectHold::EyeHalfW(), ObjectHold::EyeDx(), ObjectHold::EyeCloseRate(), ObjectHold::EyeMfgInstantOn() ? "ON" : "OFF",
                             ObjectHold::MouthEnterCornerU(),
                             wallM == 3 ? "3 (THE MIX, B95 lane L: the corners at her MouthCorner capsule's outer side + the cheek bones at its middle; the cheek bones need lipCornerFadePastU 2)"
                                        : (wallM == 2 ? "2 (at her MouthCorner capsule's middle)" : (wallM == 1 ? "1 (at her MouthCorner capsule's outer side)" : "0 (off)")),

                             ObjectHold::LipOwnTouchOn() ? "ON (B96 lane L2: a lip is pushed only by a finger that came into it)" : "OFF (B95: one contact per lip)",
                             ObjectHold::SbOwnLipsLevel() >= 2 ? "every adult woman's FaceGen head on a PPB race (sbOwnLips 2)"
                                                               : (ObjectHold::SbOwnLipsLevel() == 1 ? "PPB.ini [OwnLips] heads only (sbOwnLips 1)" : "nobody (sbOwnLips 0)"));
            }
            LegSet::LogFeatures();
            WcBody::LogFeatures();
            DressGate::LogFeatures();
            RigWorld::LogFeatures();
            RigWorld::LogPcwSetup();
            if (MtNgMsg::g_loaded) MtNgMsg::AtDataLoaded();
        }
        PcwCheck::Arm();
        PpbCheck::AtDataLoaded();
        PerfSys::WatchdogStart();
        logger::info("PPB init complete. Watching for first driveToPose fire "
                     "(expect FIRST-FIRE, then HEELFIX/CapFix/PivFix lines near any humanoid NPC).");
        break;

    case SKSE::MessagingInterface::kPostLoadGame:
        // DF/NGD headers acquire their APIs at kPostLoadGame/kNewGame — retry here so IsHead()
        // detection is live even if the APIs weren't ready at kDataLoaded. Idempotent.
        DismemberGuard::AcquireDfNgd();
        // Re-assert the HIGGS poke fix: HIGGS re-reads higgs_vr.ini on a settings reload, which
        // would silently restore the finger-close anim mid-session and make poking stop working
        // after a load. Idempotent — no-ops (and stays silent) when the value is already ours.
        PpbCheck::AtLoadDone();
        Interop::ApplyHiggsPokeFix("kPostLoadGame");
        PpbBreast::OwnSkin::RefreshSet("kPostLoadGame");
        Interop::HiggsMinPhysFpsOnLoad();
        HandBox::MarkSessionReloaded();   // AUTO userData-null arms after the first load (safe boot)
        DeviceGesture::Install();         // retry: idempotent, and HIGGS may not have been
                                          // acquired yet at kDataLoaded on a slow load order
        HoldPool::Resync();               // the alias fills are save state — rebuild the pool's receipts from them
        GrabDiag::DiskPreRead("load screen");

        if (g_sceneGateRecheckPending.exchange(false, std::memory_order_relaxed))
            if (auto* task = SKSE::GetTaskInterface())
                task->AddTask([]() {
                    if (auto* pc = RE::PlayerCharacter::GetSingleton())
                        GrabDiag::SceneCollisionGate(pc, pc->GetFormID());
                });
        break;

    case SKSE::MessagingInterface::kNewGame:
        DismemberGuard::AcquireDfNgd();   // same API retry on a fresh game
        PpbBreast::OwnSkin::RefreshSet("kNewGame");
        GrabDiag::DiskPreRead("new game");
        PpbCheck::AtLoadDone();
        Interop::ApplyHiggsPokeFix("kNewGame");
        Interop::HiggsMinPhysFpsOnLoad();

        [[fallthrough]];
    case SKSE::MessagingInterface::kPreLoadGame:

        FrameLanes::HeldLoadSeat(true);
        PpbCheck::AtLoadBegin();
        PcwCheck::NoteLoad();
        RigWorld::SeatLoad();
        FrameLanes::RefLoadSeat();

        DeviceGesture::Reset();
        HiggsDropTag::ClearOnLoad();
        HoldPool::ClearOnLoad();        // pool receipts are FormID-keyed and recycle across saves; the engine map is re-read at kPostLoadGame
        ObjectHold::PivFixClearAll();   // per-actor pivot state (sticky auto-seats included)
        ObjectHold::PivDescaleClearAll();  // descaled-instance pointers dangle across loads
        ObjectHold::PivReScaleClearAll();  // re-scale scaled-instance pointers dangle across loads too
        ArmIK::ClearUprightState();
        ArmIK::ClearReDriveOverrides();
        HoldGuard::ClearOnLoad();
        ArmIK::ClearBindRelCache();     // per-driver bind-relation / clavicle-follow cache
        ArmIK::ClearHeeledSticky();     // heel sticky gate — FormIDs recycle across saves
        ArmIK::ClearHeelRet();
        ArmIK::ClearPassengers();
        ArmIK::ClearStatueSet();        // statue flags don't survive a load
        PpbEpoch::ClearOnLoad();
        ArmIK::ClearPoseConformCache(); // pose-conform node/ragdoll map (root + ragdoll pointers dangle across a load)
        ArmIK::SpineWatchClearAll();
        JitRec::StopOnLoad();
        Diag::ClearOnLoad();            // drop the cached Havok world (rebuilt across a load) + any pending spike
        PerfSys::ClearOnLoad();         // wipe per-actor LOD state (fresh bodies reload from the NIF fully enabled)
        RayTel::ClearOnLoad();          // zero the raycast-telemetry window (rates across a load are meaningless)
        NpcFinger::ClearOnLoad();       // remove the finger-test capsules while the world is still alive, drop the pin
        PpbApi::ClearOnLoad();          // drop live touch contacts (no End events across a load)
        CapsuleDescriptor::ForgetAll();

        PpbStrands::ClearOnLoad();
        PpbButt::ClearOnLoad();
        PpbLips::ClearOnLoad();
        PpbPelvis::ClearOnLoad();
        RigWorld::ClearOnLoad();
        PpbBreast::Softbody::ReleaseAll(true, "a game is being loaded");
        PpbBreast::Softbody::OnGameReset();
        LegSet::ClearOnLoad();
        WcBody::ClearOnLoad();
        PpbWeapon::ClearOnLoad();
        PpbTail::ClearOnLoad();
        PpbShlong::ClearOnLoad();
        if (msg->type == SKSE::MessagingInterface::kPreLoadGame)
            PpbShlong::ReadSavedSwaps(static_cast<const char*>(msg->data), msg->dataLen);
        PpbAir::ClearOnLoad();
        PushStep::ClearOnLoad();        // v11.1b: drop the engine hand-travel anchors (FormID-keyed)
        Orifice::ClearOnLoad();         // ★ restore every armed bone ring FIRST (the 3D is still
                                        //   alive at PRE-load — this is the last moment a restore
                                        //   can land), then drop the FormID-keyed rest captures
        HandBox::ClearOnLoad();         // remove the hand boxes + drop slab baselines (HIGGS rebuilds its bodies)
        SceneGateLoadFailsafe(msg->type == SKSE::MessagingInterface::kNewGame ? "kNewGame" : "kPreLoadGame");
        RagFrame::ClearOnLoad();       // drop the onset ring + disarm (FormIDs are recycled across saves)
        PoseSmooth::ClearOnLoad();
        GrabDiag::CapFixClearOnLoad();  // FormID-keyed latches (measured effScale + identities) must not cross saves
        DressGate::ClearOnLoad();
        SceneGate::ClearOnLoad();
        DismemberGuard::ClearOnLoad();  // actor handles + PLANCK-ignore bookkeeping don't survive a load
        ObjectHold::PivGuardClearOnLoad();  // pivot captures are per ragdoll instance — none survive a load
        FrameLanes::HeldLoadSeat(false);
        break;

    default:
        break;
    }
}

// ★★ ONE handler for every OTHER plugin's messages (2026-08-01). ★★
// SKSE stores at most ONE listener per (listener, sender) pair: RegisterListener with a named
// sender RETURNS TRUE AND DOES NOTHING if we are already in that plugin's list
// (PluginManager.cpp:819-826), and the nullptr form inserts us into EVERY loaded plugin's list.
// So two separate RegisterListener calls cannot both win — the first one to claim a plugin owns
// it, silently. That is exactly how the touch API's wildcard registration stole the SMP
// engine's slot and killed hair push on BOTH engines for two days.
// Therefore: ONE registration, ONE handler, fanned out here. Every consumer must tolerate
// messages that are not theirs (both already do).
static void OnAnyPluginMessage(SKSE::MessagingInterface::Message* msg)
{
    FsmpLink::HandleEngineMessage(msg);   // the SMP engine's MSG_STARTUP (interface 1 and 2)
    PpbApi::OnPluginMessage(msg);         // kGetTouchInterface requests from API consumers
    LegSet::OnPluginMessage(msg);
    RigWorld::OnPluginMessage(msg);

    if (msg && msg->type == PPBRESTRAINT::RequireGuardMessage::kRequireGuard) {
        const auto* m   = static_cast<const PPBRESTRAINT::RequireGuardMessage*>(msg->data);
        const bool  ok  = m && msg->dataLen >= sizeof(PPBRESTRAINT::RequireGuardMessage) && m->version >= 1;
        char who[96];
        std::snprintf(who, sizeof who, "%s (plugin %s)",
                      (ok && m->requester && *m->requester) ? m->requester : "?", msg->sender ? msg->sender : "?");
        const bool was = Restraint::GuardRequired();
        Restraint::RequireGuard(who);
        if (!was)
            logger::info("RESTRAINT: the SetDontMove guard is REQUIRED by '{}' — it is ON from now on, whatever PPB.ini "
                         "bSetDontMoveGuard says{} (the tuning dial holdGuard 0 still switches it off; see the "
                         "'PPB FEATURES: SetDontMove guard' receipt).", Restraint::GuardRequester(),
                         ok ? "" : "  [⚠ malformed message: short payload or version 0 — honoured anyway]");
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    InitLogging();
    SKSE::Init(skse);

    logger::info("==================================================");
    logger::info("PPB v3.0.0 (Precision Physic Bodies) loaded.");
    if (auto dir = SKSE::log::log_directory()) {
        logger::info("Log file: {}\\PPB.log", dir->string());
    }
    logger::info("==================================================");

    const auto msg = SKSE::GetMessagingInterface();
    if (msg) {
        msg->RegisterListener(OnSKSEMessage);
        // Public touch API (PpbTouchAPI.h): answer kGetTouchInterface requests from ANY plugin.
        //
        // ★★ 2026-08-01 — THIS LINE SILENTLY BROKE THE SMP HANDSHAKE FOR TWO DAYS. ★★
        // SKSE's RegisterListener(nullptr, h) does NOT mean "a wildcard listener": read
        // PluginManager.cpp, it LOOPS EVERY LOADED PLUGIN and inserts us into each one's
        // listener list. And the named form is a no-op if we are already in that list:
        //     for (... s_pluginListeners[target] ...) if (iter->listener == listener) return true;
        // It returns TRUE and does NOT replace the handler. So this call claimed hdtsmp64's
        // slot with OnPluginMessage, and FsmpLink's later RegisterListener("hdtsmp64",
        // OnEngineMessage) silently did nothing — FSMP's MSG_STARTUP was delivered to the
        // touch-API handler, which dropped it. Hair push died; tails limped on their
        // SMP-native collider. Both engines, identically.
        //
        // FIX: FsmpLink registers FIRST (it needs a specific sender), and the wildcard
        // registration is DELEGATED to it — one handler owns PPB's slot in every plugin's
        // list and forwards to both consumers. One listener per plugin is all SKSE allows us.
        msg->RegisterListener(nullptr, OnAnyPluginMessage);
        // ★ SMP HANDSHAKE — REGISTER AS EARLY AS THE PLUGIN CAN (2026-07-31).
        // This used to happen in our kPostLoad handler, which is a RACE we lose: SKSE loads
        // 'hdtsmp64' before 'PPB' (alphabetical), so if the engine dispatches MSG_STARTUP from
        // its own early handler it broadcasts into an empty room — and it never repeats.
        // Measured: FSMP init 23:06:23.686, our old registration 23:06:25.756, and the message
        // census recorded ZERO messages ever reaching us while BOTH sender names registered OK.
        // Registering here, inside SKSEPluginLoad, is strictly earlier than any message SKSE
        // can dispatch to anyone. Harmless if the engine is absent (the names simply do not
        // resolve, which is now logged rather than assumed).
        // FsmpLink::Register() RETIRED 2026-08-01 — a named registration is a no-op once the
        // wildcard has claimed our slot, and whichever ran first silently owned the sender.
        // OnAnyPluginMessage is now the single owner and fans out. Kept only for its receipts.
        FsmpLink::Register();
    }

    if (auto* ser = SKSE::GetSerializationInterface()) {
        ser->SetUniqueID('PPBB');
        ser->SetSaveCallback(PpbBreast::Softbody::Save);
        ser->SetLoadCallback(PpbBreast::Softbody::Load);
        ser->SetRevertCallback(PpbBreast::Softbody::Revert);
        logger::info("Co-save registered ('PPBB': the Havok breast's marker-spell ledger)");
    }

    // Papyrus bridge: PPB_Native.SetStatuePose (the A-pose statue spell backend) +
    // SetHeelFix / ToggleHeelFix. See Natives.cpp.
    if (auto* papyrus = SKSE::GetPapyrusInterface()) {
        papyrus->Register(PapyrusNatives::Register);
    }

    return true;
}
