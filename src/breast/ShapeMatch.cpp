// ShapeMatch.cpp - shape memory of the breast
#include "ShapeMatch.h"

namespace PpbBreast::ShapeMatch {

    namespace {
        double Det3(const double m[9]) {
            return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
        }
        bool Inv3(const double m[9], double o[9]) {
            const double d = Det3(m);
            if (!(std::abs(d) > 1e-18)) return false;
            const double id = 1.0 / d;
            o[0] = (m[4] * m[8] - m[5] * m[7]) * id; o[1] = (m[2] * m[7] - m[1] * m[8]) * id; o[2] = (m[1] * m[5] - m[2] * m[4]) * id;
            o[3] = (m[5] * m[6] - m[3] * m[8]) * id; o[4] = (m[0] * m[8] - m[2] * m[6]) * id; o[5] = (m[2] * m[3] - m[0] * m[5]) * id;
            o[6] = (m[3] * m[7] - m[4] * m[6]) * id; o[7] = (m[1] * m[6] - m[0] * m[7]) * id; o[8] = (m[0] * m[4] - m[1] * m[3]) * id;
            return true;
        }
        void Mul3(const double a[9], const double b[9], double o[9]) {
            double t[9];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) t[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
            for (int i = 0; i < 9; ++i) o[i] = t[i];
        }

        void QuatToMat(const double q[4], double m[9]) {
            const double x = q[0], y = q[1], z = q[2], w = q[3];
            m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
            m[3] = 2 * (x * y + z * w);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
            m[6] = 2 * (x * z - y * w);     m[7] = 2 * (y * z + x * w);     m[8] = 1 - 2 * (x * x + y * y);
        }
        void QuatMulD(const double a[4], const double b[4], double o[4]) {
            const double x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
            const double y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
            const double z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
            const double w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
            o[0] = x; o[1] = y; o[2] = z; o[3] = w;
        }

        constexpr int kMaxIter = 24;
        int ExtractRotation(const double A[9], double q[4], int a_maxIter) {
            int it = 0;
            for (; it < a_maxIter; ++it) {
                double R[9];
                QuatToMat(q, R);
                double num[3]{}, den = 0.0;
                for (int k = 0; k < 3; ++k) {
                    const double r[3] = { R[k], R[3 + k], R[6 + k] };
                    const double a[3] = { A[k], A[3 + k], A[6 + k] };
                    num[0] += r[1] * a[2] - r[2] * a[1];
                    num[1] += r[2] * a[0] - r[0] * a[2];
                    num[2] += r[0] * a[1] - r[1] * a[0];
                    den += r[0] * a[0] + r[1] * a[1] + r[2] * a[2];
                }
                const double s = 1.0 / (std::abs(den) + 1e-9);
                const double w[3] = { num[0] * s, num[1] * s, num[2] * s };
                const double wl = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                if (wl < 1e-9) break;
                const double h = 0.5 * wl, sh = std::sin(h) / wl;
                const double dq[4] = { w[0] * sh, w[1] * sh, w[2] * sh, std::cos(h) };
                double nq[4];
                QuatMulD(dq, q, nq);
                const double n = std::sqrt(nq[0] * nq[0] + nq[1] * nq[1] + nq[2] * nq[2] + nq[3] * nq[3]);
                for (int i = 0; i < 4; ++i) q[i] = nq[i] / n;
            }
            return it;
        }
    }

