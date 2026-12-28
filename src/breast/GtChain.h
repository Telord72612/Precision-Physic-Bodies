// GtChain.h - rules and helpers without a Havok body of their own
#pragma once

#include "GtPieces.h"

namespace PpbBreast::GtChain {
    inline constexpr int kBones = 6;
    struct Rest {
        const char* name;
        float       t[3];
        float       r[9];
    };
    inline constexpr Rest kRest[kBones] = {
        { "L Breast01", { 0.54846704f, 1.82818377f, -3.45643067f }, { 1.f, -1.2808066e-06f, 1.21959874e-06f, 1.43227669e-06f, 0.991033554f, -0.133613154f, -1.03753064e-06f, 0.133613154f, 0.991033554f } },
        { "L Breast02", { -0.781560004f, 5.53554726f, -3.48583126f }, { 1.f, -1.75764364e-06f, 7.42761586e-07f, 1.8411265e-06f, 0.991033554f, -0.133613154f, -5.01257375e-07f, 0.133613154f, 0.991033554f } },
        { "L Breast03", { -2.09580016f, 9.05165672f, -2.42319751f }, { 1.f, -1.75764308e-06f, 1.21959783e-06f, 1.90483809e-06f, 0.991033494f, -0.133613631f, -9.73817237e-07f, 0.133613631f, 0.991033494f } },
        { "R Breast01", { -0.548499167f, 1.82821393f, -3.4564321f }, { 1.f, -1.76173012e-06f, 1.22015001e-06f, 1.90896276e-06f, 0.991033435f, -0.133614138f, -9.73817464e-07f, 0.133614138f, 0.991033435f } },
        { "R Breast02", { 0.781512082f, 5.53557396f, -3.48587894f }, { 1.f, -1.76172955e-06f, 1.22015092e-06f, 1.90896276e-06f, 0.991033375f, -0.1336146f, -9.73817464e-07f, 0.1336146f, 0.991033375f } },
        { "R Breast03", { 2.0957458f, 9.05168819f, -2.42321873f }, { 1.f, -1.76172944e-06f, 7.43313763e-07f, 1.84525027e-06f, 0.991033375f, -0.1336146f, -5.01255954e-07f, 0.1336146f, 0.991033375f } },
    };

    inline void Bind13(int a_c, float a_v[13]) {
        const float*   Ra = BreastRest::kBindR[a_c / 3];
        const float*   ta = BreastRest::kBindT[a_c / 3];
        const Rest&    c  = kRest[a_c];
        GtPieces::Bind o;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                double x = 0.0;
                for (int m = 0; m < 3; ++m) x += static_cast<double>(Ra[3 * j + m]) * c.r[3 * m + i];
                o.R[3 * i + j] = x;
            }
        for (int i = 0; i < 3; ++i) {
            double x = 0.0;
            for (int j = 0; j < 3; ++j) x -= o.R[3 * i + j] * ta[j] + static_cast<double>(c.r[3 * j + i]) * c.t[j];
            o.t[i] = x;
        }
        GtPieces::To13(o, a_v);
    }

    inline int ChainOf(int a_row) {
        const int j = a_row % 25;
        return (a_row / 25) * 3 + (j == 24 ? 2 : j / 8);
    }

    inline void PlaceOf(int a_row, double a_R[9], double a_t[3]) {
        const Rest&             c = kRest[ChainOf(a_row)];
        const BreastRest::Rest& b = BreastRest::kRest[a_row];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                a_R[3 * i + j] = 0.0;
                for (int m = 0; m < 3; ++m) a_R[3 * i + j] += static_cast<double>(c.r[3 * m + i]) * b.r[3 * m + j];
            }
            a_t[i] = 0.0;
            for (int m = 0; m < 3; ++m) a_t[i] += static_cast<double>(c.r[3 * m + i]) * (static_cast<double>(b.t[m]) - c.t[m]);
        }
    }
}
