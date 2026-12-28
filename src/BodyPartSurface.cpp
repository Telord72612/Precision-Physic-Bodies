// BodyPartSurface.cpp - the fixed touch surface of the body parts
#include "PCH.h"
#include "BodyPartSurface.h"
#include "CapFix.h"
#include "CapsuleDescriptor.h"
#include "GenitalProbe.h"
#include "NpcFingerTest.h"

#include "PpbTouchAPI.h"
#include "PpbApi.h"
#include "DressGate.h"
#include "Tuning.h"
#include "lips/HavokLips.h"
#include "breast/OwnSkin.h"

namespace BodyPartSurface {

    namespace {
        namespace CD = CapsuleDescriptor;
        constexpr int kSlots = 12;
#include "breast/MouthV2Desc.inc"
#include "breast/MouthV3Desc.inc"
#include "breast/MouthV4Desc.inc"

        const MouthV2Row* MouthV2Of(const CD::FamilyDesc* a_nf, const CD::PartRef& a_pr)
        {
            if (!a_nf || a_nf->id != CD::Family::HumanF || !a_pr.part || a_pr.part->part != CD::BodyPart::Mouth || !a_pr.cap) return nullptr;
            if (!PpbBreast::OwnSkin::LipCapsV2()) return nullptr;
            if (PpbBreast::OwnSkin::LipCapsV4()) {
                for (const auto& r : kMouthV4)
                    if (r.role == a_pr.cap->role) return &r;
                return nullptr;
            }
            if (PpbBreast::OwnSkin::LipCapsV3()) {
                for (const auto& r : kMouthV3)
                    if (r.role == a_pr.cap->role) return &r;
                return nullptr;
            }
            for (const auto& r : kMouthV2)
                if (r.role == a_pr.cap->role) return &r;
            return nullptr;
        }

        struct Frame {
            int   st = 0;
            float p[3]{};
            float R[9]{};
        };
        void BodyFrame(RE::Actor* a_actor, int a_slot, Frame& a_f)
        {
            a_f.st = GrabDiag::SlotBodyPoseU(a_actor, a_slot, a_f.p, a_f.R) ? 1 : -1;
        }
        void NodeFrame(RE::Actor* a_actor, const char* a_name, Frame& a_f)
        {
            a_f.st = -1;
            auto* root = (a_actor && a_name) ? a_actor->Get3D() : nullptr;
            auto* nd   = root ? root->GetObjectByName(RE::BSFixedString(a_name)) : nullptr;
            if (!nd) return;
            const RE::NiTransform& W = nd->world;
            a_f.p[0] = W.translate.x;
            a_f.p[1] = W.translate.y;
            a_f.p[2] = W.translate.z;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) a_f.R[i * 3 + j] = W.rotate.entry[i][j];
            a_f.st = 1;
        }
        void Place(const Frame& a_f, const float a_l[3], float a_s, float a_out[3])
        {
            for (int i = 0; i < 3; ++i)
                a_out[i] = a_f.p[i] + (a_f.R[i * 3 + 0] * a_l[0] + a_f.R[i * 3 + 1] * a_l[1] + a_f.R[i * 3 + 2] * a_l[2]) * a_s;
        }

        float ScaleOf(RE::Actor* a_actor)
        {
            const float s = GrabDiag::CapsuleScaleOf(a_actor);
            return (s > 0.f) ? s : 1.f;
        }

        struct GenState {
            bool asked   = false;
            bool exposed = false;
            bool rig     = false;
            bool tailAsked = false;
            bool tailLive  = false;
            bool dgAsked   = false;
            bool dgVag     = false;
            bool dgAnal    = false;
            bool  pfAsked  = false;
            bool  pfOn     = false;
            float pfR[9]{};
            float pfO[3]{};
            bool  mfAsked = false;
            bool  mfOn    = false;
            float mfD[12][3]{};
            float mfMid[3]{};
        };

