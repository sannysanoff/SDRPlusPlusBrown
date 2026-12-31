// shim server: a standalone process that dlopens the real libraries and
// serves them to the SDR++ process over TCP on loopback. Single binary: no
// library is linked at build time, all are hard-coded here and dlopen'd.
#include "server.h"
#include "../shim_shm.h"
#include "../shim_profile.h"

#include <arpa/inet.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

#ifdef __APPLE__
#include <os/os_sync_wait_on_address.h>
#endif

namespace {

int g_conn = -1;
int g_rfd = -1;
int g_wfd = -1;
std::mutex g_send_mu;
char g_srv_err[512];

/* ---- shared-memory transport ---- */

bool g_use_shm = false;
ShmRing g_shm_in;    /* client -> server */
ShmRing g_shm_out;   /* server -> client */
ShmMainMb* g_shm_main = nullptr;
uint8_t* g_shm_main_req = nullptr;
uint8_t* g_shm_main_rsp = nullptr;
ShmHdr* g_shm_hdr = nullptr;
uint8_t* g_shm_base = nullptr;
uint32_t g_srv_main_req_seen = 0;
uint32_t g_srv_main_wake_seen = 0;

#ifdef __APPLE__
static int srv_shm_wait(uint32_t* addr, uint32_t expected) {
    for (;;) {
        int r = os_sync_wait_on_address((void*)addr, (uint64_t)expected, 4,
                                        OS_SYNC_WAIT_ON_ADDRESS_SHARED);
        if (r >= 0) return 0;
        if (errno == EINTR || errno == EFAULT || errno == ENOMEM) continue;
        return -1;
    }
}

static int srv_shm_wake(uint32_t* addr) {
    return os_sync_wake_by_address_any((void*)addr, 4, OS_SYNC_WAKE_BY_ADDRESS_SHARED);
}
#else
static int srv_shm_wait(uint32_t* addr, uint32_t expected) { (void)addr; (void)expected; return -1; }
static int srv_shm_wake(uint32_t* addr) { (void)addr; return 0; }
#endif

uint8_t g_rbuf[65536];
size_t g_rpos = 0;
size_t g_rlen = 0;

void parent_watch_loop(pid_t parent) {
    for (;;) {
        usleep(50000);
        if (getppid() != parent) { _exit(0); }
    }
}

void read_exact(void* dst, size_t n) {
    if (g_use_shm) {
        uint8_t* p = (uint8_t*)dst;
        while (n) {
            size_t got = shm_ring_read_some(&g_shm_in, p, n);
            p += got;
            n -= got;
        }
        return;
    }
    uint8_t* p = (uint8_t*)dst;
    while (n) {
        if (g_rpos < g_rlen) {
            size_t take = g_rlen - g_rpos;
            if (take > n) take = n;
            memcpy(p, g_rbuf + g_rpos, take);
            g_rpos += take;
            p += take;
            n -= take;
            continue;
        }
        g_rpos = 0;
        g_rlen = 0;
        if (n >= sizeof(g_rbuf)) {
            ssize_t r = read(g_rfd, p, n);
            if (r <= 0) srv::die("channel broken on read (%s)", r == 0 ? "EOF" : strerror(errno));
            p += r;
            n -= (size_t)r;
            continue;
        }
        ssize_t r = read(g_rfd, g_rbuf, sizeof(g_rbuf));
        if (r <= 0) srv::die("channel broken on read (%s)", r == 0 ? "EOF" : strerror(errno));
        g_rlen = (size_t)r;
    }
}

void write_full(const void* src, size_t n) {
    std::lock_guard<std::mutex> lk(g_send_mu);
    const uint8_t* p = (const uint8_t*)src;
    if (g_use_shm) {
        shm_ring_write(&g_shm_out, p, n, 1);
        return;
    }
    while (n) {
        ssize_t r = write(g_wfd, p, n);
        if (r <= 0) {
            srv::die("channel broken on write (%s)", errno == EPIPE ? "EPIPE" : strerror(errno));
        }
        p += r;
        n -= (size_t)r;
    }
}

// Outbound frames are handed to a single writer thread. Multiple client
// threads now run concurrently on their own server threads, so writing under
// one shared mutex made the workers spin on each other; the writer batches
// queued replies into as few write syscalls as possible.
std::mutex g_out_mu;
std::condition_variable g_out_cv;
std::deque<std::vector<uint8_t>> g_out_q;

void write_all_raw(const void* src, size_t n) {
    const uint8_t* p = (const uint8_t*)src;
    while (n) {
        ssize_t r = write(g_wfd, p, n);
        if (r <= 0) {
            srv::die("channel broken on write (%s)", errno == EPIPE ? "EPIPE" : strerror(errno));
        }
        p += r;
        n -= (size_t)r;
    }
}

void writer_loop() {
    std::deque<std::vector<uint8_t>> batch;
    std::vector<uint8_t> combined;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(g_out_mu);
            g_out_cv.wait(lk, [] { return !g_out_q.empty(); });
            batch.swap(g_out_q);
        }
        if (g_use_shm) {
            for (auto& f : batch) shm_ring_write(&g_shm_out, f.data(), f.size(), 0);
            if (!batch.empty()) shm_ring_notify(&g_shm_out);
            batch.clear();
            continue;
        }
        if (batch.size() == 1) {
            write_all_raw(batch.front().data(), batch.front().size());
        }
        else {
            size_t total = 0;
            for (auto& f : batch) total += f.size();
            combined.clear();
            combined.reserve(total);
            for (auto& f : batch) combined.insert(combined.end(), f.begin(), f.end());
            write_all_raw(combined.data(), combined.size());
        }
        batch.clear();
    }
}

