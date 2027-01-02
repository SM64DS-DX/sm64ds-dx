// Textures that move, opened a picture ahead on their own thread (moving_pictures.h)
#include "core/scene/moving_pictures.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "core/pack/addons.h"
#include "core/pack/pack.h"
#include "core/util/json.h"

namespace scene {
namespace {
constexpr uint32_t kForget = 600;   // ten seconds unseen: its pictures let go

struct Loop {
    std::string dir;
    uint32_t count = 0, each = 2;   // pictures, and the game frames each stays up
    uint32_t start = 0, seen = 0;   // the game's clock when it was first met, and last
    std::shared_ptr<const MovingFrame> shown, next;
    uint32_t want = 0;
    bool asked = false;
};

const std::string &root() {
    static const std::string dir = [] { const char *e = std::getenv("SM64DS_MOVING_PAINTINGS"); return e ? std::string(e) : addon_textures_dir() + "/moving"; }();
    return dir;
}

// the textures with a loop, by the folders there (read once)
const std::unordered_set<uint64_t> &keys() {
    static const std::unordered_set<uint64_t> all = [] {
        std::unordered_set<uint64_t> k;
        if (root().empty()) return k;
        for (const std::string &e : plat::list_dir(root()))
            if (e.size() == 16 && e.find_first_not_of("0123456789abcdef") == std::string::npos) k.insert(std::strtoull(e.c_str(), nullptr, 16));
        return k;
    }();
    return all;
}

std::string file_of(const Loop &l, uint32_t i) {
    char nm[24];
    std::snprintf(nm, sizeof nm, "/%04u.jpg", i);
    return l.dir + nm;
}

std::shared_ptr<const MovingFrame> open(const Loop &l, uint32_t i) {
    auto f = std::make_shared<MovingFrame>();
    f->index = i;
    static const bool trace = std::getenv("SM64DS_MOVING_TRACE") != nullptr;   // (debugging: how long each picture takes to open)
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = pack::load_png_premultiplied(file_of(l, i), f->px, f->w, f->h);
    if (trace) std::fprintf(stderr, "moving open %u: %.2f ms\n", i, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return ok ? f : nullptr;
}

class Opener {
public:
    std::shared_ptr<const MovingFrame> take(uint64_t key, uint32_t frame, bool wait) {
        std::unique_lock<std::mutex> lock(mutex_);
        Loop &l = loops_.try_emplace(key).first->second;
        if (l.dir.empty()) { find(l, key); l.start = frame; }
        if (!l.count) return nullptr;
        l.seen = frame;
        for (auto &[other, o] : loops_)
            if (!o.asked && frame - o.seen > kForget) { o.shown.reset(); o.next.reset(); }
        const uint32_t due = (frame - l.start) / l.each % l.count;
        const uint32_t ahead = (due + 1) % l.count;
        if (l.next && l.next->index != ahead) l.shown = std::move(l.next);   // (the one due, or a late one: a busy machine skips some)
        if (wait && (!l.shown || l.shown->index != due)) l.shown = open(l, due);
        if (!wait && !l.asked && (!l.next || l.next->index != ahead)) {
            l.want = ahead;
            l.asked = true;
            asks_.push_back(&l);   // (the map's entries stay where they are)
            if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
            wake_.notify_one();
        }
        return l.shown;
    }
    ~Opener() {
        { std::lock_guard<std::mutex> lock(mutex_); quit_ = true; }
        wake_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    void find(Loop &l, uint64_t key) {
        char nm[24];
        std::snprintf(nm, sizeof nm, "/%016llx", (unsigned long long)key);
        l.dir = root() + nm;
        json::Value about;
        if (!json::parse_file(l.dir + "/loop.json", about)) return;
        l.count = (uint32_t)std::max(0.0, about["count"].as_double());
        l.each = (uint32_t)std::lround(60 / std::clamp(about["fps"].as_double(), 1.0, 60.0));
    }
    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!quit_) {
            if (asks_.empty()) { wake_.wait(lock); continue; }
            Loop *todo = asks_.front();
            asks_.pop_front();
            const uint32_t i = todo->want;
            lock.unlock();
            auto f = open(*todo, i);
            lock.lock();
            todo->next = std::move(f);
            todo->asked = false;
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::unordered_map<uint64_t, Loop> loops_;
    std::deque<Loop *> asks_;   // in turn, so a room of paintings shares the thread
    std::thread thread_;
    bool quit_ = false;
};
}  // namespace

bool moving_picture_has(uint64_t key) { return keys().count(key) != 0; }

std::shared_ptr<const MovingFrame> moving_picture(uint64_t key, uint32_t frame, bool wait) {
    static Opener opener;
    return moving_picture_has(key) ? opener.take(key, frame, wait) : nullptr;
}

}  // namespace scene
