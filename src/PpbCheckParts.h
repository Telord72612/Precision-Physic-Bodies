// PpbCheckParts.h - rules and helpers without a Havok body of their own
#pragma once

#include "PpbCheckRule.h"

#include <string>
#include <vector>

namespace RE { class Actor; }

namespace PpbBreast::Softbody { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace PpbButt   { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace PpbLips   { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace PpbPelvis { void CheckOf(RE::Actor* a_actor, int a_kind, PpbCheckRule::Say& o); }
namespace PpbTail   { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace PpbShlong { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace RigWorld  { void CheckOf(RE::Actor* a_actor, PpbCheckRule::Say& o); }
namespace CapsuleDescriptor { struct FamilyDesc; std::vector<const FamilyDesc*> KindsOfPath(const std::string& a_path); }
namespace PpbBreast::OwnSkin { void SoftAnswer(PpbCheckRule::SoftFact& o); }
namespace PcwCheck  { int TakeScreenLine(); }
namespace WcBody    { int DataKindsOff(); }
namespace DismemberGuard { unsigned PlanckBuild(); }
namespace ObjectHold { void NotBuiltIn(std::vector<std::string>& a_out); }
