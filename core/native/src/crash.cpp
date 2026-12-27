#include "crash.h"
#include <atomic>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <ctime>
#include <link.h>
#include <ucontext.h>
#include "k706.h"

namespace k706 {

static char g_path[512];
static int g_code = 0;          // versionCode der laufenden App (v2.6.2: in jeder Markierung)
static std::atomic<bool> g_installed{false};
static const int SIGS[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS, SIGTRAP};
static const int NSIG_ = sizeof(SIGS) / sizeof(SIGS[0]);
static struct sigaction g_old[NSIG_];
static int (*g_sigaction)(int, const struct sigaction*, struct sigaction*) = nullptr;
// Ausfuehrbare Segmente von libk706 (bei der Installation ermittelt; im Handler nur gelesen)
static const int MAXSEG = 8;
static uintptr_t g_segLo[MAXSEG], g_segHi[MAXSEG];
static int g_segs = 0;

// Thread-Zuordnung ohne TLS (im Signalkontext nur Atomics + gettid): kleine feste Tabelle tid -> Bereich.
static const int SLOTS = 64;
static std::atomic<int> g_tid[SLOTS];
static std::atomic<int> g_dom[SLOTS];

static int curTid() { return (int)syscall(SYS_gettid); }

static int slotFor(int tid, bool create) {
    for (int i = 0; i < SLOTS; i++) if (g_tid[i].load(std::memory_order_relaxed) == tid) return i;
    if (!create) return -1;
    for (int i = 0; i < SLOTS; i++) {
        int z = 0;
        if (g_tid[i].compare_exchange_strong(z, tid)) return i;
    }
    return -1;
}

static int getDomain(int tid) { int s = slotFor(tid, false); return s < 0 ? DOM_NONE : g_dom[s].load(std::memory_order_relaxed); }
static void setDomain(int tid, int d) {
    int s = slotFor(tid, d != DOM_NONE);
    if (s < 0) return;
    g_dom[s].store(d, std::memory_order_relaxed);
    if (d == DOM_NONE) g_tid[s].store(0, std::memory_order_relaxed);
}

DomainScope::DomainScope(int d) { int t = curTid(); prev = getDomain(t); setDomain(t, d); }
DomainScope::~DomainScope() { setDomain(curTid(), prev); }

// async-signal-safe: nur write/open/close und Ziffern von Hand
static void put(char*& p, const char* s) { while (*s) *p++ = *s++; }
static void putNum(char*& p, long long v) {
    char tmp[24]; int n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 23);
    while (n) *p++ = tmp[--n];
}