    bool Prepare(const std::vector<double>& a_masses, const std::vector<std::array<double, 3>>& a_restPos, Rest& a_out) {
        a_out = Rest{};
        const int n = static_cast<int>(a_restPos.size());
        if (n < 4 || static_cast<int>(a_masses.size()) != n) return false;
        double M = 0.0, c[3]{};
        for (int i = 0; i < n; ++i) {
            M += a_masses[i];
            for (int k = 0; k < 3; ++k) c[k] += a_masses[i] * a_restPos[i][k];
        }
        if (!(M > 0.0)) return false;
        for (double& x : c) x /= M;
        a_out.n = n;
        a_out.m = a_masses;
        a_out.M = M;
        a_out.q.resize(n);
        double S[9]{};
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) a_out.q[i][k] = a_restPos[i][k] - c[k];
            for (int r = 0; r < 3; ++r)
                for (int cc = 0; cc < 3; ++cc) S[r * 3 + cc] += a_masses[i] * a_out.q[i][r] * a_out.q[i][cc];
        }
        a_out.ok = Inv3(S, a_out.Aqq);
        return a_out.ok;
    }

    void Solve(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, const std::vector<std::array<double, 3>>& a_vel, double a_beta,
               Fit& a_fit) {
        a_fit.ok = false;
        const int n = a_rest.n;
        if (!a_rest.ok || static_cast<int>(a_pos.size()) != n || static_cast<int>(a_vel.size()) != n) return;
        double c[3]{}, vc[3]{};
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) { c[k] += a_rest.m[i] * a_pos[i][k]; vc[k] += a_rest.m[i] * a_vel[i][k]; }
        for (int k = 0; k < 3; ++k) { c[k] /= a_rest.M; vc[k] /= a_rest.M; }

        double Apq[9]{}, Spp[9]{}, Svp[9]{};
        for (int i = 0; i < n; ++i) {
            const double p[3] = { a_pos[i][0] - c[0], a_pos[i][1] - c[1], a_pos[i][2] - c[2] };
            const double u[3] = { a_vel[i][0] - vc[0], a_vel[i][1] - vc[1], a_vel[i][2] - vc[2] };
            const double m = a_rest.m[i];
            for (int r = 0; r < 3; ++r)
                for (int cc = 0; cc < 3; ++cc) {
                    Apq[r * 3 + cc] += m * p[r] * a_rest.q[i][cc];
                    Spp[r * 3 + cc] += m * p[r] * p[cc];
                    Svp[r * 3 + cc] += m * u[r] * p[cc];
                }
        }
        double A[9];
        Mul3(Apq, a_rest.Aqq, A);

        a_fit.iters = ExtractRotation(A, a_fit.q, kMaxIter);
        QuatToMat(a_fit.q, a_fit.R);
        a_fit.det = Det3(A);
        if (a_fit.det > 0.2) {
            const double s = 1.0 / std::cbrt(a_fit.det);
            for (double& x : A) x *= s;
        } else {
            for (int i = 0; i < 9; ++i) A[i] = a_fit.R[i];
        }
        const double b = a_beta < 0.0 ? 0.0 : (a_beta > 1.0 ? 1.0 : a_beta);
        for (int i = 0; i < 9; ++i) a_fit.G[i] = b * A[i] + (1.0 - b) * a_fit.R[i];
        double SppInv[9];
        if (Inv3(Spp, SppInv)) Mul3(Svp, SppInv, a_fit.B);
        else for (double& x : a_fit.B) x = 0.0;

        {
            const double* B = a_fit.B;
            const double tr = (B[0] + B[4] + B[8]) / 3.0;
            const double bs = a_fit.det > 0.2 ? b : 0.0;
            double Bn[9];
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) {
                    const double sym  = 0.5 * (B[r * 3 + k] + B[k * 3 + r]) - (r == k ? tr : 0.0);
                    const double skew = 0.5 * (B[r * 3 + k] - B[k * 3 + r]);
                    Bn[r * 3 + k] = skew + bs * sym;
                }
            for (int i = 0; i < 9; ++i) a_fit.B[i] = Bn[i];
        }
        for (int k = 0; k < 3; ++k) { a_fit.c[k] = c[k]; a_fit.vc[k] = vc[k]; }
        a_fit.ok = true;
    }

    bool Centre(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, std::size_t a_nVel, double a_c[3]) {
        const int n = a_rest.n;
        if (!a_rest.ok || static_cast<int>(a_pos.size()) != n || static_cast<int>(a_nVel) != n) return false;
        double c[3]{};
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) c[k] += a_rest.m[i] * a_pos[i][k];
        for (int k = 0; k < 3; ++k) a_c[k] = c[k] / a_rest.M;
        return true;
    }

    bool SolveWeighted(const Rest& a_rest, const std::vector<std::array<double, 3>>& a_pos, const std::vector<std::array<double, 3>>& a_vel, double a_beta,
                       const std::vector<double>& a_w, Fit& a_fit) {
        a_fit.ok = false;
        const int n = a_rest.n;
        if (!a_rest.ok || static_cast<int>(a_pos.size()) != n || static_cast<int>(a_vel.size()) != n || static_cast<int>(a_w.size()) != n) return false;
        double W = 0.0, dq[3]{};
        for (int i = 0; i < n; ++i) {
            const double w = a_w[i];
            if (!std::isfinite(w) || w < 0.0) return false;
            W += w;
            for (int k = 0; k < 3; ++k) dq[k] += w * a_rest.q[i][k];
        }
        if (!(W > 0.0) || !std::isfinite(W)) return false;
        for (double& x : dq) x /= W;
        double Sw[9]{}, Aqq[9];
        for (int i = 0; i < n; ++i) {
            const double qp[3] = { a_rest.q[i][0] - dq[0], a_rest.q[i][1] - dq[1], a_rest.q[i][2] - dq[2] };
            for (int r = 0; r < 3; ++r)
                for (int cc = 0; cc < 3; ++cc) Sw[r * 3 + cc] += a_w[i] * qp[r] * qp[cc];
        }
        if (!Inv3(Sw, Aqq)) return false;
        double c[3]{}, vc[3]{};
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 3; ++k) { c[k] += a_w[i] * a_pos[i][k]; vc[k] += a_w[i] * a_vel[i][k]; }
        for (int k = 0; k < 3; ++k) { c[k] /= W; vc[k] /= W; }
        double Apq[9]{}, Spp[9]{}, Svp[9]{};
        for (int i = 0; i < n; ++i) {
            const double p[3]  = { a_pos[i][0] - c[0], a_pos[i][1] - c[1], a_pos[i][2] - c[2] };
            const double u[3]  = { a_vel[i][0] - vc[0], a_vel[i][1] - vc[1], a_vel[i][2] - vc[2] };
            const double qp[3] = { a_rest.q[i][0] - dq[0], a_rest.q[i][1] - dq[1], a_rest.q[i][2] - dq[2] };
            const double m = a_w[i];
            for (int r = 0; r < 3; ++r)
                for (int cc = 0; cc < 3; ++cc) {
                    Apq[r * 3 + cc] += m * p[r] * qp[cc];
                    Spp[r * 3 + cc] += m * p[r] * p[cc];
                    Svp[r * 3 + cc] += m * u[r] * p[cc];
                }
        }
        double A[9];
        Mul3(Apq, Aqq, A);
        for (double x : A) if (!std::isfinite(x)) return false;
        a_fit.iters = ExtractRotation(A, a_fit.q, kMaxIter);
        QuatToMat(a_fit.q, a_fit.R);
        a_fit.det = Det3(A);
        if (a_fit.det > 0.2) {
            const double s = 1.0 / std::cbrt(a_fit.det);
            for (double& x : A) x *= s;
        } else {
            for (int i = 0; i < 9; ++i) A[i] = a_fit.R[i];
        }
        const double b = a_beta < 0.0 ? 0.0 : (a_beta > 1.0 ? 1.0 : a_beta);
        for (int i = 0; i < 9; ++i) a_fit.G[i] = b * A[i] + (1.0 - b) * a_fit.R[i];
        double SppInv[9];
        if (Inv3(Spp, SppInv)) Mul3(Svp, SppInv, a_fit.B);
        else for (double& x : a_fit.B) x = 0.0;
        {
            const double* B = a_fit.B;
            const double tr = (B[0] + B[4] + B[8]) / 3.0;
            const double bs = a_fit.det > 0.2 ? b : 0.0;
            double Bn[9];
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) {
                    const double sym  = 0.5 * (B[r * 3 + k] + B[k * 3 + r]) - (r == k ? tr : 0.0);
                    const double skew = 0.5 * (B[r * 3 + k] - B[k * 3 + r]);
                    Bn[r * 3 + k] = skew + bs * sym;
                }
            for (int i = 0; i < 9; ++i) a_fit.B[i] = Bn[i];
        }
        for (int k = 0; k < 3; ++k) { a_fit.c[k] = c[k]; a_fit.vc[k] = vc[k]; a_fit.dq0[k] = dq[k]; }
        a_fit.ok = true;
        return true;
    }

    void Goal(const Rest& a_rest, const Fit& a_fit, int a_i, const std::array<double, 3>& a_pos, double a_goal[3], double a_vfit[3]) {
        const auto& q0 = a_rest.q[a_i];
        const double q[3] = { q0[0] - a_fit.dq0[0], q0[1] - a_fit.dq0[1], q0[2] - a_fit.dq0[2] };
        const double p[3] = { a_pos[0] - a_fit.c[0], a_pos[1] - a_fit.c[1], a_pos[2] - a_fit.c[2] };
        for (int r = 0; r < 3; ++r) {
            a_goal[r] = a_fit.G[r * 3] * q[0] + a_fit.G[r * 3 + 1] * q[1] + a_fit.G[r * 3 + 2] * q[2] + a_fit.c[r];
            a_vfit[r] = a_fit.vc[r] + a_fit.B[r * 3] * p[0] + a_fit.B[r * 3 + 1] * p[1] + a_fit.B[r * 3 + 2] * p[2];
        }
    }

    void AngularVelocity(const Fit& a_fit, double a_w[3]) {
        const double* B = a_fit.B;
        a_w[0] = 0.5 * (B[7] - B[5]);
        a_w[1] = 0.5 * (B[2] - B[6]);
        a_w[2] = 0.5 * (B[3] - B[1]);
    }

}
