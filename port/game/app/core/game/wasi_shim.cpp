// The WASI imports the recompiled game needs, implemented natively (the
// viewer's shim, port/viewer/host/wasi_shim.cpp, plus an environment: the
// game reads SM64DS_ROM / SM64DS_SAVE and its debug switches from it).
//
// wasm2c turns the guest's `wasi_snapshot_preview1.*` imports into plain C
// functions the host must define. The guest only loads its own asset files
// (absolute paths under the repo), prints, and reads the clock, so this is a
// small, single-preopen implementation: WASI fd 3 is the directory "/", and
// guest paths map straight onto host paths.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "game_guest.h"
#include "platform/platform.h"   // plat::env_vars

struct w2c_wasi__snapshot__preview1 {
    w2c_game *instance;
};

namespace {

enum : uint32_t {   // WASI errno values
    W_SUCCESS = 0, W_BADF = 8, W_INVAL = 28, W_IO = 29, W_NOENT = 44, W_ACCES = 2,
    W_NOTDIR = 54, W_ISDIR = 31,
};
constexpr uint32_t PREOPEN_FD = 3;

std::vector<int> g_fds;   // WASI fd (index + 4) -> host fd, -1 when closed

uint8_t *mem(w2c_wasi__snapshot__preview1 *w) {
    return w2c_game_memory(w->instance)->data;   // re-read: memory can grow
}
template <class T> T rd(w2c_wasi__snapshot__preview1 *w, uint32_t a) {
    T v; std::memcpy(&v, mem(w) + a, sizeof v); return v;
}
template <class T> void wr(w2c_wasi__snapshot__preview1 *w, uint32_t a, T v) {
    std::memcpy(mem(w) + a, &v, sizeof v);
}

int host_fd(uint32_t fd) {
    if (fd <= 2) return (int)fd;
    if (fd < 4 || fd - 4 >= g_fds.size()) return -1;
    return g_fds[fd - 4];
}

uint32_t errno_to_wasi(int e) {
    switch (e) {
    case ENOENT: return W_NOENT;
    case EACCES: return W_ACCES;
    case ENOTDIR: return W_NOTDIR;
    case EISDIR: return W_ISDIR;
    case EBADF: return W_BADF;
    case EINVAL: return W_INVAL;
    default: return W_IO;
    }
}

// The host variables the game may read: its own settings and debug switches.
const std::vector<std::string> &guest_env() {
    static std::vector<std::string> env = [] {
        std::vector<std::string> v;
        for (char **e = plat::env_vars(); *e; ++e)
            if (!std::strncmp(*e, "SM64DS_", 7) || !std::strncmp(*e, "GAME_", 5) || !std::strncmp(*e, "NTR_", 4))
                v.emplace_back(*e);
        return v;
    }();
    return env;
}

}  // namespace

