// Client-side transport for the shlibs host: spawns the server as a child
// process, runs the RPC reader / callback threads, and aborts the process if
// the channel breaks (EPIPE, EOF, protocol violation).
#include "shlibs_client.h"
#include "shlibs_client_internal.h"
#include "../shlibs_shm.h"
#include "../shlibs_profile.h"

#include <arpa/inet.h>
#include <atomic>
#include <condition_variable>
#include <deque>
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
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/wait.h>
#endif

namespace {

struct LibStatus {
    std::string name;
    bool loaded = false;
    std::string err;
};

int g_fd = -1;
int g_rfd = -1;
int g_wfd = -1;
pid_t g_server_pid = -1;
std::mutex g_write_mu;

void set_parent_pid_env() {
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", (int)getpid());
    setenv("SDRPP_SHLIBS_PARENT_PID", buf, 1);
}
LibStatus* g_libs_get() {
    static LibStatus* arr = nullptr;
    if (!arr) arr = new LibStatus[LIB_COUNT];
    return arr;
}
#define g_libs g_libs_get()
bool g_inited = false;
bool g_init_running = false;
const char* g_last_missing = nullptr;
std::string g_last_missing_storage;

[[noreturn]] void die(const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    fprintf(stderr, "[shlibs] FATAL: %s\n", msg);
    fflush(stderr);
    abort();
}

uint8_t g_rbuf[65536];
size_t g_rpos = 0;
size_t g_rlen = 0;

/* ---- shared-memory transport ---- */

bool g_use_shm = false;
ShmRing g_shm_out;   /* client -> server */
ShmRing g_shm_in;    /* server -> client */
ShmMainMb* g_shm_main = nullptr;
uint8_t* g_shm_main_req = nullptr;
uint8_t* g_shm_main_rsp = nullptr;
ShmHdr* g_shm_hdr = nullptr;
uint8_t* g_shm_base = nullptr;
uint32_t g_shm_tid_rseq[SHLIBS_SHM_TID_SLOTS] = {};
std::mutex g_shm_main_mu;
uint32_t g_shm_main_rseq = 0;

#if defined(__aarch64__) || defined(__arm64__)
typedef long (*ShmWait2Fn)(uint32_t, void*, uint64_t, uint64_t, uint64_t);
typedef long (*ShmWakeFn)(uint32_t, void*, uint64_t);
static ShmWait2Fn g_futex_wait2 = nullptr;
static ShmWakeFn g_futex_wake = nullptr;

// ftlc does not resolve arbitrary libSystem symbols, so the client invokes
// the same Darwin ulock syscalls that os_sync_wait_on_address and
// os_sync_wake_by_address_any wrap (__ulock_wait2 #544 / __ulock_wake #516
// with the 4-byte shared operation 0x1000003). The tiny stubs are emitted
// into an executable page: movz x16,<nr>; svc #0x80; csel-like sign-off; ret.
static void init_futex_trampoline() {
    if (g_futex_wait2) return;
    void* page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) die("futex trampoline mmap: %s", strerror(errno));
    uint32_t* w = (uint32_t*)page;
    w[0] = 0xD2804410u; /* mov x16, #0x220 (SYS_ulock_wait2) */
    w[1] = 0xD4001001u; /* svc #0x80 */
    w[2] = 0x54000043u; /* b.cc +8 (carry clear -> ret) */
    w[3] = 0xCB0003E0u; /* neg x0, x0 (error -> -errno) */
    w[4] = 0xD65F03C0u; /* ret */
    uint32_t* w2 = w + 8;
    w2[0] = 0xD2804090u; /* mov x16, #0x204 (SYS_ulock_wake) */
    w2[1] = 0xD4001001u;
    w2[2] = 0x54000043u;
    w2[3] = 0xCB0003E0u;
    w2[4] = 0xD65F03C0u;
    if (mprotect(page, 4096, PROT_READ | PROT_EXEC) != 0) {
        die("futex trampoline mprotect: %s", strerror(errno));
    }
    g_futex_wake = (ShmWakeFn)w2;
    g_futex_wait2 = (ShmWait2Fn)page;
}
#endif

