// DiskWork.h - rules and helpers without a Havok body of their own
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace DiskWork {

    enum State : int { kOut = 0, kDone, kToMain, kFault };
    struct Job {
        virtual ~Job() = default;
        virtual bool Work() = 0;
        std::atomic<int> state{ kOut };
        double           ms{ 0.0 };
    };
    using Jobs = std::vector<std::shared_ptr<Job>>;
    struct Worker {
        std::mutex                       mx;
        std::condition_variable          cv;
        Jobs                             q;
        std::atomic<bool>                dead{ false };
    };
    inline std::atomic<Worker*>       g_worker{ nullptr };
    inline std::atomic<std::uint32_t> g_landed{ 0 };

    inline int WorkCxx(Job* a_j) {
        try {
            return a_j->Work() ? kDone : kToMain;
        } catch (...) {
            return kToMain;
        }
    }
    inline int WorkSeh(Job* a_j) {
        __try {
            return WorkCxx(a_j);
        } __except (1 /* EXCEPTION_EXECUTE_HANDLER */) {
            return kFault;
        }
    }
    inline void Main(Worker* a_w) {
        try {
            for (;;) {
                std::shared_ptr<Job> j;
                {
                    std::unique_lock lk(a_w->mx);
                    a_w->cv.wait(lk, [a_w] { return !a_w->q.empty(); });
                    j = std::move(a_w->q.front());
                    a_w->q.erase(a_w->q.begin());
                }
                const auto t0 = std::chrono::steady_clock::now();
                const int  st = WorkSeh(j.get());
                j->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                j->state.store(st, std::memory_order_release);
                g_landed.fetch_add(1, std::memory_order_release);
            }
        } catch (...) {
        }
        a_w->dead.store(true, std::memory_order_release);
    }

    inline bool Post(std::shared_ptr<Job> a_j) {
        static bool s_none = false;
        Worker*     w      = g_worker.load(std::memory_order_acquire);
        if (s_none || (w && w->dead.load(std::memory_order_acquire))) return false;
        if (!w) {
            w = new Worker();
            try {
                std::thread(Main, w).detach();
            } catch (...) {
                delete w;
                s_none = true;
                return false;
            }
            g_worker.store(w, std::memory_order_release);
        }
        {
            std::lock_guard lk(w->mx);
            w->q.push_back(std::move(a_j));
        }
        w->cv.notify_one();
        return true;
    }
    inline bool Dead() {
        const Worker* w = g_worker.load(std::memory_order_acquire);
        return w && w->dead.load(std::memory_order_acquire);
    }

    inline int Mode(float a_v, bool a_script) {
        if (a_v < 0.5f) return 0;
        return (a_v >= 1.5f && a_script) ? 2 : 1;
    }

    struct Cmp {
        std::uint64_t n{ 0 }, diff{ 0 };
        std::string   where;
        void Note(const char* a_name, bool a_same) {
            ++n;
            if (a_same) return;
            ++diff;
            if (where.size() < 400) where += (where.empty() ? "" : ", ") + std::string(a_name);
        }
        void Mem(const char* a_name, const void* a_x, const void* a_y, std::size_t a_b) { Note(a_name, a_b == 0 || std::memcmp(a_x, a_y, a_b) == 0); }
        template <class T>
        void Num(const char* a_name, const T& a_x, const T& a_y) { Mem(a_name, &a_x, &a_y, sizeof(T)); }
        void Str(const char* a_name, const std::string& a_x, const std::string& a_y) { Note(a_name, a_x == a_y); }
        void Strs(const char* a_name, const std::vector<std::string>& a_x, const std::vector<std::string>& a_y) { Note(a_name, a_x == a_y); }
        template <class T>
        void Vec(const char* a_name, const std::vector<T>& a_x, const std::vector<T>& a_y) {
            Note(a_name, a_x.size() == a_y.size() && (a_x.empty() || std::memcmp(a_x.data(), a_y.data(), a_x.size() * sizeof(T)) == 0));
        }
    };
}