void send_frame(uint32_t kind, uint32_t target, uint32_t id, const void* data, size_t len) {
    FrameHdr h;
    h.len = (uint32_t)len;
    h.kind = kind;
    h.target = target;
    h.id = id;
    std::vector<uint8_t> frame(sizeof(h) + len);
    memcpy(frame.data(), &h, sizeof(h));
    if (len) memcpy(frame.data() + sizeof(h), data, len);
    {
        std::lock_guard<std::mutex> lk(g_out_mu);
        g_out_q.push_back(std::move(frame));
    }
    g_out_cv.notify_one();
}

struct CbWait {
    bool done = false;
    Buf reply;
    std::condition_variable cv;
};

std::mutex g_cb_mu;
std::map<uint32_t, CbWait*> g_cb_waiters;
uint32_t g_cb_call_id = 0;

/* ---- hard-coded library table (paths and dependencies) ---- */

const char* const kPathsLibusb[] = {
    "/opt/homebrew/opt/libusb/lib/libusb-1.0.0.dylib",
    "/usr/local/opt/libusb/lib/libusb-1.0.0.dylib",
    "libusb-1.0.0.dylib",
    nullptr
};
const char* const kPathsAirspy[] = {
    "/opt/homebrew/opt/airspy/lib/libairspy.0.dylib",
    "/usr/local/opt/airspy/lib/libairspy.0.dylib",
    "libairspy.0.dylib",
    nullptr
};
const char* const kPathsAirspyhf[] = {
    "/opt/homebrew/opt/airspyhf/lib/libairspyhf.0.dylib",
    "/usr/local/opt/airspyhf/lib/libairspyhf.0.dylib",
    "libairspyhf.0.dylib",
    nullptr
};
const char* const kPathsHackrf[] = {
    "/opt/homebrew/opt/hackrf/lib/libhackrf.0.dylib",
    "/usr/local/opt/hackrf/lib/libhackrf.0.dylib",
    "libhackrf.0.dylib",
    nullptr
};
const char* const kPathsRtlsdr[] = {
    "/opt/homebrew/opt/librtlsdr/lib/librtlsdr.2.dylib",
    "/usr/local/opt/librtlsdr/lib/librtlsdr.2.dylib",
    "librtlsdr.2.dylib",
    nullptr
};
const char* const kPathsPortaudio[] = {
    "/opt/homebrew/opt/portaudio/lib/libportaudio.2.dylib",
    "/usr/local/opt/portaudio/lib/libportaudio.2.dylib",
    "libportaudio.2.dylib",
    nullptr
};
const char* const kPathsRtaudio[] = {
    "/opt/homebrew/opt/rtaudio/lib/librtaudio.7.dylib",
    "/usr/local/opt/rtaudio/lib/librtaudio.7.dylib",
    "librtaudio.7.dylib",
    nullptr
};
const char* const kPathsVolk[] = {
    "/opt/homebrew/opt/volk/lib/libvolk.3.1.dylib",
    "/usr/local/opt/volk/lib/libvolk.3.1.dylib",
    "libvolk.3.1.dylib",
    nullptr
};
const char* const kPathsFftw3f[] = {
    "/opt/homebrew/opt/fftw/lib/libfftw3f.3.dylib",
    "/usr/local/opt/fftw/lib/libfftw3f.3.dylib",
    "libfftw3f.3.dylib",
    nullptr
};
const char* const kPathsZstd[] = {
    "/opt/homebrew/opt/zstd/lib/libzstd.1.dylib",
    "/usr/local/opt/zstd/lib/libzstd.1.dylib",
    "libzstd.1.dylib",
    nullptr
};
const char* const kPathsGlfw[] = {
    "/opt/homebrew/opt/glfw/lib/libglfw.3.dylib",
    "/usr/local/opt/glfw/lib/libglfw.3.dylib",
    "libglfw.3.dylib",
    nullptr
};
const char* const kPathsOpengl[] = {
    "/System/Library/Frameworks/OpenGL.framework/OpenGL",
    nullptr
};
const char* const kPathsVdsp[] = {
    "/System/Library/Frameworks/Accelerate.framework/Accelerate",
    nullptr
};
const char* const kPathsPlatform[] = {
    "/usr/lib/libSystem.B.dylib",
    nullptr
};
const char* const kPathsCoreaudio[] = {
    "/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox",
    nullptr
};