static int cli_shm_wait(uint32_t* addr, uint32_t expected) {
#if defined(__aarch64__) || defined(__arm64__)
    for (;;) {
        long r = g_futex_wait2(SHLIBS_SHM_ULOCK_SHARED_4, addr, expected, 0, 0);
        if (r == 0) return 0;
        if (r == -EINTR || r == -EFAULT || r == -ENOMEM) continue;
        return (int)r;
    }
#else
    (void)addr; (void)expected;
    return -1;
#endif
}

static int cli_shm_wake(uint32_t* addr) {
#if defined(__aarch64__) || defined(__arm64__)
    return (int)g_futex_wake(SHLIBS_SHM_ULOCK_SHARED_4, addr, 0);
#else
    (void)addr;
    return 0;
#endif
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
            if (r <= 0) die("channel broken on read (%s)", r == 0 ? "EOF" : strerror(errno));
            p += r;
            n -= (size_t)r;
            continue;
        }
        ssize_t r = read(g_rfd, g_rbuf, sizeof(g_rbuf));
        if (r <= 0) die("channel broken on read (%s)", r == 0 ? "EOF" : strerror(errno));
        g_rlen = (size_t)r;
    }
}

void write_full(const void* src, size_t n) {
    std::lock_guard<std::mutex> lk(g_write_mu);
    const uint8_t* p = (const uint8_t*)src;
    if (g_use_shm) {
        shm_ring_write(&g_shm_out, p, n, 1);
        return;
    }
    while (n) {
        ssize_t r = write(g_wfd, p, n);
        if (r <= 0) {
            die("channel broken on write (fd %d: %s)", g_wfd, errno == EPIPE ? "EPIPE" : strerror(errno));
        }
        p += r;
        n -= (size_t)r;
    }
}

void send_frame(uint32_t kind, uint32_t target, uint32_t id, const void* data, size_t len) {
    FrameHdr h;
    h.len = (uint32_t)len;
    h.kind = kind;
    h.target = target;
    h.id = id;
    if (g_use_shm) {
        std::lock_guard<std::mutex> lk(g_write_mu);
        shm_ring_write(&g_shm_out, &h, sizeof(h), 0);
        if (len) shm_ring_write(&g_shm_out, data, len, 0);
        shm_ring_notify(&g_shm_out);
        return;
    }
    // Single write so frame header and payload are not split by other threads.
    if (len == 0) {
        write_full(&h, sizeof(h));
        return;
    }
    static thread_local std::vector<uint8_t> tmp;
    tmp.resize(sizeof(h) + len);
    memcpy(tmp.data(), &h, sizeof(h));
    memcpy(tmp.data() + sizeof(h), data, len);
    write_full(tmp.data(), tmp.size());
}

/* ---- pending RPC calls ---- */

// Fixed-size slot table: request id is slot + 1, so the reply path needs
// neither a map lookup nor an allocation, and callers can spin on the state
// word instead of paying a condition-variable round trip for every RPC.
struct Slot {
    std::atomic<uint32_t> state{0}; // 0 free, 1 waiting, 2 done
    Buf reply;
    std::condition_variable cv;
};
constexpr int SHLIBS_SLOTS = (int)SHLIBS_SLOT_MASK;
Slot g_slots[SHLIBS_SLOTS];
std::mutex g_slot_wait_mu;

// First client thread to make a call (the main thread) gets tid 1; every
// other thread gets a fresh id. The server maps each tid to one persistent
// server thread.
std::atomic<uint32_t> g_next_tid{1};
thread_local uint32_t g_my_tid = 0;
uint32_t my_tid() {
    if (!g_my_tid) g_my_tid = g_next_tid.fetch_add(1, std::memory_order_relaxed);
    return g_my_tid;
}