        const float* MouthFit(RE::Actor* a_actor, const CD::FamilyDesc* a_nf, const CD::PartRef& a_pr, GenState& a_g)
        {
            if (!a_actor || !a_nf || a_nf->id != CD::Family::HumanF || !a_pr.part || a_pr.part->part != CD::BodyPart::Mouth || !a_pr.cap) return nullptr;
            const float key = ObjectHold::g_tune.mouthFitHer;
            if (std::isfinite(key) && key < 0.5f) return nullptr;
            if (!a_g.mfAsked) {
                a_g.mfAsked = true;
                a_g.mfOn    = PpbLips::MouthFitOf(a_actor->GetFormID(), a_g.mfD, a_g.mfMid);
            }
            if (!a_g.mfOn) return nullptr;
            static_assert(sizeof(kMouthV4) / sizeof(kMouthV4[0]) == 14, "kMouthV4: her 12 lips (U1-U6, D1-D6: the lip bones' order), then her 2 sensors");
            for (int i = 0; i < 14; ++i)
                if (kMouthV4[i].role == a_pr.cap->role) return i < 12 ? a_g.mfD[i] : a_g.mfMid;
            return nullptr;
        }

        void AskPelvis(RE::Actor* a_actor, GenState& a_g)
        {
            if (a_g.pfAsked) return;
            a_g.pfAsked = true;
            a_g.pfOn    = GrabDiag::PelvisFollowAny() && GrabDiag::PelvisFollowPartTurn(a_actor, a_g.pfR, a_g.pfO);
        }

        void PelvisTurnLocal(const GenState& a_g, const float a_l[3], float a_s, float a_out[3])
        {
            const float d[3] = { a_l[0] * a_s - a_g.pfO[0], a_l[1] * a_s - a_g.pfO[1], a_l[2] * a_s - a_g.pfO[2] };
            for (int i = 0; i < 3; ++i)
                a_out[i] = (a_g.pfO[i] + a_g.pfR[i * 3 + 0] * d[0] + a_g.pfR[i * 3 + 1] * d[1] + a_g.pfR[i * 3 + 2] * d[2]) / a_s;
        }
        void AskGen(RE::Actor* a_actor, GenState& a_g)
        {
            if (a_g.asked) return;
            a_g.asked   = true;

            a_g.exposed = GenitalProbe::IsExposed(a_actor);
            a_g.rig     = a_g.exposed && NpcFinger::GarmentChords(a_actor->GetFormID(), 2) > 0;
        }

        void AskTail(RE::Actor* a_actor, GenState& a_g)
        {
            if (a_g.tailAsked) return;
            a_g.tailAsked = true;
            const int tbl = NpcFinger::GarmentTable(a_actor->GetFormID(), 0);
            if (tbl != 0 && tbl != 5) return;
            a_g.tailLive = NpcFinger::VanillaTailWorn(a_actor);
        }

        void AskDress(RE::Actor* a_actor, GenState& a_g)
        {
            if (a_g.dgAsked) return;
            a_g.dgAsked = true;
            a_g.dgVag   = DressGate::TouchDark(a_actor, DressGate::kVaginal);
            a_g.dgAnal  = DressGate::TouchDark(a_actor, DressGate::kAnal);
        }

        bool Live(RE::Actor* a_actor, const CD::PartDesc& a_p, const CD::PartCapsule& a_c, GenState& a_g)
        {
            if (!(a_c.flags & CD::kFallbackTouch) || (a_c.flags & (CD::kInternal | CD::kNoTouch))) return false;
            switch (a_p.part) {
            case CD::BodyPart::Mouth:
                return true;
            case CD::BodyPart::Vaginal:
                AskDress(a_actor, a_g);
                return !a_g.dgVag;
            case CD::BodyPart::Anal:
                AskDress(a_actor, a_g);
                return !a_g.dgAnal;
            case CD::BodyPart::Shlong:
                AskGen(a_actor, a_g);
                if (!a_g.exposed) return false;
                return !(a_g.rig && a_c.set == CD::PartSet::ShlongShaft);
            case CD::BodyPart::Tail:
                AskTail(a_actor, a_g);
                return a_g.tailLive;
            default:
                return false;
            }
        }