struct HardLib {
    int index;
    const SvrLib* lib;
    const char* const* paths;
    std::vector<int> deps;   // library indexes that must have loaded first
};

const HardLib kHardLibs[] = {
    { SHIM_LIB_LIBUSB, &srv_lib_libusb, kPathsLibusb, {} },
    { SHIM_LIB_AIRSPY, &srv_lib_airspy, kPathsAirspy, { SHIM_LIB_LIBUSB } },
    { SHIM_LIB_AIRSPYHF, &srv_lib_airspyhf, kPathsAirspyhf, { SHIM_LIB_LIBUSB } },
    { SHIM_LIB_HACKRF, &srv_lib_hackrf, kPathsHackrf, { SHIM_LIB_LIBUSB } },
    { SHIM_LIB_RTLSDR, &srv_lib_rtlsdr, kPathsRtlsdr, { SHIM_LIB_LIBUSB } },
    { SHIM_LIB_PORTAUDIO, &srv_lib_portaudio, kPathsPortaudio, {} },
    { SHIM_LIB_RTAUDIO, &srv_lib_rtaudio, kPathsRtaudio, {} },
    { SHIM_LIB_VOLK, &srv_lib_volk, kPathsVolk, {} },
    { SHIM_LIB_FFTW3F, &srv_lib_fftw, kPathsFftw3f, {} },
    { SHIM_LIB_ZSTD, &srv_lib_zstd, kPathsZstd, {} },
    { SHIM_LIB_VDSP, &srv_lib_vdsp, kPathsVdsp, {} },
    { SHIM_LIB_GLFW, &srv_lib_glfw, kPathsGlfw, {} },
    { SHIM_LIB_OPENGL, &srv_lib_opengl, kPathsOpengl, {} },
    { SHIM_LIB_PLATFORM, &srv_lib_platform, kPathsPlatform, {} },
    { SHIM_LIB_COREAUDIO, &srv_lib_coreaudio, kPathsCoreaudio, {} },
};

/* Libraries whose calls must run on the server's main thread (macOS window
 * creation and the OpenGL context have main-thread / thread affinity). */
bool is_main_thread_lib(int lib) {
    return lib == SHIM_LIB_GLFW || lib == SHIM_LIB_OPENGL;
}