/* ---- callbacks ---- */

struct CbEntry {
    int kind = 0;
    void* fn = nullptr;
    void* ctx = nullptr;
};

struct CbEvent {
    uint32_t call_id;
    uint32_t cb_id;
    std::vector<uint8_t> payload;
};

std::mutex g_cb_mu;
std::map<uint32_t, CbEntry> g_cbs;
uint32_t g_cbid = 0;

std::mutex g_cbq_mu;
std::condition_variable g_cbq_cv;
std::deque<CbEvent> g_cbq;

/* GLFW callbacks are acknowledged to the server immediately and executed on
 * the main thread by drain_main_callbacks() once the triggering call returns.
 * That keeps ImGui's input handling on the thread that owns the UI state. */
struct MainCb { uint32_t cb_id; std::vector<uint8_t> payload; };
std::mutex g_maincb_mu;
std::deque<MainCb> g_maincb;

void server_watch_loop() {
    for (;;) {
        usleep(50000);
        if (g_server_pid <= 0) { continue; }
        int status = 0;
        pid_t r = waitpid(g_server_pid, &status, WNOHANG);
        if (r == g_server_pid) {
            fprintf(stderr, "[shlibs] FATAL: server process %d exited (status 0x%x)\n",
                    (int)g_server_pid, status);
            fflush(stderr);
            abort();
        }
        if (r < 0 && errno == ECHILD) {
            if (kill(g_server_pid, 0) != 0 && errno == ESRCH) {
                fprintf(stderr, "[shlibs] FATAL: server process %d disappeared\n",
                        (int)g_server_pid);
                fflush(stderr);
                abort();
            }
        }
    }
}

void reader_thread() {
    for (;;) {
        FrameHdr h;
        read_exact(&h, sizeof(h));
        if (h.len > (256u << 20)) { die("protocol: frame too large (%u)", h.len); }
        std::vector<uint8_t> payload(h.len);
        if (h.len) read_exact(payload.data(), h.len);
        if (h.kind == SH_FRAME_REPLY) {
            uint32_t slot = h.id & SHLIBS_SLOT_MASK;
            if (slot == 0 || slot > (uint32_t)SHLIBS_SLOTS) {
                die("protocol: reply for unknown request %u", h.id);
            }
            Slot& sl = g_slots[slot - 1];
            {
                std::lock_guard<std::mutex> lk(g_slot_wait_mu);
                if (sl.state.load(std::memory_order_relaxed) != 1) {
                    die("protocol: reply for idle request %u", h.id);
                }
                sl.reply.b.swap(payload);
                sl.state.store(2, std::memory_order_release);
            }
            sl.cv.notify_one();
        }
        else if (h.kind == SH_FRAME_CB) {
            int kind = 0;
            {
                std::lock_guard<std::mutex> lk(g_cb_mu);
                auto it = g_cbs.find(h.target);
                if (it != g_cbs.end()) kind = it->second.kind;
            }
            if (kind >= CB_GLFW_ERROR && kind <= CB_GLFW_MONITOR) {
                send_frame(SH_FRAME_CBREPLY, 0, h.id, nullptr, 0);
                std::lock_guard<std::mutex> lk(g_maincb_mu);
                MainCb mc;
                mc.cb_id = h.target;
                mc.payload.swap(payload);
                g_maincb.push_back(std::move(mc));
            }
            else {
                std::lock_guard<std::mutex> lk(g_cbq_mu);
                CbEvent ev;
                ev.call_id = h.id;
                ev.cb_id = h.target;
                ev.payload.swap(payload);
                g_cbq.push_back(std::move(ev));
                g_cbq_cv.notify_all();
            }
        }
        else {
            die("protocol: unexpected frame kind %u", h.kind);
        }
    }
}

