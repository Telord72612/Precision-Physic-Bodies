// McwTable.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <intrin.h>
#include <vector>

namespace PpbMcw {

    inline std::uint64_t Ticks() { return __rdtsc(); }

    class FrameKeys {
    public:

        void Begin() {
            if (++m_gen == 0) {
                std::fill(m_stamp.begin(), m_stamp.end(), 0u);
                m_gen = 1;
            }
            m_n = 0;
        }

        std::uint32_t* Put(std::uintptr_t a_key, std::uint32_t a_ins, bool* a_new) {
            if ((static_cast<std::size_t>(m_n) + 1) * 2 > m_key.size()) Grow();
            for (std::size_t i = Hash(a_key) & m_mask;; i = (i + 1) & m_mask) {
                if (m_stamp[i] != m_gen) {
                    m_stamp[i] = m_gen;
                    m_key[i]   = a_key;
                    m_val[i]   = a_ins;
                    ++m_n;
                    if (a_new) *a_new = true;
                    return &m_val[i];
                }
                if (m_key[i] == a_key) {
                    if (a_new) *a_new = false;
                    return &m_val[i];
                }
            }
        }

        const std::uint32_t* Find(std::uintptr_t a_key) const {
            if (m_key.empty()) return nullptr;
            for (std::size_t i = Hash(a_key) & m_mask;; i = (i + 1) & m_mask) {
                if (m_stamp[i] != m_gen) return nullptr;
                if (m_key[i] == a_key) return &m_val[i];
            }
        }
        std::uint32_t Count() const { return m_n; }

    private:
        static std::size_t Hash(std::uintptr_t a_k) {
            std::uint64_t k = static_cast<std::uint64_t>(a_k);
            k ^= k >> 33;
            k *= 0xFF51AFD7ED558CCDull;
            k ^= k >> 33;
            return static_cast<std::size_t>(k);
        }
        void Grow() {
            const std::size_t cap = m_key.empty() ? 4096 : m_key.size() * 2;
            std::vector<std::uintptr_t> key(cap, 0);
            std::vector<std::uint32_t>  val(cap, 0), stamp(cap, 0);
            const std::size_t           mask = cap - 1;
            const std::uint32_t         gen  = m_gen ? m_gen : 1;
            for (std::size_t j = 0; j < m_key.size(); ++j) {
                if (m_stamp[j] != m_gen) continue;
                std::size_t i = Hash(m_key[j]) & mask;
                while (stamp[i] == gen) i = (i + 1) & mask;
                stamp[i] = gen;
                key[i]   = m_key[j];
                val[i]   = m_val[j];
            }
            m_key.swap(key);
            m_val.swap(val);
            m_stamp.swap(stamp);
            m_mask = mask;
            m_gen  = gen;
        }
        std::vector<std::uintptr_t> m_key;
        std::vector<std::uint32_t>  m_val, m_stamp;
        std::uint32_t               m_gen{ 1 }, m_n{ 0 };
        std::size_t                 m_mask{ 0 };
    };
}