bool g_loaded[SHIM_LIB_COUNT] = {false};
std::string g_err[SHIM_LIB_COUNT];

/* ---- loading ---- */

void load_libraries() {
    for (const HardLib& h : kHardLibs) {
        const char* missingDep = nullptr;
        for (int d : h.deps) {
            if (!g_loaded[d]) { missingDep = shim_lib_name(d); break; }
        }
        if (missingDep) {
            g_err[h.index] = std::string("dependency not loaded: ") + missingDep;
            continue;
        }
        void* handle = nullptr;
        std::string lastErr;
        for (const char* const* p = h.paths; *p; p++) {
            handle = dlopen(*p, RTLD_NOW | RTLD_GLOBAL);
            if (handle) break;
            const char* e = dlerror();
            lastErr = std::string(*p) + ": " + (e ? e : "dlopen failed");
        }
        if (!handle) {
            g_err[h.index] = lastErr;
            continue;
        }
        g_srv_err[0] = 0;
        if (!h.lib->load(handle)) {
            g_err[h.index] = g_srv_err[0] ? std::string(g_srv_err) : std::string("load failed");
            dlclose(handle);
            continue;
        }
        g_loaded[h.index] = true;
    }
}

/* ---- dispatch ---- */

const SvrLib* lib_by_index(int idx) {
    for (const HardLib& h : kHardLibs) {
        if (h.index == idx) return h.lib;
    }
    return nullptr;
}

void handle_call(uint32_t req_id, uint32_t fn, std::vector<uint8_t> payload) {
    int lib = (int)(fn >> 16);
    if (lib < 0 || lib >= SHIM_LIB_COUNT || !g_loaded[lib]) {
        srv::die("call to unloaded library %s (fn 0x%08x)", lib >= 0 && lib < SHIM_LIB_COUNT ? shim_lib_name(lib) : "?", fn);
    }
    const SvrLib* L = lib_by_index(lib);
    BufRd in(payload.data(), payload.size());
    Buf out;
    bool prof = shim_prof_active();
    uint64_t prof_t0 = prof ? shim_prof_now_ns() : 0;
    L->handle(fn, in, out);
    if (prof) {
        uint64_t prof_t1 = shim_prof_now_ns();
        shim_prof_record(prof_t1, prof_t1 - prof_t0, 0, fn, req_id >> SHIM_TID_SHIFT,
                           (uint32_t)payload.size(), (uint32_t)out.b.size());
    }
    send_frame(SH_FRAME_REPLY, 0, req_id, out.data(), out.size());
}

// Client threads are mapped to dedicated server threads (one worker per
// client thread id). Calls from the same client thread keep their ordering
// and see the same server-side thread-local state; calls from different
// client threads run concurrently.
struct LibWork {
    std::mutex mu;
    std::condition_variable cv;
    bool sleeping = false;
    std::deque<std::pair<std::pair<uint32_t,uint32_t>, std::vector<uint8_t>>> q; // ((req,fn),payload)
};

std::mutex g_tid_mu;
std::map<uint32_t, LibWork*> g_tid_work;
std::atomic<LibWork*> g_tid_arr[512] = {};

void tid_worker_loop(LibWork* w) {
    for (;;) {
        uint32_t req_id, fn;
        std::vector<uint8_t> payload;
        {
            std::unique_lock<std::mutex> lk(w->mu);
            while (w->q.empty()) {
                w->sleeping = true;
                w->cv.wait(lk);
            }
            w->sleeping = false;
            auto it = std::move(w->q.front());
            w->q.pop_front();
            req_id = it.first.first;
            fn = it.first.second;
            payload = std::move(it.second);
        }
        handle_call(req_id, fn, std::move(payload));
    }
}

LibWork* tid_queue_slow(uint32_t tid) {
    std::lock_guard<std::mutex> lk(g_tid_mu);
    auto it = g_tid_work.find(tid);
    if (it != g_tid_work.end()) return it->second;
    LibWork* w = new LibWork();
    g_tid_work[tid] = w;
    if (tid < 512) g_tid_arr[tid].store(w, std::memory_order_release);
    std::thread(tid_worker_loop, w).detach();
    return w;
}

