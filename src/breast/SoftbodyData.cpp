// SoftbodyData.cpp - reads the breast's body list
#include "SoftbodyData.h"
#include "OwnSkinMap.h"

namespace PpbBreast {

    namespace {
        using namespace BreastFit;

        std::unordered_map<std::string, std::unique_ptr<SoftbodyDef>> g_defs;
        std::unordered_set<std::string> g_failed;

        std::filesystem::path PathOf(const std::string& a_name) {
            return std::filesystem::path("Data/SKSE/Plugins/PPB/HavokBreast") / (a_name + ".hsb");
        }
        std::string Trim(std::string s) {
            const auto a = s.find_first_not_of(" \t\r\n");
            if (a == std::string::npos) return {};
            const auto b = s.find_last_not_of(" \t\r\n");
            return s.substr(a, b - a + 1);
        }
        std::vector<std::string> Split(const std::string& s, char sep) {
            std::vector<std::string> out;
            std::string cur;
            for (char c : s) {
                if (c == sep) { out.push_back(Trim(cur)); cur.clear(); }
                else cur.push_back(c);
            }
            out.push_back(Trim(cur));
            return out;
        }
        bool Floats(const std::string& s, float* out, int n) {
            std::istringstream is(s);
            for (int i = 0; i < n; ++i)
                if (!(is >> out[i]) || !std::isfinite(out[i])) return false;
            std::string extra;
            return !(is >> extra);
        }

        std::string PpbNameOf(char a_side, int a_body) {
            const int r = a_body == 0 ? 24 : StageOf(a_body) * 8 + StrandOf(a_body);
            char      ppb[32]{}, soft[32]{};
            int       side = 0, ring = 0;
            OwnSkinMap::ClassicName((a_side == 'R' ? 25 : 0) + r, ppb, soft, side, ring);
            return ppb;
        }
        constexpr const char* kOldFile = "this is an OLDER breast data file (it names GT Softbody's bones): install the Softbody_Havok.hsb that came with this PPB.dll - no Havok breast is built with it";

        bool Resolve(SbBreast& a_b, const std::array<bool, kStrands>& a_rootSeen, const std::array<bool, kBodies>& a_defSeen, std::string& a_why) {
            const std::string where = fmt::format("breast {}", a_b.side);
            for (int k = 0; k < kStrands; ++k)
                if (!a_rootSeen[k]) { a_why = fmt::format("{}: no root line for strand {}", where, k + 1); return false; }
            for (int i = 0; i < kBodies; ++i)
                if (!a_defSeen[i]) { a_why = fmt::format("{}: no default line for body {}", where, i); return false; }
            a_b.boneOfBody.fill(-1);
            for (int i = 0; i < static_cast<int>(a_b.bones.size()); ++i) {
                auto& bn = a_b.bones[i];
                if (bn.body < 0 || bn.body >= kBodies) { a_why = fmt::format("{}: bone '{}' rides body {} (0..{} expected)", where, bn.bone, bn.body, kBodies - 1); return false; }
                if (const std::string own = PpbNameOf(a_b.side, bn.body); bn.bone != own) { a_why = fmt::format("{}: the bone of body {} is named '{}' ('{}' expected)", where, bn.body, bn.bone, own); return false; }
                if (a_b.boneOfBody[bn.body] >= 0) { a_why = fmt::format("{}: two bones ride body {}", where, bn.body); return false; }
                if (bn.mass <= 0.f || bn.inertia <= 0.f) { a_why = fmt::format("{}: bone '{}' mass/inertia <= 0", where, bn.bone); return false; }
                a_b.boneOfBody[bn.body] = i;
            }
            for (int i = 0; i < kBodies; ++i)
                if (a_b.boneOfBody[i] < 0) { a_why = fmt::format("{}: no bone rides body {}", where, i); return false; }

            if (a_b.writeOrder.size() != a_b.bones.size()) { a_why = fmt::format("{}: writeorder has {} bones, {} bone lines", where, a_b.writeOrder.size(), a_b.bones.size()); return false; }
            std::unordered_map<std::string, int> itemOf;
            for (int k = 0; k < static_cast<int>(a_b.writeOrder.size()); ++k) {
                auto& it = a_b.writeOrder[k];
                if (itemOf.count(it.bone)) { a_why = fmt::format("{}: '{}' twice in writeorder", where, it.bone); return false; }
                for (int i = 0; i < static_cast<int>(a_b.bones.size()); ++i)
                    if (a_b.bones[i].bone == it.bone) { it.boneIdx = i; it.body = a_b.bones[i].body; it.parentName = a_b.bones[i].skelParent; }
                if (it.boneIdx < 0) { a_why = fmt::format("{}: writeorder bone '{}' has no bone line", where, it.bone); return false; }
                const auto p = itemOf.find(it.parentName);
                it.parentItem = p == itemOf.end() ? -1 : p->second;
                itemOf[it.bone] = k;
            }

            for (int k = 0; k < static_cast<int>(a_b.writeOrder.size()); ++k) {
                const auto& it = a_b.writeOrder[k];
                if (it.parentItem >= 0) continue;
                for (int j = k + 1; j < static_cast<int>(a_b.writeOrder.size()); ++j)
                    if (a_b.writeOrder[j].bone == it.parentName) { a_why = fmt::format("{}: '{}' is written after its child '{}'", where, it.parentName, it.bone); return false; }
                bool isRoot = false;
                for (const auto& r : a_b.rootBones) isRoot |= r == it.parentName;
                if (!isRoot) { a_why = fmt::format("{}: '{}' hangs from '{}', which is neither written nor a strand root", where, it.bone, it.parentName); return false; }
            }
            return true;
        }

