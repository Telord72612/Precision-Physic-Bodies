// Example for Precision Physic Bodies (PPB): an SKSE plugin that hears every touch. See INTEGRATION.md.
// Copy src/PpbTouchAPI.h into your project. Nothing else of PPB is needed, not even to be installed.
#include "PpbTouchAPI.h"

#include <format>
#include <string>

namespace PpbExample {

    PPBAPI::IPpbTouchInterface1* g_ppb = nullptr;

    // The six answers of one touch, as one sentence.
    std::string Sentence(const PPBAPI::PpbTouchContact& c)
    {
        using namespace PPBAPI;

        // WITH WHAT
        std::string what;
        switch (c.sourceKind) {
        case kSourceFinger:  what = "finger";                  break;
        case kSourcePalm:    what = "palm";                    break;
        case kSourceFist:    what = "fist";                    break;
        case kSourceGrab:    what = "hand, holding";           break;
        case kSourceWeapon:                                               // the name of the weapon
        case kSourceObject:                                               // or of the thing in the hand
        case kSourceGenital:
        case kSourceHead:                                                 // "mouth", "face" or "head"
        case kSourceFluid:   what = c.sourceName;              break;
        default:             what = "hand";                    break;
        }
        if (c.sourceKind <= kSourceGrab)                                  // only a hand is left or right
            what = (c.wand == kWandLeft ? "left " : "right ") + what;
        if (ContactTouchWord(c) == kTouchGentle) what = "gentle " + what;  // most touches have no word,
        if (ContactTouchWord(c) == kTouchFirm)   what = "firm " + what;    // a grab and a weapon never do

        // WHERE 1 (both words), WHERE 2, DURATION
        return std::format("{:08X}: {} on {} [{} / {}], {:.2f} s", c.actorFormId, what, c.bodyPart,
            g_ppb->AreaName(ContactArea(c)), g_ppb->SubRegionName(c.subRegion), c.durationS);
    }

    // Main thread. The contact is only valid during this call: copy what you keep.
    void OnTouch(const PPBAPI::PpbTouchContact* c, int phase)
    {
        if (!c || phase != PPBAPI::kPhaseEnd) return;                     // this example speaks once, at the end
        if (PPBAPI::ContactIsChild(*c)) return;                           // a child: plain words only, nothing adult
        SKSE::log::info("{}", Sentence(*c));
    }

    // Call this once, from your SKSE message handler, at kPostLoad or later.
    void Connect()
    {
        if (g_ppb) return;
        PPBAPI::PpbMessage msg{};
        SKSE::GetMessagingInterface()->Dispatch(PPBAPI::PpbMessage::kGetTouchInterface, &msg, sizeof(msg), "PPB");
        if (msg.GetApiFunction)
            g_ppb = static_cast<PPBAPI::IPpbTouchInterface1*>(msg.GetApiFunction(1));
        if (!g_ppb) {
            SKSE::log::info("PPB is not installed");
            return;
        }
        // 20112 = PPB 3.0.0. AreaName (used above) does not exist in an old PPB: calling it there is a crash.
        if (g_ppb->GetBuildNumber() < 20112) {
            g_ppb = nullptr;
            SKSE::log::info("PPB is too old");
            return;
        }
        g_ppb->AddTouchCallback(&OnTouch);
    }
}