LibWork* tid_queue(uint32_t tid) {
    if (tid < 512) {
        LibWork* w = g_tid_arr[tid].load(std::memory_order_acquire);
        if (w) return w;
    }
    return tid_queue_slow(tid);
}

void tid_enqueue(LibWork* w, uint32_t req_id, uint32_t fn, std::vector<uint8_t>&& payload) {
    bool wake = false;
    {
        std::lock_guard<std::mutex> lk(w->mu);
        w->q.push_back({{req_id, fn}, std::move(payload)});
        if (w->sleeping) {
            w->sleeping = false;
            wake = true;
        }
    }
    if (wake) w->cv.notify_one();
}

struct MainTask {
    uint32_t req_id;
    uint32_t fn;
    std::vector<uint8_t> payload;
};

std::mutex g_mtq_mu;
std::condition_variable g_mtq_cv;
std::deque<MainTask> g_mtq;

void handle_call_main(uint32_t req_id, uint32_t fn, const std::vector<uint8_t>& payload) {
    int lib = (int)(fn >> 16);
    if (lib < 0 || lib >= SHIM_LIB_COUNT || !g_loaded[lib]) {
        srv::die("call to unloaded library %s (fn 0x%08x)", lib >= 0 && lib < SHIM_LIB_COUNT ? shim_lib_name(lib) : "?", fn);
    }
    const SvrLib* L = lib_by_index(lib);
    BufRd in(payload.data(), payload.size());
    Buf out;
    bool prof = shim_prof_active();
    uint64_t prof_t0 = prof ? shim_prof_now_ns() : 0;
    L->handle(fn, in, out);
    if (prof) {
        uint64_t prof_t1 = shim_prof_now_ns();
        shim_prof_record(prof_t1, prof_t1 - prof_t0, 0, fn, req_id >> SHIM_TID_SHIFT,
                           (uint32_t)payload.size(), (uint32_t)out.b.size());
    }
    send_frame(SH_FRAME_REPLY, 0, req_id, out.data(), out.size());
}

/* Main-thread calls (GLFW / OpenGL) use the direct shared-memory mailbox
 * instead of the byte rings, so the client main thread and server main
 * thread hand a call/reply across with one futex wake each and no reader,
 * writer or queue thread in between. */
void handle_call_direct(uint32_t fn, uint32_t tid, const uint8_t* payload, uint32_t plen, Buf& out) {
    int lib = (int)(fn >> 16);
    if (lib < 0 || lib >= SHIM_LIB_COUNT || !g_loaded[lib]) {
        srv::die("call to unloaded library %s (fn 0x%08x)", lib >= 0 && lib < SHIM_LIB_COUNT ? shim_lib_name(lib) : "?", fn);
    }
    const SvrLib* L = lib_by_index(lib);
    BufRd in(payload, plen);
    bool prof = shim_prof_active();
    uint64_t prof_t0 = prof ? shim_prof_now_ns() : 0;
    L->handle(fn, in, out);
    if (prof) {
        uint64_t prof_t1 = shim_prof_now_ns();
        shim_prof_record(prof_t1, prof_t1 - prof_t0, 0, fn, tid, plen, (uint32_t)out.b.size());
    }
}

