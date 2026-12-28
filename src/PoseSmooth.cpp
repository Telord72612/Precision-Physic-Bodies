// PoseSmooth.cpp - filter for single-frame pose jumps (off)
#include "PCH.h"
#include "PoseSmooth.h"
#include "Tuning.h"
#include "PerfCut.h"
#include "FrameLanes.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace logger = SKSE::log;

namespace PoseSmooth
{
    namespace
    {

        std::atomic<std::uint64_t> g_frame{ 0 };

        struct Q { float x, y, z, w; };
        inline Q LoadQ(const RE::hkQsTransform& t) {
            alignas(16) float f[4];
            _mm_store_ps(f, t.rotation.vec.quad);
            return { f[0], f[1], f[2], f[3] };
        }
        inline void StoreQ(RE::hkQsTransform& t, const Q& q) {
            alignas(16) float f[4] = { q.x, q.y, q.z, q.w };
            t.rotation.vec.quad = _mm_load_ps(f);
        }
        struct V { float x, y, z; };
        inline V LoadT(const RE::hkQsTransform& t) {
            alignas(16) float f[4];
            _mm_store_ps(f, t.translation.quad);
            return { f[0], f[1], f[2] };
        }
        inline void StoreT(RE::hkQsTransform& t, const V& v) {
            alignas(16) float f[4];
            _mm_store_ps(f, t.translation.quad);
            f[0] = v.x; f[1] = v.y; f[2] = v.z;
            t.translation.quad = _mm_load_ps(f);
        }
        inline float Dot(const Q& a, const Q& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

        inline float AngDeg(const Q& a, const Q& b) {
            const float d = std::fabs(Dot(a, b));
            return d >= 1.f ? 0.f : 2.f * std::acos(d) * 57.29578f;
        }
        inline Q Nlerp(const Q& a, Q b, float t) {
            if (Dot(a, b) < 0.f) { b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w; }
            Q r{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
            const float n = std::sqrt(Dot(r, r));
            if (!(n > 1e-6f)) return a;
            r.x /= n; r.y /= n; r.z /= n; r.w /= n;
            return r;
        }
        inline float Dist(const V& a, const V& b) {
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        inline V Mid(const V& a, const V& b) { return { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f }; }
        inline V Lerp(const V& a, const V& b, float t) { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t }; }

        struct State {
            std::vector<RE::hkQsTransform> h0, h1;
            std::vector<RE::hkQsTransform> out;
            std::uint64_t lastFrame = 0;
            int           n         = 0;
            int           hist      = 0;

            std::uint32_t fixedRot = 0, fixedPos = 0, frames = 0;
            float         maxDeg = 0.f, maxU = 0.f;
        };
        std::mutex g_mx;
        std::unordered_map<std::uint32_t, std::unique_ptr<State>> g_state;

        constexpr int kDetBones = 7;
        constexpr const char* kDetName[kDetBones] = { "NPC Head [Head]", "NPC R Hand [RHnd]", "NPC L Hand [LHnd]", "NPC R Foot [Rft ]",
                                                      "NPC L Foot [Lft ]", "NPC Spine2 [Spn2]", "NPC Pelvis [Pelv]" };
        constexpr const char* kDetShort[kDetBones] = { "head", "Rhand", "Lhand", "Rfoot", "Lfoot", "spine2", "pelvis" };

        constexpr int         kRotBones = 6, kRotExtra = 4;
        constexpr const char* kRotName[kRotExtra]  = { "NPC R Calf [RClf]", "NPC L Calf [LClf]", "NPC R Thigh [RThg]", "NPC L Thigh [LThg]" };
        constexpr const char* kRotShort[kRotBones] = { "Rfoot", "Lfoot", "Rcalf", "Lcalf", "Rthigh", "Lthigh" };
        struct Det {
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::NiAVObject> node[kDetBones];
            RE::NiPointer<RE::NiAVObject> rotNode[kRotExtra];
            Q                             q[kRotBones][3]{};
            bool                          qOk[kRotBones][3]{};
            RE::NiAVObject*               rootSeen = nullptr;
            std::uint64_t                 resolvedAt = 0;
            V                             p[kDetBones][3]{};
            std::uint64_t                 sampleFrame = 0;
            int                           hist = 0;
            double                        lastEventS = -1.0;
            std::uint32_t                 events = 0;
            std::vector<float>            gaps;

            double                        lastPosS = -1.0, lastRotS = -1.0;
            bool                          lastPosSpike = false, lastRotSpike = false;
            int                           lastPosN = 0, lastRotN = 0;
            float                         lastPosWorst = 0.f, lastPosJump = 0.f, lastRotWorst = 0.f, lastRotJump = 0.f;
            std::string                   lastPosBones, lastRotBone, lastRotTurns;
        };
        std::unordered_map<std::uint32_t, Det> g_det;

        void RetireDet(Det& a_d) {
            bool any = static_cast<bool>(a_d.rootHold);
            for (const auto& n : a_d.node) any = any || static_cast<bool>(n);
            for (const auto& n : a_d.rotNode) any = any || static_cast<bool>(n);
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(a_d.rootHold);
            for (auto& n : a_d.node) t.Take(n);
            for (auto& n : a_d.rotNode) t.Take(n);
            FrameLanes::DeferRelease(std::move(t));
        }
        std::chrono::steady_clock::time_point g_t0 = std::chrono::steady_clock::now();
        double NowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count(); }
        double g_lastSummaryS = 0.0;
        std::uint32_t g_watchedPeak = 0;

        V RootRel(const RE::NiTransform& root, const RE::NiPoint3& w) {
            const float dx = w.x - root.translate.x, dy = w.y - root.translate.y, dz = w.z - root.translate.z;
            const auto& m = root.rotate.entry;
            const float s = root.scale > 1e-4f ? root.scale : 1.f;

            return { (m[0][0] * dx + m[1][0] * dy + m[2][0] * dz) / s,
                     (m[0][1] * dx + m[1][1] * dy + m[2][1] * dz) / s,
                     (m[0][2] * dx + m[1][2] * dy + m[2][2] * dz) / s };
        }

        bool RootRelQ(const RE::NiTransform& root, const RE::NiMatrix3& a_n, Q& a_q) {
            const auto& R = root.rotate.entry;
            const auto& N = a_n.entry;
            float       m[3][3];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) m[i][j] = R[0][i] * N[0][j] + R[1][i] * N[1][j] + R[2][i] * N[2][j];
            const float tr = m[0][0] + m[1][1] + m[2][2];
            Q           q{};
            if (tr > 0.f) {
                const float s = std::sqrt(tr + 1.f) * 2.f;
                q = { (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25f * s };
            } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
                const float s = std::sqrt(1.f + m[0][0] - m[1][1] - m[2][2]) * 2.f;
                q = { 0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s };
            } else if (m[1][1] > m[2][2]) {
                const float s = std::sqrt(1.f + m[1][1] - m[0][0] - m[2][2]) * 2.f;
                q = { (m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s };
            } else {
                const float s = std::sqrt(1.f + m[2][2] - m[0][0] - m[1][1]) * 2.f;
                q = { (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[1][0] - m[0][1]) / s };
            }
            const float len = std::sqrt(Dot(q, q));
            if (!std::isfinite(len) || !(len > 1e-6f)) return false;
            a_q = { q.x / len, q.y / len, q.z / len, q.w / len };
            return true;
        }
        float Median(std::vector<float> v) {
            if (v.empty()) return 0.f;
            std::sort(v.begin(), v.end());
            return v[v.size() / 2];
        }
    }