void callback_thread() {
    for (;;) {
        CbEvent ev;
        {
            std::unique_lock<std::mutex> lk(g_cbq_mu);
            g_cbq_cv.wait(lk, [] { return !g_cbq.empty(); });
            ev = std::move(g_cbq.front());
            g_cbq.pop_front();
        }
        CbEntry e;
        bool found = false;
        {
            std::lock_guard<std::mutex> lk(g_cb_mu);
            auto it = g_cbs.find(ev.cb_id);
            if (it != g_cbs.end()) {
                e = it->second;
                found = true;
            }
        }
        Buf reply;
        if (found) {
            BufRd rd(ev.payload.data(), ev.payload.size());
            shlibs::cb_handle(ev.cb_id, e.kind, e.fn, e.ctx, rd, reply);
        }
        else {
            // Entry is gone (stream was torn down); answer so the server
            // callback thread is not left waiting. Payload zeros of the
            // expected shape are the caller's responsibility to avoid.
            int32_t z = 0;
            reply.put(z);
        }
        send_frame(SH_FRAME_CBREPLY, 0, ev.call_id, reply.data(), reply.size());
    }
}

std::string executable_dir() {
#ifdef __APPLE__
    char path[4096];
    uint32_t sz = sizeof(path);
    if (_NSGetExecutablePath(path, &sz) != 0) return ".";
    char real[4096];
    if (!realpath(path, real)) return ".";
    std::string s(real);
#else
    char path[4096];
    ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n <= 0) return ".";
    path[n] = 0;
    std::string s(path);
#endif
    size_t pos = s.find_last_of('/');
    return pos == std::string::npos ? "." : s.substr(0, pos);
}

std::string server_path() {
    if (const char* e = getenv("SDRPP_SHLIBS_SERVER")) {
        if (*e) return e;
    }
    return executable_dir() + "/sdrpp_shlibs_server";
}

void spawn_and_connect_shmem() {
#if defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
    char path[128];
    snprintf(path, sizeof(path), "/tmp/sdrpp-shm-%d", (int)getpid());
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0 && errno == EEXIST) {
        unlink(path);
        fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    }
    if (fd < 0) die("shm open: %s", strerror(errno));
    if (ftruncate(fd, (off_t)SHLIBS_SHM_SIZE) != 0) die("shm ftruncate: %s", strerror(errno));
    void* base = mmap(nullptr, SHLIBS_SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (base == MAP_FAILED) die("shm mmap: %s", strerror(errno));
    ShmHdr* hdr = (ShmHdr*)base;
    memset(hdr, 0, sizeof(*hdr));
    hdr->magic = SHLIBS_SHM_MAGIC;
    hdr->version = SHLIBS_SHM_VERSION;
    init_futex_trampoline();
    shm_ring_init(&g_shm_out, &hdr->c2s, (uint8_t*)base + SHLIBS_SHM_C2S_OFF, cli_shm_wait, cli_shm_wake);
    shm_ring_init(&g_shm_in, &hdr->s2c, (uint8_t*)base + SHLIBS_SHM_S2C_OFF, cli_shm_wait, cli_shm_wake);
    g_shm_main = &hdr->main_mb;
    g_shm_main_req = (uint8_t*)base + SHLIBS_SHM_MAIN_REQ_OFF;
    g_shm_main_rsp = (uint8_t*)base + SHLIBS_SHM_MAIN_RSP_OFF;
    g_shm_hdr = hdr;
    g_shm_base = (uint8_t*)base;
    g_use_shm = true;

    std::string exe = server_path();
    char fdbuf[32];
    snprintf(fdbuf, sizeof(fdbuf), "%d", fd);
    setenv("SDRPP_SHLIBS_SHM_FD", fdbuf, 1);
    pid_t pid = fork();
    if (pid < 0) die("fork: %s", strerror(errno));
    if (pid == 0) {
        execl(exe.c_str(), exe.c_str(), (char*)nullptr);
        fprintf(stderr, "[shlibs] could not exec %s: %s\n", exe.c_str(), strerror(errno));
        _exit(127);
    }
    g_server_pid = pid;
    close(fd);
    unlink(path);
#else
    die("shared-memory transport is only implemented on arm64 macOS");
#endif
}