void tid_worker_shm(uint32_t tid) {
    ShmTidMb* mb = &g_shm_hdr->tid_mb[tid];
    uint8_t* req = g_shm_base + SHIM_SHM_TID_REQ_OFF + (size_t)tid * SHIM_SHM_TID_BUF;
    uint8_t* rsp = g_shm_base + SHIM_SHM_TID_RSP_OFF + (size_t)tid * SHIM_SHM_TID_BUF;
    uint32_t seen = 0;
    for (;;) {
        uint32_t seq = __atomic_load_n(&mb->req_seq, __ATOMIC_ACQUIRE);
        if (seq != seen) {
            seen = seq;
            uint32_t fn = mb->req_fn;
            uint32_t len = mb->req_len;
            if (len > SHIM_SHM_TID_BUF) srv::die("tid %u request too large: %u", tid, len);
            Buf out;
            handle_call_direct(fn, tid, req, len, out);
            if (out.b.size() > SHIM_SHM_TID_BUF) {
                srv::die("tid %u reply too large: %zu", tid, out.b.size());
            }
            if (!out.b.empty()) memcpy(rsp, out.b.data(), out.b.size());
            mb->rep_len = (uint32_t)out.b.size();
            uint32_t rseq = __atomic_load_n(&mb->rep_seq, __ATOMIC_RELAXED);
            __atomic_store_n(&mb->rep_seq, rseq + 1, __ATOMIC_RELEASE);
            srv_shm_wake(&mb->rep_seq);
            continue;
        }
        srv_shm_wait(&mb->req_seq, seq);
    }
}

void start_shm_tid_workers() {
    for (uint32_t tid = 2; tid < SHIM_SHM_TID_SLOTS; tid++) {
        std::thread(tid_worker_shm, tid).detach();
    }
}

void main_thread_loop() {
    if (g_use_shm && g_shm_main) {
        ShmMainMb* mb = g_shm_main;
        for (;;) {
            MainTask mt;
            bool have_mt = false;
            {
                std::lock_guard<std::mutex> lk(g_mtq_mu);
                if (!g_mtq.empty()) {
                    mt = std::move(g_mtq.front());
                    g_mtq.pop_front();
                    have_mt = true;
                }
            }
            if (have_mt) {
                handle_call_main(mt.req_id, mt.fn, mt.payload);
                continue;
            }
            uint32_t seq = __atomic_load_n(&mb->req_seq, __ATOMIC_ACQUIRE);
            if (seq != g_srv_main_req_seen) {
                g_srv_main_req_seen = seq;
                uint32_t fn = mb->req_fn;
                uint32_t tid = mb->req_tid;
                uint32_t len = mb->req_len;
                if (len > SHIM_SHM_MAIN_BUF) srv::die("main request too large: %u", len);
                Buf out;
                handle_call_direct(fn, tid, g_shm_main_req, len, out);
                if (out.b.size() > SHIM_SHM_MAIN_BUF) {
                    srv::die("main reply too large: %zu", out.b.size());
                }
                if (!out.b.empty()) memcpy(g_shm_main_rsp, out.b.data(), out.b.size());
                mb->rep_len = (uint32_t)out.b.size();
                uint32_t rseq = __atomic_load_n(&mb->rep_seq, __ATOMIC_RELAXED);
                __atomic_store_n(&mb->rep_seq, rseq + 1, __ATOMIC_RELEASE);
                srv_shm_wake(&mb->rep_seq);
                continue;
            }
            uint32_t w = __atomic_load_n(&mb->wake_seq, __ATOMIC_ACQUIRE);
            if (w != g_srv_main_wake_seen) {
                g_srv_main_wake_seen = w;
                continue;
            }
            srv_shm_wait(&mb->wake_seq, w);
        }
    }
    for (;;) {
        MainTask t;
        {
            std::unique_lock<std::mutex> lk(g_mtq_mu);
            g_mtq_cv.wait(lk, [] { return !g_mtq.empty(); });
            t = std::move(g_mtq.front());
            g_mtq.pop_front();
        }
        handle_call_main(t.req_id, t.fn, t.payload);
    }
}

