// ShapeMatch.h - shape memory of the breast (declarations)
#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace PpbBreast::ShapeMatch {

    struct Rest {
        int                                n{ 0 };
        std::vector<double>                m;
        std::vector<std::array<double, 3>> q;
        double                             M{ 0.0 };
        double                             Aqq[9]{};
        bool                               ok{ false };
    };

    struct Fit {
        bool   ok{ false };
        double c[3]{}, vc[3]{};
        double R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        double G[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        double B[9]{};

        double det{ 1.0 };
        double q[4]{ 0, 0, 0, 1 };
        int    iters{ 0 };
        double dq0[3]{};

    };

    bool Prepare(const std::vector<double>& a_masses, const std::vector<std::array<double, 3>>& a_restPos, Rest& a_out);

    void Solve(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, const std::vector<std::array<double, 3>>& a_vel, double a_beta,
               Fit& a_fit);

    bool Centre(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, std::size_t a_nVel, double a_c[3]);

    bool SolveWeighted(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, const std::vector<std::array<double, 3>>& a_vel, double a_beta,
                       const std::vector<double>& a_w, Fit& a_fit);

    void Goal(const Rest& a_rest, const Fit& a_fit, int a_i, const std::array<double, 3>& a_pos, double a_goal[3], double a_vfit[3]);

    void AngularVelocity(const Fit& a_fit, double a_w[3]);

}