void spawn_and_connect() {
    set_parent_pid_env();
    const char* transport = getenv("SDRPP_SHLIBS_TRANSPORT");
    bool use_stdio = transport && strcmp(transport, "stdio") == 0;
    bool use_tcp = transport && (strcmp(transport, "tcp") == 0 || strcmp(transport, "socket") == 0);
    bool use_unix = transport && (strcmp(transport, "unix") == 0 || strcmp(transport, "socketpair") == 0);
    bool use_shm = transport && (strcmp(transport, "shmem") == 0 || strcmp(transport, "shm") == 0);
    if (!use_stdio && !use_tcp && !use_unix && !use_shm) {
#ifdef __APPLE__
        use_shm = true;
#endif
    }
    if (use_shm) {
        spawn_and_connect_shmem();
        return;
    }
    if (!use_stdio && !use_tcp) {
        // AF_UNIX socketpair. Full-duplex, no TCP stack in the path, and the
        // connected descriptor is inherited by the child.
        int sv[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) die("socketpair: %s", strerror(errno));
        std::string exe = server_path();
        char fdbuf[32];
        snprintf(fdbuf, sizeof(fdbuf), "%d", sv[1]);
        setenv("SDRPP_SHLIBS_CONN_FD", fdbuf, 1);
        pid_t pid = fork();
        if (pid < 0) die("fork: %s", strerror(errno));
        if (pid == 0) {
            close(sv[0]);
            execl(exe.c_str(), exe.c_str(), (char*)nullptr);
            fprintf(stderr, "[shlibs] could not exec %s: %s\n", exe.c_str(), strerror(errno));
            _exit(127);
        }
        g_server_pid = pid;
        close(sv[1]);
        int one = 1;
        setsockopt(sv[0], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        int sbuf = 1 << 20;
        setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &sbuf, sizeof(sbuf));
        setsockopt(sv[0], SOL_SOCKET, SO_RCVBUF, &sbuf, sizeof(sbuf));
        g_fd = sv[0];
        g_rfd = sv[0];
        g_wfd = sv[0];
        return;
    }
    if (use_stdio) {
        int c2s[2], s2c[2];
        if (pipe(c2s) != 0) die("pipe: %s", strerror(errno));
        if (pipe(s2c) != 0) die("pipe: %s", strerror(errno));
        std::string exe = server_path();
        pid_t pid = fork();
        if (pid < 0) die("fork: %s", strerror(errno));
        if (pid == 0) {
            dup2(c2s[0], 0);
            dup2(s2c[1], 1);
            close(c2s[0]); close(c2s[1]);
            close(s2c[0]); close(s2c[1]);
            setenv("SDRPP_SHLIBS_STDIO", "1", 1);
            execl(exe.c_str(), exe.c_str(), (char*)nullptr);
            fprintf(stderr, "[shlibs] could not exec %s: %s\n", exe.c_str(), strerror(errno));
            _exit(127);
        }
        g_server_pid = pid;
        close(c2s[0]);
        close(s2c[1]);
        g_rfd = s2c[0];
        g_wfd = c2s[1];
        g_fd = g_wfd;
        return;
    }
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) die("socket: %s", strerror(errno));
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(lfd, (sockaddr*)&addr, sizeof(addr)) != 0) die("bind: %s", strerror(errno));
    if (listen(lfd, 1) != 0) die("listen: %s", strerror(errno));

    socklen_t alen = sizeof(addr);
    if (getsockname(lfd, (sockaddr*)&addr, &alen) != 0) die("getsockname: %s", strerror(errno));
    int port = ntohs(addr.sin_port);

    char fdbuf[32];
    snprintf(fdbuf, sizeof(fdbuf), "%d", lfd);
    setenv("SDRPP_SHLIBS_LISTEN_FD", fdbuf, 1);

    std::string exe = server_path();
    pid_t pid = fork();
    if (pid < 0) die("fork: %s", strerror(errno));
    if (pid == 0) {
        execl(exe.c_str(), exe.c_str(), (char*)nullptr);
        fprintf(stderr, "[shlibs] could not exec %s: %s\n", exe.c_str(), strerror(errno));
        _exit(127);
    }
    g_server_pid = pid;
    close(lfd);

    int fd = -1;
    for (int i = 0; i < 2000; i++) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) die("socket: %s", strerror(errno));
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        if (connect(fd, (sockaddr*)&addr, sizeof(addr)) == 0) break;
        close(fd);
        fd = -1;
        usleep(2000);
    }
    if (fd < 0) die("could not connect to shlibs server on 127.0.0.1:%d", port);
    g_fd = fd;
    g_rfd = fd;
    g_wfd = fd;
}