void crashWriteMarker(int domain, int sig) {
    if (!g_path[0]) return;
    int fd = open(g_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char buf[128]; char* p = buf;
    const char* name = domain == DOM_RENDER ? "render" : domain == DOM_DATA ? "data" : domain == DOM_FFT ? "fft" : "other";
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    put(p, name); *p++ = ' '; putNum(p, sig); *p++ = ' '; putNum(p, (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    *p++ = ' '; putNum(p, g_code); *p++ = '\n';
    ssize_t w = write(fd, buf, (size_t)(p - buf)); (void)w;
    fsync(fd);
    close(fd);
}

static uintptr_t pcOf(void* ctx) {
    if (!ctx) return 0;
    const ucontext_t* uc = (const ucontext_t*)ctx;
#if defined(__aarch64__)
    return (uintptr_t)uc->uc_mcontext.pc;
#elif defined(__arm__)
    return (uintptr_t)uc->uc_mcontext.arm_pc;
#elif defined(__x86_64__)
    return (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__i386__)
    return (uintptr_t)uc->uc_mcontext.gregs[REG_EIP];
#else
    return 0;
#endif
}

static bool inOwnCode(uintptr_t pc) {
    for (int i = 0; i < g_segs; i++) if (pc >= g_segLo[i] && pc < g_segHi[i]) return true;
    return false;
}

static void handler(int sig, siginfo_t* info, void* ctx) {
    int d = getDomain(curTid());
    // Zugeordnete Threads: Bereich markieren. v2.6.1 (Astra): auch unzugeordnete Threads, wenn der Absturz in
    // libk706 selbst liegt (Bereich "other" -> Huelle sperrt alles). Fremdcode (ART, Treiber) bleibt unmarkiert,
    // ART behandelt seine eigenen Signale vorher ueber libsigchain.
    if (d != DOM_NONE) crashWriteMarker(d, sig);
    else if (inOwnCode(pcOf(ctx))) crashWriteMarker(DOM_NONE, sig);
    int i = 0; while (i < NSIG_ && SIGS[i] != sig) i++;
    if (i < NSIG_) {
        struct sigaction& o = g_old[i];
        if ((o.sa_flags & SA_SIGINFO) && o.sa_sigaction) { o.sa_sigaction(sig, info, ctx); return; }
        if (o.sa_handler != SIG_DFL && o.sa_handler != SIG_IGN && o.sa_handler) { o.sa_handler(sig); return; }
    }
    // Standardverhalten: Handler zuruecksetzen und Signal erneut ausloesen (Tombstone/Prozessende wie gewohnt)
    signal(sig, SIG_DFL);
    raise(sig);
}

void crashSetSigactionForTest(int (*fn)(int, const struct sigaction*, struct sigaction*)) { g_sigaction = fn; }

static int doSigaction(int sig, const struct sigaction* sa, struct sigaction* old) {
    return g_sigaction ? g_sigaction(sig, sa, old) : sigaction(sig, sa, old);
}

static int findSelf(struct dl_phdr_info* info, size_t, void* data) {
    uintptr_t self = (uintptr_t)data;
    int found = 0, n = 0;
    uintptr_t lo[MAXSEG], hi[MAXSEG];
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD || !(ph.p_flags & PF_X) || n >= MAXSEG) continue;
        lo[n] = info->dlpi_addr + ph.p_vaddr; hi[n] = lo[n] + ph.p_memsz;
        if (self >= lo[n] && self < hi[n]) found = 1;
        n++;
    }
    if (!found) return 0;
    for (int i = 0; i < n; i++) { g_segLo[i] = lo[i]; g_segHi[i] = hi[i]; }
    g_segs = n;
    return 1;
}

bool crashCodeRangeKnown() { return g_segs > 0; }

bool crashInstall(const char* markerPath, int versionCode) {
    g_code = versionCode;
    size_t n = strlen(markerPath);
    if (n >= sizeof(g_path)) n = sizeof(g_path) - 1;
    memcpy(g_path, markerPath, n); g_path[n] = 0;
    bool f = false;
    if (!g_installed.compare_exchange_strong(f, true)) return true;
    if (!g_segs) dl_iterate_phdr(findSelf, (void*)(uintptr_t)&handler);
    for (int i = 0; i < NSIG_; i++) {
        struct sigaction sa; memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = handler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        if (doSigaction(SIGS[i], &sa, &g_old[i]) != 0) {
            KLOGW("Absturzschutz: sigaction(%d) fehlgeschlagen – nativer Kern bleibt aus", SIGS[i]);
            for (int k = i - 1; k >= 0; k--) doSigaction(SIGS[k], &g_old[k], nullptr);   // zuruecknehmen
            g_installed.store(false);
            return false;
        }
    }
    return true;
}

void crashBindThread(int domain) {
    setDomain(curTid(), domain);
    // Ausweich-Stapel, damit auch ein Stapelueberlauf noch markiert werden kann (je Thread einmal)
    static const size_t SZ = 64 * 1024;
    void* mem = mmap(nullptr, SZ, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { KLOGW("Absturzschutz: kein Ausweich-Signalstapel (mmap)"); return; }
    stack_t st; st.ss_sp = mem; st.ss_size = SZ; st.ss_flags = 0;
    if (sigaltstack(&st, nullptr) != 0) { KLOGW("Absturzschutz: sigaltstack fehlgeschlagen"); munmap(mem, SZ); }
}

}  // namespace k706
