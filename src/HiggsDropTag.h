// HiggsDropTag.h - removes HIGGS's dropped-object mark from living NPCs (declarations)
#pragma once

namespace HiggsDropTag
{
    void NoteDrop(RE::TESObjectREFR* a_ref, bool a_isLeft);
    void OnFrame();
    void ClearOnLoad();
}