void handshake() {
    struct {
        uint32_t magic;
        uint32_t version;
        uint32_t endian;
        uint32_t ptr_size;
    } hello;
    hello.magic = SHLIBS_MAGIC;
    hello.version = SHLIBS_VERSION;
    hello.endian = SHLIBS_ENDIAN_PROBE;
    hello.ptr_size = (uint32_t)sizeof(void*);
    write_full(&hello, sizeof(hello));

    uint32_t hdr[3];
    read_exact(hdr, sizeof(hdr));
    if (hdr[0] != SHLIBS_MAGIC) die("server handshake: bad magic 0x%08x", hdr[0]);
    if (hdr[1] != SHLIBS_VERSION) die("server handshake: version %u != %u", hdr[1], SHLIBS_VERSION);
    uint32_t count = hdr[2];
    if (count > (uint32_t)LIB_COUNT) count = LIB_COUNT;
    for (int i = 0; i < LIB_COUNT; i++) { g_libs[i].name = shlibs_lib_name(i); g_libs[i].loaded = false; }
    for (uint32_t i = 0; i < hdr[2]; i++) {
        uint32_t nlen;
        read_exact(&nlen, 4);
        std::string name(nlen, 0);
        if (nlen) read_exact(&name[0], nlen);
        uint8_t loaded = 0;
        read_exact(&loaded, 1);
        uint32_t elen;
        read_exact(&elen, 4);
        std::string err(elen, 0);
        if (elen) read_exact(&err[0], elen);
        for (int k = 0; k < LIB_COUNT; k++) {
            if (g_libs[k].name == name) {
                g_libs[k].loaded = loaded != 0;
                g_libs[k].err = err;
                break;
            }
        }
    }
    for (int i = 0; i < LIB_COUNT; i++) {
        if (g_libs[i].loaded) continue;
        fprintf(stderr, "[shlibs] library not loaded: %s (%s)\n", g_libs[i].name.c_str(),
                g_libs[i].err.empty() ? "not provided by server" : g_libs[i].err.c_str());
    }
}

} // namespace