    void ApplyPose(RE::Actor* a_actor, RE::hkQsTransform* a_pose, int a_n, bool a_ragdolled)
    {
        if (!a_actor || !a_pose || a_n < 2 || a_n > 1024) return;
        const std::uint32_t id  = a_actor->GetFormID();
        const std::uint64_t cur = g_frame.load(std::memory_order_relaxed);
        const float thrDeg = ObjectHold::PoseSpikeDeg();
        const float thrU   = ObjectHold::PoseSpikeU();
        const float tauMs  = ObjectHold::PoseSmoothMs();

        std::lock_guard lk(g_mx);
        auto& sp = g_state[id];
        if (!sp) sp = std::make_unique<State>();
        State& s = *sp;
        auto rawCopy = [&](std::vector<RE::hkQsTransform>& dst) { dst.assign(a_pose, a_pose + a_n); };

        if (a_ragdolled) { s.n = 0; s.hist = 0; s.lastFrame = cur; return; }

        if (s.n == a_n && s.lastFrame == cur && s.hist >= 2 && static_cast<int>(s.out.size()) == a_n) {
            for (int i = 1; i < a_n; ++i) a_pose[i] = s.out[i];
            return;
        }

        if (s.n != a_n || s.lastFrame + 1 != cur) {
            s.n = a_n; s.hist = 1; s.lastFrame = cur;
            rawCopy(s.h1); rawCopy(s.out); s.h0 = s.h1;
            return;
        }
        s.lastFrame = cur;
        if (s.hist < 2) {
            s.h0 = s.h1; rawCopy(s.h1); s.hist = 2;
            rawCopy(s.out);
            return;
        }
        ++s.frames;
        const float a = tauMs > 0.5f ? 1.f - std::exp(-RE::GetSecondsSinceLastFrame() * 1000.f / tauMs) : 1.f;
        for (int i = 1; i < a_n; ++i) {
            const RE::hkQsTransform in = a_pose[i];
            const RE::hkQsTransform& p1 = s.h1[i];
            const RE::hkQsTransform& p0 = s.h0[i];
            RE::hkQsTransform est = p1;

            const Q q0 = LoadQ(p0), q1 = LoadQ(p1), q2 = LoadQ(in);
            const float d01 = AngDeg(q0, q1), d12 = AngDeg(q1, q2), d02 = AngDeg(q0, q2);
            if (d01 > thrDeg && d12 > thrDeg && d02 < 0.5f * thrDeg) {
                StoreQ(est, Nlerp(q0, q2, 0.5f));
                ++s.fixedRot; s.maxDeg = (std::max)(s.maxDeg, (std::min)(d01, d12));
            }

            const V v0 = LoadT(p0), v1 = LoadT(p1), v2 = LoadT(in);
            const float e01 = Dist(v0, v1), e12 = Dist(v1, v2), e02 = Dist(v0, v2);
            if (e01 > thrU && e12 > thrU && e02 < 0.5f * thrU) {
                StoreT(est, Mid(v0, v2));
                ++s.fixedPos; s.maxU = (std::max)(s.maxU, (std::min)(e01, e12));
            }

            if (a < 0.999f && static_cast<int>(s.out.size()) == a_n) {
                StoreQ(est, Nlerp(LoadQ(s.out[i]), LoadQ(est), a));
                StoreT(est, Lerp(LoadT(s.out[i]), LoadT(est), a));
            }
            s.h0[i] = p1;
            s.h1[i] = in;
            s.out[i] = est;
            a_pose[i] = est;
        }
        s.h0[0] = s.h1[0]; s.h1[0] = a_pose[0]; s.out[0] = a_pose[0];
    }