        bool World(RE::Actor* a_actor, const CD::FamilyDesc* a_nf, const CD::PartRef& a_pr, Frame& a_body, Frame* a_nodes,
                   float a_s, float a_aOut[3], float a_bOut[3], float* a_rOut, GenState& a_g)
        {
            const float* la = a_pr.cap->a;
            const float* lb = a_pr.cap->b;
            float        lr = a_pr.cap->r;
            if (const MouthV2Row* v2 = MouthV2Of(a_nf, a_pr)) { la = v2->a; lb = v2->b; lr = v2->r; }
            const Frame* f  = nullptr;
            float        pfa[3], pfb[3];
            float        mfa[3], mfb[3];
            if (const float* mv = MouthFit(a_actor, a_nf, a_pr, a_g)) {
                for (int j = 0; j < 3; ++j) { mfa[j] = la[j] + mv[j]; mfb[j] = lb[j] + mv[j]; }
                la = mfa;
                lb = mfb;
            }
            if (const CD::PartRide* ride = CD::RideOf(a_nf, a_pr.part, a_pr.index)) {
                if (ride->node < 0 || ride->node >= CD::kRideNodeCount) return false;
                Frame& nfr = a_nodes[ride->node];
                if (nfr.st == 0) NodeFrame(a_actor, CD::RideNodeName(ride->node), nfr);
                if (nfr.st < 0) return false;
                la = ride->a;
                lb = ride->b;
                f  = &nfr;
            } else {
                if (a_body.st == 0) BodyFrame(a_actor, a_pr.part->carrierSlot, a_body);
                if (a_body.st < 0) return false;
                f = &a_body;

                if ((a_pr.part->part == CD::BodyPart::Vaginal || a_pr.part->part == CD::BodyPart::Anal) && a_pr.part->carrierSlot == 11 && a_s > 0.f) {
                    AskPelvis(a_actor, a_g);
                    if (a_g.pfOn) {
                        PelvisTurnLocal(a_g, la, a_s, pfa);
                        PelvisTurnLocal(a_g, lb, a_s, pfb);
                        la = pfa;
                        lb = pfb;
                    }
                }
            }
            Place(*f, la, a_s, a_aOut);
            Place(*f, lb, a_s, a_bOut);
            if (a_rOut) *a_rOut = lr * a_s;
            return true;
        }
    }

    int Collect(RE::Actor* a_actor, const CD::FamilyDesc* a_nf, int a_slot, Cap* a_out, int a_max)
    {
        if (!a_actor || !a_nf || !a_out || a_max <= 0) return 0;
        if (PpbApi::IsExcludedActor(a_actor)) return 0;
        const int end = CD::PartAddressEnd(a_nf, a_slot);
        if (end <= 0) return 0;
        const int begin = (a_slot >= 0 && a_slot < kSlots)                ? static_cast<int>(a_nf->slots[a_slot].count)
                        : a_slot == static_cast<int>(PPBAPI::kSlotTail) ? CD::kTailPartChildBase
                                                                        : CD::kGenPartChildBase;
        Frame    body;
        Frame    nodes[CD::kRideNodeCount];
        GenState g;
        const float s = ScaleOf(a_actor);
        int n = 0;
        for (int child = begin; child < end && n < a_max; ++child) {
            CD::PartRef pr;
            if (!CD::PartAt(a_nf, a_slot, false, child, pr)) continue;
            if (!Live(a_actor, *pr.part, *pr.cap, g)) continue;
            Cap& c = a_out[n];
            if (!World(a_actor, a_nf, pr, body, nodes, s, c.a, c.b, &c.r, g)) continue;
            c.slot  = a_slot;
            c.child = child;
            ++n;
        }
        return n;
    }

    bool ReadAddressU(RE::Actor* a_actor, const CD::FamilyDesc* a_nf, int a_slot, bool a_left, int a_child,
                      float a_aOut[3], float a_bOut[3], float* a_rOut)
    {
        if (!a_actor || !a_nf) return false;
        if (PpbApi::IsExcludedActor(a_actor)) return false;
        CD::PartRef pr;
        if (!CD::PartAt(a_nf, a_slot, a_left, a_child, pr)) return false;
        GenState g;
        if (!Live(a_actor, *pr.part, *pr.cap, g)) return false;
        Frame body;
        Frame nodes[CD::kRideNodeCount];
        return World(a_actor, a_nf, pr, body, nodes, ScaleOf(a_actor), a_aOut, a_bOut, a_rOut, g);
    }

    bool ReadCapsuleU(RE::Actor* a_actor, const CD::FamilyDesc* a_nf, int a_slot, bool a_left, int a_child,
                      float a_aOut[3], float a_bOut[3], float* a_rOut)
    {
        if (GrabDiag::ReadCapsuleWorldUSide(a_actor, a_slot, a_left, a_child, a_aOut, a_bOut, a_rOut)) return true;
        return a_nf && ReadAddressU(a_actor, a_nf, a_slot, a_left, a_child, a_aOut, a_bOut, a_rOut);
    }
}