namespace shlibs {

bool lib_ok(int lib) {
    if (lib < 0 || lib >= LIB_COUNT) return false;
    return g_libs[lib].loaded;
}

void call(uint32_t fn, const Buf& args, Buf& reply) {
    if (!g_inited && !g_init_running) {
        g_init_running = true;
        sdrpp_shlibs_client_init();
    }
    uint32_t tid = my_tid();
    uint64_t prof_t0 = shlibs_prof_active() ? shlibs_prof_now_ns() : 0;
    int fnlib = (int)(fn >> 16);
    if (g_use_shm && g_shm_main &&
        (tid == 1 || fnlib == LIB_GLFW || fnlib == LIB_OPENGL) &&
        args.size() <= SHLIBS_SHM_MAIN_BUF) {
        std::lock_guard<std::mutex> lk(g_shm_main_mu);
        ShmMainMb* mb = g_shm_main;
        if (args.size()) memcpy(g_shm_main_req, args.data(), args.size());
        mb->req_fn = fn;
        mb->req_tid = tid;
        mb->req_len = (uint32_t)args.size();
        uint32_t seq = __atomic_load_n(&mb->req_seq, __ATOMIC_RELAXED);
        __atomic_store_n(&mb->req_seq, seq + 1, __ATOMIC_RELEASE);
        uint32_t wseq = __atomic_load_n(&mb->wake_seq, __ATOMIC_RELAXED);
        __atomic_store_n(&mb->wake_seq, wseq + 1, __ATOMIC_RELEASE);
        cli_shm_wake(&mb->wake_seq);
        uint32_t rseen = g_shm_main_rseq;
        for (;;) {
            uint32_t r = __atomic_load_n(&mb->rep_seq, __ATOMIC_ACQUIRE);
            if (r != rseen) { g_shm_main_rseq = r; break; }
            cli_shm_wait(&mb->rep_seq, r);
        }
        uint32_t rlen = mb->rep_len;
        reply.b.resize(rlen);
        if (rlen) memcpy(reply.b.data(), g_shm_main_rsp, rlen);
        if (prof_t0) {
            uint64_t prof_t1 = shlibs_prof_now_ns();
            shlibs_prof_record(prof_t1, prof_t1 - prof_t0, 1, fn, tid,
                               (uint32_t)args.size(), rlen);
        }
        return;
    }
    if (g_use_shm && g_shm_hdr && tid >= 2 && tid < SHLIBS_SHM_TID_SLOTS &&
        args.size() <= SHLIBS_SHM_TID_BUF) {
        ShmTidMb* mb = &g_shm_hdr->tid_mb[tid];
        uint8_t* req = g_shm_base + SHLIBS_SHM_TID_REQ_OFF + (size_t)tid * SHLIBS_SHM_TID_BUF;
        uint8_t* rsp = g_shm_base + SHLIBS_SHM_TID_RSP_OFF + (size_t)tid * SHLIBS_SHM_TID_BUF;
        if (args.size()) memcpy(req, args.data(), args.size());
        mb->req_fn = fn;
        mb->req_len = (uint32_t)args.size();
        uint32_t seq = __atomic_load_n(&mb->req_seq, __ATOMIC_RELAXED);
        __atomic_store_n(&mb->req_seq, seq + 1, __ATOMIC_RELEASE);
        cli_shm_wake(&mb->req_seq);
        uint32_t rseen = g_shm_tid_rseq[tid];
        for (;;) {
            uint32_t r = __atomic_load_n(&mb->rep_seq, __ATOMIC_ACQUIRE);
            if (r != rseen) { g_shm_tid_rseq[tid] = r; break; }
            cli_shm_wait(&mb->rep_seq, r);
        }
        uint32_t rlen = mb->rep_len;
        reply.b.resize(rlen);
        if (rlen) memcpy(reply.b.data(), rsp, rlen);
        if (prof_t0) {
            uint64_t prof_t1 = shlibs_prof_now_ns();
            shlibs_prof_record(prof_t1, prof_t1 - prof_t0, 1, fn, tid,
                               (uint32_t)args.size(), rlen);
        }
        return;
    }
    int idx = -1;
    for (int i = 0; i < SHLIBS_SLOTS; i++) {
        uint32_t expected = 0;
        if (g_slots[i].state.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
            idx = i;
            break;
        }
    }
    if (idx < 0) die("too many pending RPC calls");
    Slot& sl = g_slots[idx];
    uint32_t id = (tid << SHLIBS_TID_SHIFT) | ((uint32_t)idx + 1);
    send_frame(SH_FRAME_CALL, fn, id, args.data(), args.size());
    uint32_t st = sl.state.load(std::memory_order_acquire);
    if (st != 2) {
        // A tiny spin catches already-arrived replies without paying a
        // condition-variable round trip; longer calls sleep on the cv.
        for (int sp = 0; sp < 32; sp++) {
            st = sl.state.load(std::memory_order_acquire);
            if (st == 2) break;
        }
    }
    if (st != 2) {
        std::unique_lock<std::mutex> lk(g_slot_wait_mu);
        sl.cv.wait(lk, [&] { return sl.state.load(std::memory_order_acquire) == 2; });
        lk.unlock();
    }
    reply.b.swap(sl.reply.b);
    sl.reply.b.clear();
    sl.state.store(0, std::memory_order_release);
    if (prof_t0) {
        uint64_t prof_t1 = shlibs_prof_now_ns();
        shlibs_prof_record(prof_t1, prof_t1 - prof_t0, 1, fn, tid,
                           (uint32_t)args.size(), (uint32_t)reply.b.size());
    }
}

uint32_t cb_alloc(int kind, void* fn, void* ctx) {
    std::lock_guard<std::mutex> lk(g_cb_mu);
    uint32_t id = ++g_cbid;
    g_cbs[id] = CbEntry{kind, fn, ctx};
    return id;
}

void cb_free(uint32_t id) {
    if (!id) return;
    std::lock_guard<std::mutex> lk(g_cb_mu);
    g_cbs.erase(id);
}

void send_cbreply(uint32_t call_id, const Buf& payload) {
    send_frame(SH_FRAME_CBREPLY, 0, call_id, payload.data(), payload.size());
}

} // namespace shlibs