extern "C" {

u32 w2c_wasi__snapshot__preview1_fd_write(w2c_wasi__snapshot__preview1 *w, u32 fd, u32 iovs, u32 n, u32 out) {
    const int h = host_fd(fd);
    if (h < 0) return W_BADF;
    uint32_t total = 0;
    for (u32 i = 0; i < n; ++i) {
        const uint32_t buf = rd<uint32_t>(w, iovs + i * 8), len = rd<uint32_t>(w, iovs + i * 8 + 4);
        const ssize_t r = ::write(h, mem(w) + buf, len);
        if (r < 0) return errno_to_wasi(errno);
        total += (uint32_t)r;
    }
    wr<uint32_t>(w, out, total);
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_read(w2c_wasi__snapshot__preview1 *w, u32 fd, u32 iovs, u32 n, u32 out) {
    const int h = host_fd(fd);
    if (h < 0) return W_BADF;
    uint32_t total = 0;
    for (u32 i = 0; i < n; ++i) {
        const uint32_t buf = rd<uint32_t>(w, iovs + i * 8), len = rd<uint32_t>(w, iovs + i * 8 + 4);
        const ssize_t r = ::read(h, mem(w) + buf, len);
        if (r < 0) return errno_to_wasi(errno);
        total += (uint32_t)r;
        if ((uint32_t)r < len) break;
    }
    wr<uint32_t>(w, out, total);
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_seek(w2c_wasi__snapshot__preview1 *w, u32 fd, u64 off, u32 whence, u32 out) {
    const int h = host_fd(fd);
    if (h < 0) return W_BADF;
    const int wh = whence == 0 ? SEEK_SET : whence == 1 ? SEEK_CUR : SEEK_END;
    const off_t r = ::lseek(h, (off_t)(int64_t)off, wh);
    if (r < 0) return errno_to_wasi(errno);
    wr<uint64_t>(w, out, (uint64_t)r);
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_close(w2c_wasi__snapshot__preview1 *, u32 fd) {
    if (fd < 4 || fd - 4 >= g_fds.size() || g_fds[fd - 4] < 0) return W_BADF;
    ::close(g_fds[fd - 4]);
    g_fds[fd - 4] = -1;
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_fdstat_get(w2c_wasi__snapshot__preview1 *w, u32 fd, u32 out) {
    uint8_t type;
    if (fd <= 2) type = 2;                    // character device
    else if (fd == PREOPEN_FD) type = 3;      // directory
    else if (host_fd(fd) >= 0) type = 4;      // regular file
    else return W_BADF;
    std::memset(mem(w) + out, 0, 24);
    wr<uint8_t>(w, out, type);
    wr<uint64_t>(w, out + 8, ~0ull);          // rights: everything
    wr<uint64_t>(w, out + 16, ~0ull);
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_fdstat_set_flags(w2c_wasi__snapshot__preview1 *, u32, u32) {
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_prestat_get(w2c_wasi__snapshot__preview1 *w, u32 fd, u32 out) {
    if (fd != PREOPEN_FD) return W_BADF;
    wr<uint8_t>(w, out, 0);                   // __WASI_PREOPENTYPE_DIR
    wr<uint32_t>(w, out + 4, 1);              // strlen("/")
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_fd_prestat_dir_name(w2c_wasi__snapshot__preview1 *w, u32 fd, u32 path, u32 len) {
    if (fd != PREOPEN_FD) return W_BADF;
    if (len < 1) return W_INVAL;
    wr<uint8_t>(w, path, '/');
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_path_open(w2c_wasi__snapshot__preview1 *w, u32 dirfd, u32 /*dirflags*/,
                                          u32 path, u32 path_len, u32 oflags, u64 rights, u64 /*inherit*/,
                                          u32 fdflags, u32 out) {
    if (dirfd != PREOPEN_FD) return W_BADF;
    std::string p = "/" + std::string((const char *)mem(w) + path, path_len);
    int flags = (rights & (1ull << 6)) ? ((rights & (1ull << 1)) ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (oflags & 1) flags |= O_CREAT;
    if (oflags & 2) flags |= O_DIRECTORY;
    if (oflags & 4) flags |= O_EXCL;
    if (oflags & 8) flags |= O_TRUNC;
    if (fdflags & 1) flags |= O_APPEND;
    const int h = ::open(p.c_str(), flags, 0644);
    if (h < 0) return errno_to_wasi(errno);
    g_fds.push_back(h);
    wr<uint32_t>(w, out, (uint32_t)(g_fds.size() - 1 + 4));
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_environ_sizes_get(w2c_wasi__snapshot__preview1 *w, u32 count, u32 size) {
    const auto &env = guest_env();
    uint32_t bytes = 0;
    for (const auto &e : env) bytes += (uint32_t)e.size() + 1;
    wr<uint32_t>(w, count, (uint32_t)env.size());
    wr<uint32_t>(w, size, bytes);
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_environ_get(w2c_wasi__snapshot__preview1 *w, u32 environ, u32 buf) {
    uint32_t at = buf, i = 0;
    for (const auto &e : guest_env()) {
        wr<uint32_t>(w, environ + 4 * i++, at);
        std::memcpy(mem(w) + at, e.c_str(), e.size() + 1);
        at += (uint32_t)e.size() + 1;
    }
    return W_SUCCESS;
}

u32 w2c_wasi__snapshot__preview1_clock_time_get(w2c_wasi__snapshot__preview1 *w, u32 id, u64, u32 out) {
    timespec ts{};
    clock_gettime(id == 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC, &ts);
    wr<uint64_t>(w, out, (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
    return W_SUCCESS;
}

void w2c_wasi__snapshot__preview1_proc_exit(w2c_wasi__snapshot__preview1 *, u32 code) {
    std::fprintf(stderr, "guest: proc_exit(%u)\n", code);
    std::exit((int)code);
}

}  // extern "C"

// The host's handle on the shim (guest_vm.cpp instantiates with it).
w2c_wasi__snapshot__preview1 *wasi_shim_create(w2c_game *instance) {
    static w2c_wasi__snapshot__preview1 shim;
    shim.instance = instance;
    return &shim;
}