void reader_loop() {
    for (;;) {
        FrameHdr h;
        read_exact(&h, sizeof(h));
        if (h.len > (256u << 20)) srv::die("protocol: frame too large (%u)", h.len);
        std::vector<uint8_t> payload(h.len);
        if (h.len) read_exact(payload.data(), h.len);
        if (h.kind == SH_FRAME_CALL) {
            int lib = (int)(h.target >> 16);
            uint32_t tid = h.id >> SHIM_TID_SHIFT;
            if (tid == 1 || is_main_thread_lib(lib)) {
                MainTask t;
                t.req_id = h.id;
                t.fn = h.target;
                t.payload = std::move(payload);
                {
                    std::lock_guard<std::mutex> lk(g_mtq_mu);
                    g_mtq.push_back(std::move(t));
                }
                if (g_use_shm && g_shm_main) {
                    uint32_t w = __atomic_load_n(&g_shm_main->wake_seq, __ATOMIC_RELAXED);
                    __atomic_store_n(&g_shm_main->wake_seq, w + 1, __ATOMIC_RELEASE);
                    srv_shm_wake(&g_shm_main->wake_seq);
                }
                else {
                    g_mtq_cv.notify_all();
                }
            }
            else {
                tid_enqueue(tid_queue(tid), h.id, h.target, std::move(payload));
            }
        }
        else if (h.kind == SH_FRAME_CBREPLY) {
            std::lock_guard<std::mutex> lk(g_cb_mu);
            auto it = g_cb_waiters.find(h.id);
            if (it != g_cb_waiters.end()) {
                CbWait* w = it->second;
                w->reply.b.swap(payload);
                w->done = true;
                w->cv.notify_all();
            }
        }
        else {
            srv::die("protocol: unexpected frame kind %u", h.kind);
        }
    }
}

void handshake() {
    uint32_t hello[4];
    read_exact(hello, sizeof(hello));
    if (hello[0] != SHIM_MAGIC) srv::die("client handshake: bad magic 0x%08x", hello[0]);
    if (hello[1] != SHIM_VERSION) srv::die("client handshake: version %u != %u", hello[1], SHIM_VERSION);
    if (hello[2] != SHIM_ENDIAN_PROBE) {
        srv::die("client handshake: endianness mismatch (0x%08x)", hello[2]);
    }
    if (hello[3] != (uint32_t)sizeof(void*)) {
        srv::die("client handshake: pointer size %u != %zu", hello[3], sizeof(void*));
    }
    uint32_t hdr[3] = {SHIM_MAGIC, SHIM_VERSION, (uint32_t)SHIM_LIB_COUNT};
    write_full(hdr, sizeof(hdr));
    for (int i = 0; i < SHIM_LIB_COUNT; i++) {
        std::string name = shim_lib_name(i);
        uint32_t nlen = (uint32_t)name.size();
        uint8_t loaded = g_loaded[i] ? 1 : 0;
        std::string err = g_err[i];
        uint32_t elen = (uint32_t)err.size();
        write_full(&nlen, 4);
        write_full(name.data(), nlen);
        write_full(&loaded, 1);
        write_full(&elen, 4);
        if (elen) write_full(err.data(), elen);
    }
}

} // namespace

namespace srv {

[[noreturn]] void die(const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    fprintf(stderr, "[shim-server] FATAL: %s\n", msg);
    fflush(stderr);
    abort();
}

void send_cb(uint32_t cb_id, const Buf& args, Buf& reply) {
    CbWait w;
    uint32_t id;
    {
        std::lock_guard<std::mutex> lk(g_cb_mu);
        id = ++g_cb_call_id;
        g_cb_waiters[id] = &w;
    }
    send_frame(SH_FRAME_CB, cb_id, id, args.data(), args.size());
    {
        std::unique_lock<std::mutex> lk(g_cb_mu);
        w.cv.wait(lk, [&] { return w.done; });
        g_cb_waiters.erase(id);
    }
    reply.b.swap(w.reply.b);
}

void set_err(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_srv_err, sizeof(g_srv_err), fmt, ap);
    va_end(ap);
}