extern "C" void sdrpp_shlibs_client_init(void) {
    if (g_inited) return;
    if (!g_my_tid) g_my_tid = g_next_tid.fetch_add(1, std::memory_order_relaxed);
    signal(SIGPIPE, SIG_IGN);
    spawn_and_connect();
    shlibs_prof_open(".cli");
    std::thread(server_watch_loop).detach();
    handshake();
    g_inited = true;
    g_init_running = false;
    std::thread(reader_thread).detach();
    std::thread(callback_thread).detach();
}

extern "C" const char* sdrpp_shlibs_check(const char* const* deps) {
    if (!g_inited) {
        // Asking before init: treat as missing so the module gate refuses.
        return "shlibs client not initialised";
    }
    std::string missing;
    if (deps) {
        for (int i = 0; deps[i]; i++) {
            bool loaded = false;
            for (int k = 0; k < LIB_COUNT; k++) {
                if (g_libs[k].name == deps[i]) {
                    loaded = g_libs[k].loaded;
                    break;
                }
            }
            if (!loaded) {
                if (!missing.empty()) missing += ", ";
                missing += deps[i];
            }
        }
    }
    if (missing.empty()) {
        g_last_missing = nullptr;
        return nullptr;
    }
    g_last_missing_storage = "missing: " + missing;
    g_last_missing = g_last_missing_storage.c_str();
    return g_last_missing;
}

namespace shlibs {

void drain_main_callbacks() {
    static thread_local bool draining = false;
    if (draining) return;
    draining = true;
    for (;;) {
        MainCb ev;
        {
            std::lock_guard<std::mutex> lk(g_maincb_mu);
            if (g_maincb.empty()) break;
            ev = std::move(g_maincb.front());
            g_maincb.pop_front();
        }
        CbEntry e;
        bool found = false;
        {
            std::lock_guard<std::mutex> lk(g_cb_mu);
            auto it = g_cbs.find(ev.cb_id);
            if (it != g_cbs.end()) { e = it->second; found = true; }
        }
        if (!found) continue;
        Buf dummy;
        BufRd rd(ev.payload.data(), ev.payload.size());
        cb_handle(ev.cb_id, e.kind, e.fn, e.ctx, rd, dummy);
    }
    draining = false;
}

} // namespace shlibs