        std::unique_ptr<SoftbodyDef> Load(const std::string& a_name, std::string& a_why) {
            const auto path = PathOf(a_name);
            std::ifstream f(path);
            if (!f) { a_why = "cannot open " + path.string(); return nullptr; }
            auto def = std::make_unique<SoftbodyDef>();
            def->name = a_name;
            SbBreast* cur = nullptr;
            std::array<bool, kStrands> rootSeen{};
            std::array<bool, kBodies>  defSeen{};
            int version = 0;
            bool ownBones = false;
            std::string line;
            int lineNo = 0;
            auto close = [&]() -> bool {
                if (!cur) return true;
                return Resolve(*cur, rootSeen, defSeen, a_why);
            };
            while (std::getline(f, line)) {
                ++lineNo;
                line = Trim(line);
                if (line.empty() || line[0] == '#') continue;
                const auto sp = line.find(' ');
                const std::string key = line.substr(0, sp);
                const std::string rest = sp == std::string::npos ? std::string{} : Trim(line.substr(sp + 1));
                if (key == "softbody") continue;
                if (key == "version") { version = std::atoi(rest.c_str()); continue; }
                if (version != 2) {
                    a_why = fmt::format("line {}: '{}' before 'version 2' - this is a v1 file (0.3.x); regenerate it with convert_softbody_v2.py", lineNo, key);
                    return nullptr;
                }

                if (key == "bones") {
                    if (rest != "PPB") { a_why = fmt::format("line {}: bones '{}' ('PPB' expected)", lineNo, rest); return nullptr; }
                    ownBones = true;
                    continue;
                }
                if (!ownBones) { a_why = fmt::format("line {}: '{}' before 'bones PPB' - {}", lineNo, key, kOldFile); return nullptr; }
                if (key == "param") {
                    const auto sp2 = rest.find(' ');
                    const std::string k = rest.substr(0, sp2);
                    const float v = sp2 == std::string::npos ? 0.f : std::strtof(rest.c_str() + sp2 + 1, nullptr);
                    if (!std::isfinite(v)) { a_why = fmt::format("line {}: param '{}' is not a number", lineNo, k); return nullptr; }
                    if (k == "friction") def->friction = v;
                    else if (k == "restitution") def->restitution = v;
                    else if (k == "breastVsBreast") def->breastVsBreast = v >= 0.5f;
                    else if (k == "sameBreast") def->sameBreast = v >= 0.5f;
                    else if (k == "coneMode") def->coneMode = v >= 0.5f ? 1 : 0;
                    else if (k == "xmlAngLimit") def->xmlAngLimit = std::clamp(v, 0.f, 1.5f);
                    else if (k == "xmlSlideU") def->xmlSlideU = std::clamp(v, 0.f, 10.f);
                    else if (k == "xmlStarAng") def->xmlStarAng = std::clamp(v, 0.f, 1.5f);

                    continue;
                }
                if (key == "nipuv") {
                    if (!Floats(rest, def->nipUV, 2)) { a_why = fmt::format("line {}: nipuv needs '<u> <v>'", lineNo); return nullptr; }
                    continue;
                }
                if (key == "exclude") { def->excludes.push_back(Split(rest, '|')[0]); continue; }
                if (key == "breast") {
                    if (!close()) return nullptr;
                    const auto fs = Split(rest, '|');
                    if (fs.size() != 4 || fs[0].empty()) { a_why = fmt::format("line {}: breast needs '<side>|<anchor>|<bind t>|<bind R>'", lineNo); return nullptr; }
                    if (def->breasts.size() >= 2) { a_why = fmt::format("line {}: more than 2 breasts", lineNo); return nullptr; }
                    def->breasts.emplace_back();
                    cur = &def->breasts.back();
                    cur->side   = fs[0][0];
                    cur->anchor = fs[1];
                    if (!Floats(fs[2], cur->bindT, 3) || !Floats(fs[3], cur->bindR, 9)) { a_why = fmt::format("line {}: bad anchor bind numbers", lineNo); return nullptr; }
                    rootSeen.fill(false);
                    defSeen.fill(false);
                    continue;
                }
                if (!cur) { a_why = fmt::format("line {}: '{}' before any breast line", lineNo, key); return nullptr; }
                if (key == "root") {
                    const auto fs = Split(rest, '|');
                    const int k = fs.size() == 3 ? std::atoi(fs[0].c_str()) - 1 : -1;
                    if (k < 0 || k >= kStrands || rootSeen[k]) { a_why = fmt::format("line {}: a root needs '<1..8 once>|<bone>|<t>'", lineNo); return nullptr; }
                    cur->rootBones[k] = fs[1];
                    if (!Floats(fs[2], cur->roots[k].data(), 3)) { a_why = fmt::format("line {}: bad root numbers", lineNo); return nullptr; }
                    rootSeen[k] = true;
                    continue;
                }
                if (key == "bone") {
                    const auto fs = Split(rest, '|');
                    if (fs.size() != 9) { a_why = fmt::format("line {}: a bone needs 9 '|' fields, got {}", lineNo, fs.size()); return nullptr; }
                    SbBone b;
                    b.body = std::atoi(fs[0].c_str());
                    b.bone = fs[1];
                    b.skelParent = fs[2];
                    float d2[2]{};
                    if (!Floats(fs[3], b.t, 3) || !Floats(fs[4], b.r, 9) || !Floats(fs[5], &b.mass, 1) || !Floats(fs[6], &b.inertia, 1) ||
                        !Floats(fs[7], d2, 2) || !Floats(fs[8], &b.gravityFactor, 1)) { a_why = fmt::format("line {}: bad bone numbers", lineNo); return nullptr; }
                    b.linDampB = d2[0];
                    b.angDampB = d2[1];
                    if (cur->bones.size() >= kBodies) { a_why = fmt::format("line {}: more than {} bones in one breast", lineNo, kBodies); return nullptr; }
                    cur->bones.push_back(std::move(b));
                    continue;
                }
                if (key == "default") {
                    const auto fs = Split(rest, '|');
                    const int i = fs.size() == 3 ? std::atoi(fs[0].c_str()) : -1;
                    if (i < 0 || i >= kBodies || defSeen[i]) { a_why = fmt::format("line {}: a default needs '<body 0..{} once>|<skin>|<normal>'", lineNo, kBodies - 1); return nullptr; }
                    if (!Floats(fs[1], cur->defSkin[i].data(), 3) || !Floats(fs[2], cur->defNormal[i].data(), 3)) { a_why = fmt::format("line {}: bad default numbers", lineNo); return nullptr; }
                    defSeen[i] = true;
                    continue;
                }
                if (key == "defbase") {
                    const auto fs = Split(rest, '|');
                    const int k = fs.size() == 2 ? std::atoi(fs[0].c_str()) : 0;
                    if (k < 1 || k > kStrands || !Floats(fs[1], cur->defBase[k - 1].data(), 3)) {
                        a_why = fmt::format("line {}: defbase needs '<strand 1..{}>|<x y z>'", lineNo, kStrands);
                        return nullptr;
                    }
                    cur->defBaseSeen |= 1u << (k - 1);
                    continue;
                }
                if (key == "defrs") {
                    const auto fs = Split(rest, '|');
                    const int i = fs.size() == 3 ? std::atoi(fs[0].c_str()) : -1;
                    if (i < 0 || i >= kBodies || !Floats(fs[1], cur->defRS[i].data(), 3) || !Floats(fs[2], cur->defRSNormal[i].data(), 3)) {
                        a_why = fmt::format("line {}: defrs needs '<body 0..{}>|<skin>|<normal>'", lineNo, kBodies - 1);
                        return nullptr;
                    }
                    cur->defRSSeen |= 1u << i;
                    continue;
                }
                if (key == "defcore") {
                    if (!Floats(rest, &cur->defCoreD, 1) || cur->defCoreD < 0.f) { a_why = fmt::format("line {}: defcore needs '<distance u>'", lineNo); return nullptr; }
                    continue;
                }
                if (key == "writeorder") {
                    for (const auto& b : Split(rest, ' '))
                        if (!b.empty()) { SbWriteItem w; w.bone = b; cur->writeOrder.push_back(std::move(w)); }
                    continue;
                }
                a_why = fmt::format("line {}: unknown key '{}'", lineNo, key);
                return nullptr;
            }
            if (version != 2) { a_why = "no 'version 2' line - regenerate the file with convert_softbody_v2.py"; return nullptr; }
            if (!ownBones) { a_why = fmt::format("no 'bones PPB' line - {}", kOldFile); return nullptr; }
            if (!close()) return nullptr;
            if (def->breasts.size() != 2) { a_why = fmt::format("{} breast block(s) (2 expected)", def->breasts.size()); return nullptr; }
            if (def->breasts[0].side == def->breasts[1].side) { a_why = "both breast blocks name the same side"; return nullptr; }
            for (auto& b : def->breasts) {
                b.hasDefBase = b.defBaseSeen == (1u << kStrands) - 1u;
                if (!b.hasDefBase) b.defBase = b.roots;
                b.hasDefRS = b.defRSSeen == (1u << kBodies) - 1u;
                if (!b.hasDefRS) { b.defRS = b.defSkin; b.defRSNormal = b.defNormal; }
            }
            return def;
        }
    }