    void OnFrame()
    {
        const std::uint64_t f = g_frame.fetch_add(1, std::memory_order_relaxed) + 1;
        const double now = NowS();

        if ((f % 900) == 0) {
            std::lock_guard lk(g_mx);
            for (auto it = g_state.begin(); it != g_state.end();)
                it = (it->second && it->second->lastFrame + 900 < f) ? g_state.erase(it) : std::next(it);
        }

        const bool det = ObjectHold::PoseSpikeLogOn();
        if (!det) {
            if (!g_det.empty()) {
                for (auto& kv : g_det) RetireDet(kv.second);
                g_det.clear();
            }
        }
        else {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* pl     = RE::ProcessLists::GetSingleton();
            if (player && pl) {
                const float range = ObjectHold::PoseSpikeRangeU();
                const float kink  = ObjectHold::PoseSpikeKinkU();
                const auto  ppos  = player->GetPosition();
                std::uint32_t watched = 0;
                for (auto& h : pl->highActorHandles) {
                    auto ap = h.get();
                    RE::Actor* a = ap.get();
                    if (!a || a == player || !a->Is3DLoaded()) continue;
                    if (a->GetPosition().GetDistance(ppos) > range) continue;
                    auto* root = a->Get3D();
                    if (!root) continue;
                    const std::uint32_t id = a->GetFormID();
                    Det& d = g_det[id];

                    bool stale = d.rootSeen != root || f - d.resolvedAt > 180;
                    for (int b = 0; !stale && b < kDetBones; ++b)
                        if (d.node[b] && !d.node[b]->parent) stale = true;
                    if (stale) {
                        RetireDet(d);
                        for (int b = 0; b < kDetBones; ++b)
                            d.node[b].reset(root->GetObjectByName(RE::BSFixedString(kDetName[b])));
                        for (int b = 0; b < kRotExtra; ++b)
                            d.rotNode[b].reset(root->GetObjectByName(RE::BSFixedString(kRotName[b])));
                        if (d.rootSeen != root) d.hist = 0;
                        d.rootSeen = root; d.resolvedAt = f;
                        d.rootHold.reset(root);
                    }
                    ++watched;

                    if (d.hist > 0 && d.sampleFrame + 1 != f) d.hist = 0;
                    d.sampleFrame = f;
                    const RE::NiTransform rt = root->world;
                    for (int b = 0; b < kDetBones; ++b) {
                        d.p[b][0] = d.p[b][1]; d.p[b][1] = d.p[b][2];
                        d.p[b][2] = d.node[b] ? RootRel(rt, d.node[b]->world.translate) : V{};
                    }

                    for (int b = 0; b < kRotBones; ++b) {
                        d.q[b][0] = d.q[b][1]; d.q[b][1] = d.q[b][2];
                        d.qOk[b][0] = d.qOk[b][1]; d.qOk[b][1] = d.qOk[b][2];
                        const RE::NiAVObject* rn = b < 2 ? d.node[3 + b].get() : d.rotNode[b - 2].get();
                        d.qOk[b][2] = rn && RootRelQ(rt, rn->world.rotate, d.q[b][2]);
                    }
                    if (d.hist < 3) { ++d.hist; continue; }

                    float worst = 0.f; int nBad = 0; std::string bones; bool anySpike = false;
                    float worstJump = 0.f;
                    for (int b = 0; b < kDetBones; ++b) {
                        if (!d.node[b]) continue;
                        const V& p0 = d.p[b][0]; const V& p1 = d.p[b][1]; const V& p2 = d.p[b][2];
                        const V mid = Mid(p0, p2);
                        const float dd = Dist(p1, mid);
                        if (dd <= kink) continue;
                        ++nBad;
                        if (!bones.empty()) bones += ' ';
                        bones += kDetShort[b];
                        if (dd > worst) { worst = dd; worstJump = Dist(p0, p1); }
                        if (Dist(p0, p2) < dd) anySpike = true;
                    }
                    if (nBad > 0) {
                        const double gap = d.lastEventS >= 0.0 ? now - d.lastEventS : -1.0;
                        d.lastEventS = now; ++d.events;
                        if (gap > 0.0 && d.gaps.size() < 512) d.gaps.push_back(static_cast<float>(gap));
                        d.lastPosS = now; d.lastPosSpike = anySpike; d.lastPosN = nBad; d.lastPosWorst = worst; d.lastPosJump = worstJump; d.lastPosBones = bones;
                        const char* nm = a->GetDisplayFullName();
                        logger::info("POSESPIKE {:08X} '{}' frame {}: {} on {} of {} bones [{}] - worst {:.2f}u off the line between its "
                                     "neighbours (jumped {:.2f}u) | {} since her last | smoother {}",
                                     id, nm ? nm : "", f - 1, anySpike ? "SPIKE (out and back)" : "KINK (stall / catch-up)", nBad,
                                     kDetBones, bones, worst, worstJump,
                                     gap > 0.0 ? fmt::format("{:.2f}s", gap) : std::string("first"),
                                     ObjectHold::PoseSmoothOn() ? "ON" : "off");
                    }

                    {
                        const float thrDeg = ObjectHold::PoseSpikeDeg();
                        float       rWorst = 0.f, rJump = 0.f;
                        int         rBad = 0;
                        bool        rSpike = false;
                        std::string rBones, turns;
                        const char* rWorstName = "";

                        const int trim = PerfCut::Mode(ObjectHold::g_tune.perfSmall);
                        for (int b = 0; b < kRotBones; ++b) {
                            if (!(d.qOk[b][0] && d.qOk[b][1] && d.qOk[b][2])) {
                                if (trim != 1) turns += fmt::format("{}{} -", turns.empty() ? "" : ", ", kRotShort[b]);
                                continue;
                            }
                            const Q& q0 = d.q[b][0]; const Q& q1 = d.q[b][1]; const Q& q2 = d.q[b][2];
                            if (trim != 1) turns += fmt::format("{}{} {:.1f}", turns.empty() ? "" : ", ", kRotShort[b], AngDeg(q1, q2));
                            const float dd = AngDeg(q1, Nlerp(q0, q2, 0.5f));
                            if (!(dd > thrDeg)) continue;
                            ++rBad;
                            if (!rBones.empty()) rBones += ' ';
                            rBones += kRotShort[b];
                            if (dd > rWorst) { rWorst = dd; rJump = AngDeg(q0, q1); rWorstName = kRotShort[b]; }
                            if (AngDeg(q0, q2) < dd) rSpike = true;
                        }
                        if (rBad > 0 && trim) {
                            std::string t2;
                            for (int b = 0; b < kRotBones; ++b)
                                if (!(d.qOk[b][0] && d.qOk[b][1] && d.qOk[b][2])) t2 += fmt::format("{}{} -", t2.empty() ? "" : ", ", kRotShort[b]);
                                else t2 += fmt::format("{}{} {:.1f}", t2.empty() ? "" : ", ", kRotShort[b], AngDeg(d.q[b][1], d.q[b][2]));
                            if (trim == 1) turns = std::move(t2);
                            else PerfCut::Count(PerfCut::kSmall, 1, turns != t2 ? 1 : 0);
                        }
                        if (rBad > 0) {
                            d.lastRotS = now; d.lastRotSpike = rSpike; d.lastRotN = rBad; d.lastRotWorst = rWorst; d.lastRotJump = rJump;
                            d.lastRotBone = rWorstName; d.lastRotTurns = turns;
                            const char* nm = a->GetDisplayFullName();
                            logger::info("POSESPIKE ROT {:08X} '{}' frame {}: {} on {} of {} bones [{}] - worst {} {:.1f} deg off the turn halfway between its "
                                         "neighbours (it turned {:.1f} deg in one frame) | each bone's turn t-1 -> t (deg): {} | poseSpikeDeg {:.1f}",
                                         id, nm ? nm : "", f - 1, rSpike ? "SPIKE (out and back)" : "KINK (stall / catch-up)", rBad, kRotBones, rBones,
                                         rWorstName, rWorst, rJump, turns, thrDeg);
                        }
                    }
                }
                g_watchedPeak = (std::max)(g_watchedPeak, watched);

                for (auto& [did, d] : g_det)
                    if (d.sampleFrame != f && d.rootHold) {
                        RetireDet(d);
                        for (auto& n : d.node) n.reset();
                        for (auto& n : d.rotNode) n.reset();
                        d.rootHold.reset();
                        d.rootSeen = nullptr;
                        d.hist     = 0;
                    }

                if ((f % 900) == 450)
                    for (auto it = g_det.begin(); it != g_det.end();)
                        if (f - it->second.sampleFrame > 900) {
                            RetireDet(it->second);
                            it = g_det.erase(it);
                        } else
                            it = std::next(it);
            }
        }

        if (det && now - g_lastSummaryS >= 10.0) {
            g_lastSummaryS = now;
            std::uint32_t evAll = 0, actorsEv = 0; std::string top;
            for (auto& [id, d] : g_det) {
                if (!d.events) continue;
                evAll += d.events; ++actorsEv;
                auto* form = RE::TESForm::LookupByID(id);
                auto* a    = form ? form->As<RE::Actor>() : nullptr;
                const char* nm = a ? a->GetDisplayFullName() : nullptr;
                top += fmt::format(" | {:08X} '{}' {} event(s), median gap {:.2f}s", id, nm ? nm : "", d.events, Median(d.gaps));
                d.events = 0; d.gaps.clear();
            }
            std::uint32_t sm = 0, smRot = 0, smPos = 0; float mDeg = 0.f, mU = 0.f;
            {
                std::lock_guard lk(g_mx);
                for (auto& [id, s] : g_state) {
                    if (!s) continue;
                    if (s->fixedRot || s->fixedPos) ++sm;
                    smRot += s->fixedRot; smPos += s->fixedPos;
                    mDeg = (std::max)(mDeg, s->maxDeg); mU = (std::max)(mU, s->maxU);
                    s->fixedRot = s->fixedPos = s->frames = 0; s->maxDeg = s->maxU = 0.f;
                }
            }
            logger::info("POSESPIKE SUMMARY 10s: watched up to {} NPC(s) within {:.0f}u; {} drawn-pose event(s) on {} NPC(s){} || POSESMOOTH "
                         "(poseSmooth {}): {} bone rotation(s) + {} translation(s) replaced on {} NPC(s) (largest {:.1f} deg / {:.2f}u)",
                         g_watchedPeak, ObjectHold::PoseSpikeRangeU(), evAll, actorsEv, top, ObjectHold::PoseSmoothOn() ? "ON" : "off",
                         smRot, smPos, sm, mDeg, mU);
            g_watchedPeak = 0;
        }
    }

