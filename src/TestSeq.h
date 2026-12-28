// TestSeq.h - console test scripts (developer switch) (declarations)
#pragma once
#include <cstddef>
#include <cstdint>

namespace TestSeq {

    void Arm(const char* a_donorTest, const char* a_donorNext);

    void ConsoleToggle(char* a_out, std::size_t a_outSz);
    void ConsoleNext(char* a_out, std::size_t a_outSz);

    void ArmAb(const char* a_donorAb);
    void ConsoleAb(char* a_out, std::size_t a_outSz);

    void OnFrame();

    void OnSkseMessage(std::uint32_t a_type);

    bool Running();
}