    bool SoftbodyFileExists(const std::string& a_name) {
        std::error_code ec;
        return !a_name.empty() && std::filesystem::exists(PathOf(a_name), ec);
    }

    const SoftbodyDef* FindSoftbody(const std::string& a_name) {
        if (const auto it = g_defs.find(a_name); it != g_defs.end()) return it->second.get();
        if (g_failed.count(a_name)) return nullptr;
        std::string why;
        auto def = Load(a_name, why);
        if (!def) {
            g_failed.insert(a_name);
            logger::error("SBDATA '{}' NOT LOADED: {}", a_name, why);
            return nullptr;
        }
        logger::info("SBDATA '{}' v2 loaded: {} breasts x {} bodies (nipple + {} strands x {}) on PPB's own bones ({} .. {}), {} exclusion(s); "
                     "friction {:.2f} restitution {:.2f}, left-right {}, cone mode {} (XML angular {:.2f} rad, slide {:.2f} u, star {:.2f} rad); "
                     "right nipple UV ({:.6f}, {:.6f}), left ({:.6f}, {:.6f})",
                     a_name, def->breasts.size(), kBodies, kStrands, kStages, PpbNameOf('L', 1), PpbNameOf('R', 0), def->excludes.size(), def->friction,
                     def->restitution, def->breastVsBreast ? "collide" : "ignore", def->coneMode, def->xmlAngLimit, def->xmlSlideU, def->xmlStarAng,
                     def->nipUV[0], def->nipUV[1], 1.f - def->nipUV[0], def->nipUV[1]);
        const SoftbodyDef* raw = def.get();
        g_defs.emplace(a_name, std::move(def));
        return raw;
    }

}