    std::string LastSpikeText(std::uint32_t a_id)
    {
        if (!ObjectHold::PoseSpikeLogOn())
            return "the POSESPIKE detector is off (poseSpikeLog 0, a DIAGNOSTIC switch): no drawn-pose event is kept - the windmill line is PPB's own leg measure";
        const auto it = g_det.find(a_id);
        if (it == g_det.end())
            return fmt::format("not watched by the POSESPIKE detector (not within poseSpikeRangeU {:.0f} u of you, or no 3D)", ObjectHold::PoseSpikeRangeU());
        const Det&   d   = it->second;
        const double now = NowS();
        std::string  t   = d.lastPosS < 0.0 ? std::string("no POSESPIKE (position) event kept")
                                            : fmt::format("last POSESPIKE {:.1f} s ago: {} on {} bone(s) [{}], worst {:.2f} u off the line between its neighbours (jumped "
                                                          "{:.2f} u)", now - d.lastPosS, d.lastPosSpike ? "SPIKE" : "KINK", d.lastPosN, d.lastPosBones, d.lastPosWorst,
                                                          d.lastPosJump);
        t += d.lastRotS < 0.0 ? std::string(" | no POSESPIKE ROT event kept")
                              : fmt::format(" | last POSESPIKE ROT {:.1f} s ago: {} on {} of 6 bones, worst {} {:.1f} deg off the turn halfway between its neighbours (it "
                                            "turned {:.1f} deg in one frame); each bone's turn t-1 -> t (deg): {}", now - d.lastRotS, d.lastRotSpike ? "SPIKE" : "KINK",
                                            d.lastRotN, d.lastRotBone, d.lastRotWorst, d.lastRotJump, d.lastRotTurns);
        return t;
    }

    void ClearOnLoad()
    {
        {
            std::lock_guard lk(g_mx);
            g_state.clear();
        }
        g_det.clear();
    }
}