bool sym(void* handle, const char* name, void** out) {
    void* p = dlsym(handle, name);
    if (!p) {
        set_err("missing symbol %s", name);
        return false;
    }
    *out = p;
    return true;
}

} // namespace srv

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    signal(SIGPIPE, SIG_IGN);
    shim_prof_open(".srv");

    pid_t watch_parent = getppid();
    if (const char* penv = getenv("SDRPP_SHIM_PARENT_PID"); penv && *penv) {
        watch_parent = (pid_t)atoi(penv);
    }
    if (watch_parent > 1) {
        std::thread(parent_watch_loop, watch_parent).detach();
    }

    const char* stdio_env = getenv("SDRPP_SHIM_STDIO");
    if (stdio_env && *stdio_env == '1') {
        // stdio transport: protocol frames arrive on stdin, replies leave on stdout.
        g_rfd = 0;
        g_wfd = 1;
        g_conn = 1;
    }
    else if (const char* shmfd = getenv("SDRPP_SHIM_SHM_FD"); shmfd && *shmfd) {
        // Shared-memory transport: the mapping was created by the client and
        // its descriptor inherited across fork/exec.
        int fd = atoi(shmfd);
        void* base = mmap(nullptr, SHIM_SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (base == MAP_FAILED) srv::die("shm mmap: %s", strerror(errno));
        ShmHdr* hdr = (ShmHdr*)base;
        if (hdr->magic != SHIM_SHM_MAGIC || hdr->version != SHIM_SHM_VERSION) {
            srv::die("shm header mismatch (magic 0x%08x version %u)", hdr->magic, hdr->version);
        }
        shm_ring_init(&g_shm_in, &hdr->c2s, (uint8_t*)base + SHIM_SHM_C2S_OFF, srv_shm_wait, srv_shm_wake);
        shm_ring_init(&g_shm_out, &hdr->s2c, (uint8_t*)base + SHIM_SHM_S2C_OFF, srv_shm_wait, srv_shm_wake);
        g_shm_main = &hdr->main_mb;
        g_shm_main_req = (uint8_t*)base + SHIM_SHM_MAIN_REQ_OFF;
        g_shm_main_rsp = (uint8_t*)base + SHIM_SHM_MAIN_RSP_OFF;
        g_shm_hdr = hdr;
        g_shm_base = (uint8_t*)base;
        g_use_shm = true;
        close(fd);
    }
    else if (const char* connfd = getenv("SDRPP_SHIM_CONN_FD"); connfd && *connfd) {
        // Connected socket handed over by the parent (AF_UNIX socketpair).
        g_conn = atoi(connfd);
        int one = 1;
        setsockopt(g_conn, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        int sbuf = 1 << 20;
        setsockopt(g_conn, SOL_SOCKET, SO_SNDBUF, &sbuf, sizeof(sbuf));
        setsockopt(g_conn, SOL_SOCKET, SO_RCVBUF, &sbuf, sizeof(sbuf));
        g_rfd = g_conn;
        g_wfd = g_conn;
    }
    else {
        int lfd = -1;
        const char* envfd = getenv("SDRPP_SHIM_LISTEN_FD");
        if (envfd && *envfd) {
            lfd = atoi(envfd);
        }
        else {
            // Standalone run: bind our own port and report it.
            lfd = socket(AF_INET, SOCK_STREAM, 0);
            if (lfd < 0) srv::die("socket: %s", strerror(errno));
            int one = 1;
            setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
            sockaddr_in addr;
            memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = 0;
            if (bind(lfd, (sockaddr*)&addr, sizeof(addr)) != 0) srv::die("bind: %s", strerror(errno));
            if (listen(lfd, 1) != 0) srv::die("listen: %s", strerror(errno));
            socklen_t alen = sizeof(addr);
            getsockname(lfd, (sockaddr*)&addr, &alen);
            printf("SDRPP_SHIM_PORT %d\n", ntohs(addr.sin_port));
            fflush(stdout);
        }

        g_conn = accept(lfd, nullptr, nullptr);
        if (g_conn < 0) srv::die("accept: %s", strerror(errno));
        close(lfd);
        int one = 1;
        setsockopt(g_conn, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        setsockopt(g_conn, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        int sbuf = 1 << 20;
        setsockopt(g_conn, SOL_SOCKET, SO_SNDBUF, &sbuf, sizeof(sbuf));
        setsockopt(g_conn, SOL_SOCKET, SO_RCVBUF, &sbuf, sizeof(sbuf));
        g_rfd = g_conn;
        g_wfd = g_conn;
    }

    load_libraries();
    if (g_use_shm) start_shm_tid_workers();
    handshake();

    std::thread(writer_loop).detach();
    std::thread reader(reader_loop);
    main_thread_loop();
    return 0;
}
