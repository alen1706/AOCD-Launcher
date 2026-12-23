// ------------------------------------------------------------------ Performance (v61)
// Measured in the background while a game runs, nothing injected into the game:
//  - FPS / frame times: Windows' own graphics events (ETW) - DXGI (DirectX 10/11/12), D3D9, and the graphics
//    kernel (Vulkan / OpenGL / anything else). The same source PresentMon and CapFrameX use. Reading them needs
//    admin rights or the Windows group "Performance Log Users" - ANTI OCD can add you to it once.
//  - GPU: usage per process and total, video memory per process (Windows' GPU counters), temperature, clock,
//    power and fan (the driver's performance data Task Manager shows; NVIDIA's driver as a fallback for temperature).
//  - CPU and memory of the game's processes, and of the whole PC.
// (included from main.cpp, after extras2.inc)

#include <evntrace.h>
#include <evntcons.h>
#include <lm.h>

#ifndef EVENT_FILTER_TYPE_EVENT_ID
#define EVENT_FILTER_TYPE_EVENT_ID (0x80000200)
#endif
#ifndef PROCESS_TRACE_MODE_RAW_TIMESTAMP
#define PROCESS_TRACE_MODE_RAW_TIMESTAMP 0x00000001
#endif
struct AocdEventIdFilter { BOOLEAN FilterIn; UCHAR Reserved; USHORT Count; USHORT Events[8]; };

namespace perf {
static const GUID kDxgi     = {0xCA11C036, 0x0102, 0x4A2D, {0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9}};
static const GUID kD3D9     = {0x783ACA0A, 0x790E, 0x4D7F, {0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9}};
static const GUID kDxgKrnl  = {0x802EC45A, 0x1E99, 0x4B83, {0x99, 0x20, 0x87, 0xC9, 0x82, 0x77, 0xBA, 0x9D}};
static const wchar_t* kSession = L"ANTI OCD Frame Timing";

// ---------------------------------------------------------------- frame events
// One frame source per process, so nothing is counted twice: DirectX's own event when the game has it, otherwise one of
// the graphics kernel's present events (Vulkan / OpenGL / anything else), in this order.
enum { SRC_DXGI = 0, SRC_D3D9 = 1, SRC_K215 = 2, SRC_K171 = 3, SRC_K184 = 4, SRC_N = 5 };
struct PidFrames { int64_t last[SRC_N] = {}; ULONGLONG seen[SRC_N] = {}; std::vector<float> ms; int src = -1; };
static std::atomic<uint64_t> evCount[SRC_N];           // events seen, for the diagnostics line
static std::atomic<int> restarts{0};
static std::mutex mx;
static std::map<DWORD, PidFrames> pids;            // the processes being watched (the games' processes)
static std::atomic<int> state{0};                  // 0 off, 1 running, 2 no permission, 3 failed, 5 ended by itself (restarts)
static std::atomic<bool> stopping{false};
static TRACEHANDLE sessionH = 0, traceH = INVALID_PROCESSTRACE_HANDLE;
static double qpcMs = 0;
static std::string lastError;
static std::atomic<uint64_t> evLost{0};            // events Windows couldn't deliver (buffers full) - diagnostics

static void WINAPI OnEvent(PEVENT_RECORD r) {
    const GUID& p = r->EventHeader.ProviderId;
    USHORT id = r->EventHeader.EventDescriptor.Id;
    int src;
    if (IsEqualGUID(p, kDxgi) && id == 42) src = SRC_DXGI;                  // Present_Start
    else if (IsEqualGUID(p, kD3D9) && id == 1) src = SRC_D3D9;              // Present_Start
    else if (IsEqualGUID(p, kDxgKrnl)) {
        if (id == 215) src = SRC_K215;                                       // PresentHistoryDetailed_Start (flip model, Vulkan...)
        else if (id == 171) src = SRC_K171;                                  // PresentHistory_Start
        else if (id == 184) src = SRC_K184;                                  // Present_Info (older present path)
        else return;
    }
    else return;
    DWORD pid = r->EventHeader.ProcessId;
    int64_t ts = r->EventHeader.TimeStamp.QuadPart;
    ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lk(mx);
    auto it = pids.find(pid);
    if (it == pids.end()) return;
    PidFrames& f = it->second;
    f.seen[src] = now;
    evCount[src]++;
    int best = src;
    for (int k = 0; k < SRC_N; k++) if (f.seen[k] && now - f.seen[k] < 1500) { best = k; break; }
    f.src = best;
    if (src == best && f.last[src] && ts > f.last[src]) {
        float ms = (float)((ts - f.last[src]) * qpcMs);
        if (ms > 0.05f && ms < 5000.0f && f.ms.size() < 100000) f.ms.push_back(ms);
    }
    f.last[src] = ts;
}
static bool HavePermission() {
    // elevated, or in "Performance Log Users"
    BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD n = sizeof(sid); BOOL member = FALSE;
    if (CreateWellKnownSid(WinBuiltinPerfLoggingUsersSid, nullptr, sid, &n)) CheckTokenMembership(nullptr, sid, &member);
    if (member) return true;
    n = sizeof(sid);
    if (CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &n) && CheckTokenMembership(nullptr, sid, &member) && member) return true;
    return false;
}
static std::vector<BYTE> Props() {
    size_t nameBytes = (wcslen(kSession) + 1) * sizeof(wchar_t);
    std::vector<BYTE> b(sizeof(EVENT_TRACE_PROPERTIES) + nameBytes * 2, 0);
    auto* p = (EVENT_TRACE_PROPERTIES*)b.data();
    p->Wnode.BufferSize = (ULONG)b.size();
    p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    p->Wnode.ClientContext = 1;                    // QueryPerformanceCounter timestamps
    p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    p->FlushTimer = 1;
    p->BufferSize = 256;                           // KB - games present hundreds of times a second: no dropped events
    p->MinimumBuffers = 32; p->MaximumBuffers = 128;
    p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    return b;
}
static void QueryLost() {
    auto b = Props(); auto* p = (EVENT_TRACE_PROPERTIES*)b.data();
    if (ControlTraceW(0, kSession, p, EVENT_TRACE_CONTROL_QUERY) == ERROR_SUCCESS) evLost = (uint64_t)p->EventsLost + p->RealTimeBuffersLost;
}
static void StopSession() {
    auto b = Props();
    ControlTraceW(0, kSession, (EVENT_TRACE_PROPERTIES*)b.data(), EVENT_TRACE_CONTROL_STOP);
}
static void Enable(TRACEHANDLE h, const GUID& g, ULONGLONG kw, std::initializer_list<USHORT> ids) {
    AocdEventIdFilter f{}; f.FilterIn = TRUE; f.Count = 0;
    for (USHORT i : ids) if (f.Count < 4) f.Events[f.Count++] = i;
    EVENT_FILTER_DESCRIPTOR d{}; d.Ptr = (ULONGLONG)(uintptr_t)&f; d.Size = (ULONG)(offsetof(AocdEventIdFilter, Events) + f.Count * sizeof(USHORT)); d.Type = EVENT_FILTER_TYPE_EVENT_ID;
    ENABLE_TRACE_PARAMETERS ep{}; ep.Version = ENABLE_TRACE_PARAMETERS_VERSION_2; ep.EnableFilterDesc = &d; ep.FilterDescCount = 1;
    ULONG r = EnableTraceEx2(h, &g, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, kw, 0, 0, &ep);
    if (r != ERROR_SUCCESS) EnableTraceEx2(h, &g, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, kw, 0, 0, nullptr);   // older Windows: no filter
}
static void TraceThread() {
    LARGE_INTEGER fq; QueryPerformanceFrequency(&fq); qpcMs = 1000.0 / (double)fq.QuadPart;
    auto b = Props();
    ULONG r = StartTraceW(&sessionH, kSession, (EVENT_TRACE_PROPERTIES*)b.data());
    if (r == ERROR_ALREADY_EXISTS) { StopSession(); b = Props(); r = StartTraceW(&sessionH, kSession, (EVENT_TRACE_PROPERTIES*)b.data()); }
    if (r != ERROR_SUCCESS) { state = r == ERROR_ACCESS_DENIED ? 2 : 3; lastError = Fmt("StartTrace error %lu", r); return; }
    Enable(sessionH, kDxgi, ~0ull, {42});
    Enable(sessionH, kD3D9, ~0ull, {1});
    Enable(sessionH, kDxgKrnl, 0x1ull | 0x8000000000000000ull, {215, 171, 184});
    EVENT_TRACE_LOGFILEW lf{};
    lf.LoggerName = (LPWSTR)kSession;
    lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    lf.EventRecordCallback = OnEvent;
    traceH = OpenTraceW(&lf);
    if (traceH == INVALID_PROCESSTRACE_HANDLE) { state = 3; lastError = "OpenTrace failed"; StopSession(); return; }
    state = 1;
    ProcessTrace(&traceH, 1, nullptr, nullptr);     // runs until the session is stopped
    CloseTrace(traceH); traceH = INVALID_PROCESSTRACE_HANDLE;
    if (!stopping) { StopSession(); state = 5; lastError = "the frame-event session ended"; }   // TickPerf starts it again
}
static std::thread* tracer = nullptr;      // never destroyed at exit (a joinable std::thread would end the program)
static void StartTracing() {
    if (state == 1 || tracer) return;
    evLost = 0;
    if (!HavePermission()) { state = 2; return; }
    stopping = false;
    tracer = new std::thread(TraceThread);
}
static void StopTracing() {
    if (!tracer) return;
    stopping = true;
    StopSession();
    if (tracer->joinable()) tracer->join();
    delete tracer; tracer = nullptr;
    if (state != 2) state = 0;
}

// ---------------------------------------------------------------- GPU: driver performance data (what Task Manager shows)
typedef UINT D3DKMT_HANDLE_;
struct KmtOpenFromLuid { LUID AdapterLuid; D3DKMT_HANDLE_ hAdapter; };
struct KmtQueryInfo { D3DKMT_HANDLE_ hAdapter; UINT Type; void* pPrivateDriverData; UINT PrivateDriverDataSize; };
struct KmtAdapterPerf { UINT32 PhysicalAdapterIndex; ULONGLONG MemoryFrequency, MaxMemoryFrequency, MaxMemoryFrequencyOC, MemoryBandwidth, PCIEBandwidth; ULONG FanRPM, Power, Temperature; UCHAR PowerStateOverride; };
struct KmtNodePerf { UINT32 NodeOrdinal, PhysicalAdapterIndex; ULONGLONG Frequency, MaxFrequency, MaxFrequencyOC; ULONG Voltage, VoltageMax, VoltageMaxOC; ULONGLONG MaxTransitionLatency; };
typedef LONG (APIENTRY* KmtOpenFn)(KmtOpenFromLuid*);
typedef LONG (APIENTRY* KmtQueryFn)(const KmtQueryInfo*);
static KmtQueryFn kmtQuery = nullptr;
static D3DKMT_HANDLE_ kmtAdapter = 0;
static std::string gpuName;
static std::wstring gpuLuidTag;            // "luid_0x00000000_0x0000C3A8" - the GPU games run on, as Windows' counters name it
static double gpuMemMB = 0;                // its own video memory
static void OpenGpu() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    // the GPU with the most video memory = the one games run on
    IDXGIFactory1* f = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) return;
    LUID best{}; SIZE_T bestMem = 0; IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && d.DedicatedVideoMemory > bestMem) { bestMem = d.DedicatedVideoMemory; best = d.AdapterLuid; gpuName = W2U(d.Description); }
        if (bestMem && best.LowPart == d.AdapterLuid.LowPart && best.HighPart == d.AdapterLuid.HighPart) gpuMemMB = bestMem / 1048576.0;
        a->Release();
    }
    f->Release();
    if (!bestMem) return;
    wchar_t tag[64]; swprintf(tag, 64, L"luid_0x%08X_0x%08X", (unsigned)best.HighPart, (unsigned)best.LowPart); gpuLuidTag = tag;
    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    auto open = (KmtOpenFn)(void*)GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid");
    kmtQuery = (KmtQueryFn)(void*)GetProcAddress(gdi, "D3DKMTQueryAdapterInfo");
    if (!open || !kmtQuery) { kmtQuery = nullptr; return; }
    KmtOpenFromLuid o{}; o.AdapterLuid = best;
    if (open(&o) == 0) kmtAdapter = o.hAdapter; else kmtQuery = nullptr;
}
// NVIDIA's driver: temperature when Windows doesn't report it
typedef void* (__cdecl* NvQI)(unsigned int);
typedef int (__cdecl* NvInit)();
typedef int (__cdecl* NvEnum)(void** handles, unsigned int* count);
typedef int (__cdecl* NvTherm)(void* gpu, int sensor, void* settings);
struct NvThermal { unsigned int version, count; struct { int controller, defMin, defMax, current, target; } s[3]; };
static float NvTemp() {
    static bool tried = false; static NvTherm therm = nullptr; static void* gpu = nullptr;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryW(L"nvapi64.dll");
        if (!m) return -1;
        auto qi = (NvQI)(void*)GetProcAddress(m, "nvapi_QueryInterface");
        if (!qi) return -1;
        auto init = (NvInit)qi(0x0150E828); auto en = (NvEnum)qi(0xE5AC921F); therm = (NvTherm)qi(0xE3640A56);
        void* h[64] = {}; unsigned int n = 0;
        if (!init || !en || !therm || init() != 0 || en(h, &n) != 0 || !n) { therm = nullptr; return -1; }
        gpu = h[0];
    }
    if (!therm) return -1;
    NvThermal t{}; t.version = sizeof(NvThermal) | (2 << 16);
    if (therm(gpu, 15, &t) != 0 || !t.count) return -1;
    return (float)t.s[0].current;
}
struct GpuNow { float temp = -1, clockMHz = -1, power = -1, fan = -1, memClockMHz = -1; };
static GpuNow ReadGpu() {
    GpuNow g;
    OpenGpu();
    if (kmtQuery && kmtAdapter) {
        KmtAdapterPerf ap{}; KmtQueryInfo q{kmtAdapter, 62, &ap, (UINT)sizeof(ap)};          // KMTQAITYPE_ADAPTERPERFDATA
        if (kmtQuery(&q) == 0) {
            if (ap.Temperature) g.temp = ap.Temperature / 10.0f;
            if (ap.Power) g.power = ap.Power / 10.0f;
            if (ap.FanRPM) g.fan = (float)ap.FanRPM;
            if (ap.MemoryFrequency) g.memClockMHz = ap.MemoryFrequency / 1e6f;
        }
        KmtNodePerf np{}; KmtQueryInfo q2{kmtAdapter, 61, &np, (UINT)sizeof(np)};             // KMTQAITYPE_NODEPERFDATA, node 0 (3D)
        if (kmtQuery(&q2) == 0 && np.Frequency) g.clockMHz = np.Frequency / 1e6f;
    }
    if (g.temp < 0) g.temp = NvTemp();
    return g;
}

// ---------------------------------------------------------------- GPU usage / video memory per process (Windows' counters)
typedef LONG (WINAPI* PdhOpenQ)(LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG (WINAPI* PdhAddC)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG (WINAPI* PdhCollect)(HANDLE);
typedef LONG (WINAPI* PdhGetArr)(HANDLE, DWORD, DWORD*, DWORD*, void*);
typedef LONG (WINAPI* PdhGetVal)(HANDLE, DWORD, DWORD*, void*);
struct PdhItem { LPWSTR name; struct { DWORD status; DWORD pad; double val; } v; };
struct PdhVal { DWORD status; DWORD pad; double val; };
struct CounterJob { std::string id; std::vector<DWORD> pids; };
struct CounterOut { float gpu = -1, vramMB = -1; };
static std::mutex cmx;
static std::vector<CounterJob> cjobs;
static std::map<std::string, CounterOut> cout_;
static float gpuTotal = -1, cpuTotal = -1;
typedef LONG (WINAPI* PdhRemoveC)(HANDLE);
// Every second: GPU usage and video memory of the games' own processes. Counters are added per process
// ("GPU Engine(pid_1234_*)") instead of reading every process on the PC each second; the PC-wide GPU usage is read
// every 3 seconds. Only the GPU games run on counts (not the processor's built-in graphics).
static void CounterThread() {
    HMODULE pdh = LoadLibraryW(L"pdh.dll");
    if (!pdh) return;
    auto openQ = (PdhOpenQ)(void*)GetProcAddress(pdh, "PdhOpenQueryW");
    auto addC = (PdhAddC)(void*)GetProcAddress(pdh, "PdhAddEnglishCounterW");
    auto removeC = (PdhRemoveC)(void*)GetProcAddress(pdh, "PdhRemoveCounter");
    auto collect = (PdhCollect)(void*)GetProcAddress(pdh, "PdhCollectQueryData");
    auto getArr = (PdhGetArr)(void*)GetProcAddress(pdh, "PdhGetFormattedCounterArrayW");
    auto getVal = (PdhGetVal)(void*)GetProcAddress(pdh, "PdhGetFormattedCounterValue");
    if (!openQ || !addC || !removeC || !collect || !getArr || !getVal) return;
    OpenGpu();
    HANDLE qAll = nullptr, qGame = nullptr, cEngAll = nullptr, cCpu = nullptr;
    if (openQ(nullptr, 0, &qAll) != 0 || openQ(nullptr, 0, &qGame) != 0) return;
    addC(qAll, L"\\GPU Engine(*)\\Utilization Percentage", 0, &cEngAll);
    if (addC(qGame, L"\\Processor Information(_Total)\\% Processor Utility", 0, &cCpu) != 0) addC(qGame, L"\\Processor(_Total)\\% Processor Time", 0, &cCpu);
    collect(qAll); collect(qGame);
    auto readArr = [&](HANDLE c, std::vector<BYTE>& buf, DWORD& count) -> PdhItem* {
        DWORD bytes = 0; count = 0;
        if (!c || (ULONG)getArr(c, 0x00000200, &bytes, &count, nullptr) != 0x800007D2 || !bytes) return nullptr;
        buf.resize(bytes);
        if (getArr(c, 0x00000200, &bytes, &count, buf.data()) != 0) return nullptr;
        return (PdhItem*)buf.data();
    };
    auto onGpu = [](const std::wstring& nm) { return gpuLuidTag.empty() || nm.find(gpuLuidTag) != std::wstring::npos; };
    struct PidC { HANDLE eng = nullptr, mem = nullptr; };
    std::map<DWORD, PidC> pc;
    bool perPid = true; int emptyTicks = 0;
    HANDLE cEngStar = nullptr, cMemStar = nullptr;           // fallback: every process (if per-process names don't work)
    float total = -1;
    for (unsigned tick = 0;; tick++) {
        Sleep(1000);
        std::vector<CounterJob> jobs; { std::lock_guard<std::mutex> lk(cmx); jobs = cjobs; }
        std::set<DWORD> want; for (auto& j : jobs) for (DWORD p : j.pids) want.insert(p);
        for (auto it = pc.begin(); it != pc.end();) {
            if (want.count(it->first)) { ++it; continue; }
            if (it->second.eng) removeC(it->second.eng); if (it->second.mem) removeC(it->second.mem);
            it = pc.erase(it);
        }
        if (jobs.empty()) continue;
        if (perPid) for (DWORD p : want) if (!pc.count(p)) {
            PidC c;
            std::wstring e = L"\\GPU Engine(pid_" + std::to_wstring(p) + L"_*)\\Utilization Percentage";
            std::wstring m = L"\\GPU Process Memory(pid_" + std::to_wstring(p) + L"_*)\\Dedicated Usage";
            if (addC(qGame, e.c_str(), 0, &c.eng) != 0 || addC(qGame, m.c_str(), 0, &c.mem) != 0) { perPid = false; if (c.eng) removeC(c.eng); break; }
            pc[p] = c;
        }
        if (!perPid && !cEngStar) {
            for (auto& [pid, c] : pc) { if (c.eng) removeC(c.eng); if (c.mem) removeC(c.mem); }
            pc.clear();
            addC(qGame, L"\\GPU Engine(*)\\Utilization Percentage", 0, &cEngStar);
            addC(qGame, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &cMemStar);
            collect(qGame); continue;
        }
        if (collect(qGame) != 0) continue;
        if (tick % 3 == 0 && collect(qAll) == 0) {           // the whole PC's GPU use: the busiest engine type (like Task Manager)
            std::vector<BYTE> b; DWORD n = 0; PdhItem* eng = readArr(cEngAll, b, n);
            std::map<std::wstring, double> byType;
            for (DWORD i = 0; eng && i < n; i++) {
                std::wstring nm = eng[i].name ? eng[i].name : L"";
                size_t k = nm.find(L"engtype_"); if (k == std::wstring::npos || !onGpu(nm)) continue;
                byType[nm.substr(k)] += eng[i].v.val;
            }
            double t = 0; for (auto& [k, v] : byType) t = std::max(t, v);
            total = eng ? (float)std::min(100.0, t) : -1.0f;
        }
        // gather this second's instances (per process, or all of them)
        std::vector<std::pair<std::wstring, double>> engI, memI;
        std::vector<BYTE> b1, b2;
        auto take = [&](HANDLE c, std::vector<std::pair<std::wstring, double>>& to, std::vector<BYTE>& buf) {
            DWORD n = 0; PdhItem* it = readArr(c, buf, n);
            for (DWORD i = 0; it && i < n; i++) if (it[i].name && onGpu(it[i].name)) to.push_back({it[i].name, it[i].v.val});
        };
        if (perPid) for (auto& [pid, c] : pc) { take(c.eng, engI, b1); take(c.mem, memI, b2); }
        else { take(cEngStar, engI, b1); take(cMemStar, memI, b2); }
        // a game running but no memory instance at all for a few seconds: per-process names didn't work here
        if (perPid) { emptyTicks = memI.empty() ? emptyTicks + 1 : 0; if (emptyTicks >= 6) { perPid = false; emptyTicks = 0; } }
        std::map<std::string, CounterOut> out;
        for (auto& j : jobs) {
            CounterOut o;
            std::map<std::wstring, double> mine; double vr = 0; bool anyMem = false, anyEng = false;
            for (auto& [nm, v] : engI) for (DWORD pid : j.pids) if (nm.find(L"pid_" + std::to_wstring(pid) + L"_") == 0) {
                size_t k = nm.find(L"engtype_"); if (k != std::wstring::npos) { mine[nm.substr(k)] += v; anyEng = true; }
                break;
            }
            for (auto& [nm, v] : memI) for (DWORD pid : j.pids) if (nm.find(L"pid_" + std::to_wstring(pid) + L"_") == 0) { vr += v; anyMem = true; break; }
            if (anyEng) { double m = 0; for (auto& [k, v] : mine) m = std::max(m, v); o.gpu = (float)std::min(100.0, m); }
            if (anyMem) o.vramMB = (float)(vr / 1048576.0);
            out[j.id] = o;
        }
        PdhVal cv{}; float cpu = -1;
        if (cCpu && getVal(cCpu, 0x00000200, nullptr, &cv) == 0) cpu = (float)std::min(100.0, cv.val);
        std::lock_guard<std::mutex> lk(cmx);
        cout_ = out; gpuTotal = total; cpuTotal = cpu;
    }
}

// ---------------------------------------------------------------- per game: live numbers + the session's totals
struct Live {
    std::vector<DWORD> pids;
    int src = -1;
    std::deque<float> recent;                 // last ~20 s of frame times (ms) - the graph and 1% low "now"
    std::deque<std::pair<ULONGLONG, int>> secFrames;   // frames per second, for the FPS number
    float fps = 0, ftAvg = 0, low1 = 0;
    float gpu = -1, gpuTotal = -1, vram = -1, cpu = -1, cpuTotal = -1, ram = -1, sysRam = -1;
    GpuNow gpuHw;
    // session totals
    uint64_t frames = 0; double msSum = 0; float msMax = 0; int stutters = 0;
    std::vector<uint32_t> hist = std::vector<uint32_t>(3001, 0);   // 0.1 ms bins up to 300 ms
    double gpuSum = 0, tempSum = 0, clkSum = 0, pwrSum = 0, cpuSum = 0, cpuTotSum = 0; int gpuN = 0, tempN = 0, clkN = 0, pwrN = 0, cpuN = 0, cpuTotN = 0;
    float tempMax = -1, ramPeak = -1, vramPeak = -1; double vramSum = 0; int vramN = 0;
    bool inFront = true; DWORD framePid = 0; ULONGLONG bgMs = 0, lastTick = 0; int pauses = 0;
    std::vector<int> line;                     // average FPS per 10 s (-1: no frames in those 10 s)
    ULONGLONG lastFrameAt = 0;
    double lineMs = 0; int lineFrames = 0; ULONGLONG lineStart = 0;
    ULONGLONG lastCpuWall = 0; uint64_t lastCpu = 0;
    ULONGLONG started = 0;
};
static std::map<std::string, Live> live;     // by game id (main thread)
static ULONGLONG noGameSince = 0;
static float Percentile(const std::vector<uint32_t>& h, uint64_t total, double worstFrac) {
    // frame time at which the worst `worstFrac` of frames start -> as FPS
    if (!total) return 0;
    uint64_t want = (uint64_t)std::max(1.0, total * worstFrac), acc = 0;
    for (int i = (int)h.size() - 1; i >= 0; i--) { acc += h[i]; if (acc >= want) return i ? 10000.0f / i : 0; }
    return 0;
}
static const char* SrcName(int s) { return s == SRC_DXGI ? "DirectX 10/11/12" : s == SRC_D3D9 ? "DirectX 9" : s >= SRC_K215 ? "Vulkan / OpenGL / other" : ""; }
}   // namespace perf

static void TickFpsOverlay(); static void FpsOverlayHide();
static void TickPerf() {
    TickFpsOverlay();
    using namespace perf;
    if (!S.perfTrack) { if (tracer) StopTracing(); live.clear(); return; }
    static bool countersStarted = false;
    static ULONGLONG nextSlow = 0;
    ULONGLONG now = GetTickCount64();
    bool any = false;
    for (auto& g : G) if (g.running && !g.missingSince) any = true;
    // frame tracing only while a game runs (and for a little while after)
    if (any) {
        noGameSince = 0;
        static ULONGLONG retryAt = 0;
        if ((state == 5 || state == 3) && now >= retryAt) { StopTracing(); state = 0; restarts++; retryAt = now + 10000; }   // ended or failed: try again
        static ULONGLONG permAt = 0;
        if (state == 2 && now >= permAt) { permAt = now + 30000; if (HavePermission()) { StopTracing(); state = 0; } }  // allowed since?
        static ULONGLONG lostAt = 0;
        if (state == 1 && now >= lostAt) { lostAt = now + 10000; QueryLost(); }
        if (S.fpsTrack && state != 2 && state != 3 && state != 5) StartTracing();
    }
    else { if (!noGameSince) noGameSince = now; if (now - noGameSince > 15000 && tracer) StopTracing(); }
    if (!S.fpsTrack && tracer) StopTracing();
    if (!any) return;
    if (!countersStarted) { countersStarted = true; std::thread(CounterThread).detach(); }
    bool slow = now >= nextSlow;                 // once a second: process lists, counters, GPU, CPU
    if (slow) nextSlow = now + 1000;
    std::vector<CounterJob> jobs;
    SYSTEM_INFO si; GetSystemInfo(&si);
    for (auto& g : G) {
        if (!g.running || g.missingSince || g.id == g_pausedGameId) continue;
        Live& L = live[g.id];
        if (!L.started) { L.started = now; L.lineStart = now; }
        if (slow) {
            L.pids = GamePids(g);
            std::lock_guard<std::mutex> lk(mx);
            for (DWORD p : L.pids) pids[p];          // watch them (keeps existing)
        }
        // frames since last time - from ONE process: the game's window in front (a launcher or helper drawing in
        // the background, or the game itself while alt-tabbed at 10 FPS, would wreck the lows)
        std::vector<float> got;
        {
            DWORD fg = 0; HWND fw = GetForegroundWindow(); if (fw) GetWindowThreadProcessId(fw, &fg);
            L.inFront = std::find(L.pids.begin(), L.pids.end(), fg) != L.pids.end();
            std::lock_guard<std::mutex> lk(mx);
            DWORD use = 0; size_t most = 0;
            for (DWORD p : L.pids) {                                  // the busiest presenter of the game's processes
                auto it = pids.find(p); if (it == pids.end()) continue;
                if (it->second.ms.size() > most) { most = it->second.ms.size(); use = p; }
            }
            if (L.inFront) { auto it = pids.find(fg); if (it != pids.end() && !it->second.ms.empty()) use = fg; }
            if (S.perfFgOnly && !L.inFront) use = 0;                  // in the background: not counted
            for (DWORD p : L.pids) {
                auto it = pids.find(p); if (it == pids.end()) continue;
                if (p == use) { got.swap(it->second.ms); L.framePid = p; if (it->second.src >= 0 && now - it->second.seen[it->second.src] < 3000) L.src = it->second.src; }
                it->second.ms.clear();
            }
        }
        if (L.lastTick && !L.inFront) L.bgMs += now - L.lastTick;
        L.lastTick = now;
        if (!got.empty()) L.lastFrameAt = now;
        float median = 0;
        if (L.recent.size() >= 30) {                                 // stutter = much slower than the frames just before it
            std::vector<float> v(L.recent.end() - std::min<size_t>(L.recent.size(), 120), L.recent.end());
            std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); median = v[v.size() / 2];
        }
        for (float ms : got) {
            if (ms > 1000.0f) { L.pauses++; continue; }               // loading / paused / minimized - not a frame
            L.recent.push_back(ms); L.frames++; L.msSum += ms; L.msMax = std::max(L.msMax, ms);
            L.hist[std::min(3000, (int)(ms * 10))]++;
            if (median > 0 && ms > 25.0f && ms > 2.5f * median) L.stutters++;
            L.lineMs += ms; L.lineFrames++;
        }
        double recentMs = 0; for (float m : L.recent) recentMs += m;
        while (!L.recent.empty() && recentMs > 20000) { recentMs -= L.recent.front(); L.recent.pop_front(); }
        L.secFrames.push_back({now, (int)got.size()});
        while (!L.secFrames.empty() && now - L.secFrames.front().first > 1000) L.secFrames.pop_front();
        int inSec = 0; for (auto& x : L.secFrames) inSec += x.second;
        // FPS from the frame times of the last second (smooth), 1% low over the last 20 s
        {
            double ms = 0; int n = 0;
            for (auto it = L.recent.rbegin(); it != L.recent.rend() && ms < 1000; ++it) { ms += *it; n++; }
            L.fps = ms > 0 ? (float)(n * 1000.0 / ms) : 0; L.ftAvg = n ? (float)(ms / n) : 0;
            std::vector<float> v(L.recent.begin(), L.recent.end());
            if (v.size() >= 20) { size_t k = v.size() / 100; std::nth_element(v.begin(), v.begin() + k, v.end(), std::greater<float>()); L.low1 = v[k] > 0 ? 1000.0f / v[k] : 0; }
        }
        (void)inSec;
        if (now - L.lineStart >= 10000) {
            L.line.push_back(L.lineFrames >= 5 && L.lineMs > 0 ? (int)std::lround(L.lineFrames * 1000.0 / L.lineMs) : -1);
            L.lineMs = 0; L.lineFrames = 0; L.lineStart = now;
        }
        if (slow) {
            jobs.push_back({g.id, L.pids});
            uint64_t cpu = 0; double ram = 0;
            for (DWORD pid : L.pids) {
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (!h) continue;
                FILETIME c1, e1, k1, u1;
                if (GetProcessTimes(h, &c1, &e1, &k1, &u1)) cpu += ((uint64_t)k1.dwHighDateTime << 32 | k1.dwLowDateTime) + ((uint64_t)u1.dwHighDateTime << 32 | u1.dwLowDateTime);
                PROCESS_MEMORY_COUNTERS pm{}; pm.cb = sizeof(pm);
                if (GetProcessMemoryInfo(h, &pm, sizeof(pm))) ram += pm.WorkingSetSize / 1048576.0;
                CloseHandle(h);
            }
            if (L.lastCpuWall && cpu >= L.lastCpu && now > L.lastCpuWall) {
                L.cpu = (float)std::min(100.0, (cpu - L.lastCpu) / 10000.0 / (double)(now - L.lastCpuWall) / std::max<DWORD>(1, si.dwNumberOfProcessors) * 100.0);
                L.cpuSum += L.cpu; L.cpuN++;
            }
            L.lastCpuWall = now; L.lastCpu = cpu;
            L.ram = (float)ram; L.ramPeak = std::max(L.ramPeak, L.ram);
            MEMORYSTATUSEX ms{sizeof(ms)}; if (GlobalMemoryStatusEx(&ms)) L.sysRam = (float)ms.dwMemoryLoad;
            {
                std::lock_guard<std::mutex> lk(cmx);
                auto it = cout_.find(g.id);
                if (it != cout_.end()) {
                    L.gpu = it->second.gpu; L.vram = it->second.vramMB;
                    if (L.gpu >= 0) { L.gpuSum += L.gpu; L.gpuN++; }
                    if (L.vram >= 0) { L.vramPeak = std::max(L.vramPeak, L.vram); L.vramSum += L.vram; L.vramN++; }
                }
                L.gpuTotal = gpuTotal; L.cpuTotal = cpuTotal;
                if (cpuTotal >= 0) { L.cpuTotSum += cpuTotal; L.cpuTotN++; }
            }
            L.gpuHw = ReadGpu();
            if (L.gpuHw.temp > 0) { L.tempSum += L.gpuHw.temp; L.tempN++; L.tempMax = std::max(L.tempMax, L.gpuHw.temp); }
            if (L.gpuHw.clockMHz > 0) { L.clkSum += L.gpuHw.clockMHz; L.clkN++; }
            if (L.gpuHw.power >= 0) { L.pwrSum += L.gpuHw.power; L.pwrN++; }
        }
    }
    if (slow) {
        std::lock_guard<std::mutex> lk(cmx);
        cjobs = jobs;
        // stop watching processes that are gone
        std::set<DWORD> keep; for (auto& [id, L] : live) for (DWORD p : L.pids) keep.insert(p);
        std::lock_guard<std::mutex> lk2(mx);
        for (auto it = pids.begin(); it != pids.end();) it = keep.count(it->first) ? std::next(it) : pids.erase(it);
    }
}
// The session ended: its numbers go onto it
static void PerfSessionEnded(Game& g) {
    using namespace perf;
    auto it = live.find(g.id);
    if (it == live.end()) return;
    Live L = std::move(it->second); live.erase(it);
    if (g.sessions.empty() || g.sessions.back().start != g.sessionStart) return;
    Session& s = g.sessions.back();
    if (L.cpuN) s.cpu = (float)(L.cpuSum / L.cpuN);
    if (L.gpuN) s.gpu = (float)(L.gpuSum / L.gpuN);
    if (L.ramPeak >= 0) s.ramMB = L.ramPeak;
    json p = json::object();
    auto r1 = [](double v) { return std::round(v * 10) / 10; };
    if (L.frames > 30) {
        p["fps"] = r1(L.frames * 1000.0 / L.msSum);
        p["low1"] = r1(Percentile(L.hist, L.frames, 0.01));
        p["low01"] = r1(Percentile(L.hist, L.frames, 0.001));
        p["ft"] = std::round(L.msSum / L.frames * 100) / 100;
        p["ftMax"] = r1(L.msMax);
        p["stutters"] = L.stutters;
        p["src"] = SrcName(L.src);
        p["fpsSecs"] = std::lround(L.msSum / 1000.0);         // how much of the session had frames
        if (L.lineFrames > 10 && L.lineMs > 0) L.line.push_back((int)std::lround(L.lineFrames * 1000.0 / L.lineMs));
        p["line"] = L.line;
    }
    if (L.gpuN) p["gpu"] = r1(L.gpuSum / L.gpuN);
    if (L.tempN) { p["gpuTemp"] = r1(L.tempSum / L.tempN); p["gpuTempMax"] = r1(L.tempMax); }
    if (L.clkN) p["gpuClock"] = std::lround(L.clkSum / L.clkN);
    if (L.pwrN) p["gpuPower"] = r1(L.pwrSum / L.pwrN);
    if (L.vramN) { p["vram"] = std::lround(L.vramSum / L.vramN); p["vramPeak"] = std::lround(L.vramPeak); p["vramOf"] = std::lround(perf::gpuMemMB); }
    if (L.bgMs > 60000) p["bgSecs"] = (int64_t)(L.bgMs / 1000);
    if (L.cpuN) p["cpu"] = r1(L.cpuSum / L.cpuN);
    if (L.cpuTotN) p["cpuTotal"] = r1(L.cpuTotSum / L.cpuTotN);
    if (L.ramPeak >= 0) p["ram"] = std::lround(L.ramPeak);
    if (!perf::gpuName.empty()) p["gpuName"] = perf::gpuName;
    if (p.size()) s.perf = p;
}
static void PerfShutdown() { FpsOverlayHide(); perf::StopTracing(); }

// ---------------------------------------------------------------- "Allow FPS measuring": adds you to "Performance Log Users" (asks for admin once)
// ANTI OCD.exe --perf-allow DOMAIN\user   (run elevated)
static int PerfAllowMain(const std::wstring& account) {
    BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD n = sizeof(sid);
    if (!CreateWellKnownSid(WinBuiltinPerfLoggingUsersSid, nullptr, sid, &n)) return 2;
    wchar_t name[256], dom[256]; DWORD nl = 256, dl = 256; SID_NAME_USE use;
    if (!LookupAccountSidW(nullptr, sid, name, &nl, dom, &dl, &use)) return 3;     // the group's name in this Windows language
    LOCALGROUP_MEMBERS_INFO_3 m{}; m.lgrmi3_domainandname = (LPWSTR)account.c_str();
    NET_API_STATUS r = NetLocalGroupAddMembers(nullptr, name, 3, (LPBYTE)&m, 1);
    return (r == NERR_Success || r == ERROR_MEMBER_IN_ALIAS) ? 0 : 4;
}
static std::atomic<int> g_perfAllowState{0};    // 0 -, 1 asked, 2 done (sign out & in), 3 failed / declined
static void AskPerfPermission() {
    wchar_t user[256], dom[256]; DWORD ul = 256, dl = 256;
    HANDLE tok = nullptr; std::wstring account;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        BYTE buf[512]; DWORD got = 0;
        if (GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &got)) {
            SID_NAME_USE use;
            if (LookupAccountSidW(nullptr, ((TOKEN_USER*)buf)->User.Sid, user, &ul, dom, &dl, &use)) account = std::wstring(dom) + L"\\" + user;
        }
        CloseHandle(tok);
    }
    if (account.empty()) { g_perfAllowState = 3; return; }
    g_perfAllowState = 1;
    std::wstring exe = ExePathW(), args = L"--perf-allow \"" + account + L"\"";
    std::thread([exe, args]() {
        SHELLEXECUTEINFOW se{sizeof(se)}; se.fMask = SEE_MASK_NOCLOSEPROCESS; se.lpVerb = L"runas"; se.lpFile = exe.c_str(); se.lpParameters = args.c_str(); se.nShow = SW_HIDE;
        if (!ShellExecuteExW(&se) || !se.hProcess) { g_perfAllowState = 3; return; }
        WaitForSingleObject(se.hProcess, 60000);
        DWORD code = 1; GetExitCodeProcess(se.hProcess, &code); CloseHandle(se.hProcess);
        g_perfAllowState = code == 0 ? 2 : 3;
    }).detach();
}

// ---------------------------------------------------------------- the Performance tab
static void PerfStatusLine() {
    using namespace perf;
    ImGui::PushFont(F_Small);
    if (!S.perfTrack) { ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Measuring is off (Settings > Behavior)."); ImGui::PopFont(); return; }
    if (!S.fpsTrack) { ImGui::TextDisabled("FPS and frame times are off (Settings > Behavior) - GPU, CPU and memory are still measured."); ImGui::PopFont(); return; }
    int st = state;
    if (g_perfAllowState == 2) ImGui::TextColored(V4(S.accent), "Done - sign out of Windows and back in once (or restart the PC), then FPS is measured.");
    else if (st == 2 || (!HavePermission() && st != 1)) {
        ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "FPS and frame times need a one-time Windows permission.");
        ImGui::PopFont();
        if (AccentButton(g_perfAllowState == 1 ? "Waiting for Windows..." : "Allow FPS measuring")) AskPerfPermission();
        HelpTip("Adds your Windows account to the built-in group \"Performance Log Users\", which may read Windows' frame "
                "events (what PresentMon and CapFrameX use). Windows asks for admin rights once; then sign out and in.\n"
                "Or start ANTI OCD as administrator.");
        if (g_perfAllowState == 3) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Didn't work (declined?)"); }
        return;
    }
    else if (st == 3) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Couldn't start frame timing (%s).", lastError.c_str());
    else ImGui::TextDisabled("Measured in the background while you play - nothing is added to the game.");
    ImGui::PopFont();
}
static void StatTile(const char* label, const std::string& value, const char* sub, float w, ImU32 col = 0) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos(); float h = Sc(64);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(V4(S.panel)), Ink() ? 0.0f : Sc(6));
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(10), p.y + Sc(7)), U32(V4(S.dim)), label);
    dl->AddText(F_Title, F_Title->FontSize * 0.8f, ImVec2(p.x + Sc(10), p.y + Sc(22)), col ? col : U32(V4(S.text)), value.c_str());
    if (sub && *sub) { ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, sub); dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + w - ts.x - Sc(8), p.y + h - ts.y - Sc(6)), U32(V4(S.dim)), sub); }
    ImGui::Dummy(ImVec2(w, h));
}
static std::string Num(float v, const char* fmt) { return v < 0 ? std::string("-") : Fmt(fmt, v); }
// FPS line chart (one value per 10 s; <= 0 = no frames then, drawn as a gap), or frame times in ms when `frameTimes`
static float NiceStep(float range, int ticks) {
    float raw = range / ticks, mag = powf(10, floorf(log10f(std::max(raw, 0.001f))));
    float n = raw / mag;
    return (n <= 1 ? 1 : n <= 2 ? 2 : n <= 2.5f ? 2.5f : n <= 5 ? 5 : 10) * mag;
}
static void PerfChart(const char* id, const std::vector<float>& v, float height, bool frameTimes) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + height), U32(V4(S.panel)), Ink() ? 0.0f : Sc(6));
    ImGui::InvisibleButton(id, ImVec2(w, height));
    bool anyVal = false; for (float x : v) if (x > 0) { anyVal = true; break; }
    if (v.size() < 2 || !anyVal) { dl->AddText(ImVec2(p.x + Sc(10), p.y + Sc(8)), U32(V4(S.dim)), "waiting for frames..."); return; }
    float mx = 0, sum = 0; int n = 0;
    for (float x : v) if (x > 0) { mx = std::max(mx, x); sum += x; n++; }
    float avg = n ? sum / n : 0;
    if (frameTimes) mx = std::max(avg * 3.0f, std::min(mx, avg * 8.0f));
    float step = NiceStep(mx, 3), top = ceilf(mx * 1.05f / step) * step;
    float padL = Sc(40), padR = Sc(8), padT = Sc(8), padB = frameTimes ? Sc(6) : Sc(20);
    float x0 = p.x + padL, x1 = p.x + w - padR, y0 = p.y + padT, y1 = p.y + height - padB;
    auto Y = [&](float val) { return y1 - (y1 - y0) * std::min(val, top) / top; };
    auto X = [&](size_t i) { return x0 + (x1 - x0) * i / (float)(v.size() - 1); };
    // y grid + labels
    for (float t = 0; t <= top + 0.01f; t += step) {
        float y = Y(t);
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), U32(V4(S.dim, t == 0 ? 0.35f : 0.15f)));
        std::string l = frameTimes ? Fmt(step < 1 ? "%.1f ms" : "%.0f ms", t) : Fmt("%.0f", t);
        ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, l.c_str());
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(x0 - ts.x - Sc(6), y - ts.y * 0.5f), U32(V4(S.dim, 0.8f)), l.c_str());
    }
    // x labels (minutes) for FPS charts
    if (!frameTimes) {
        float mins = v.size() / 6.0f;
        float xs = NiceStep(mins, 6);
        for (float m = 0; m <= mins + 0.01f; m += xs) {
            float x = x0 + (x1 - x0) * (m * 6) / (float)(v.size() - 1);
            if (x > x1 + 1) break;
            std::string l = m >= 60 ? Fmt("%dh%02d", (int)m / 60, (int)m % 60) : Fmt("%.0f min", m);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(x - Sc(4), y1 + Sc(3)), U32(V4(S.dim, 0.8f)), l.c_str());
        }
    }
    // gaps: shaded
    for (size_t i = 0; i < v.size(); i++) if (v[i] <= 0) {
        size_t j = i; while (j + 1 < v.size() && v[j + 1] <= 0) j++;
        float a = X(i > 0 ? i - 1 : 0), b = X(std::min(j + 1, v.size() - 1));
        dl->AddRectFilled(ImVec2(a, y0), ImVec2(b, y1), U32(V4(S.dim, 0.07f)));
        i = j;
    }
    // the line, broken at gaps
    std::vector<ImVec2> seg;
    auto flush = [&]() { if (seg.size() >= 2) dl->AddPolyline(seg.data(), (int)seg.size(), U32(V4(S.accent)), 0, Sc(1.5f)); else if (seg.size() == 1) dl->AddCircleFilled(seg[0], Sc(2), U32(V4(S.accent))); seg.clear(); };
    for (size_t i = 0; i < v.size(); i++) { if (v[i] > 0) seg.push_back(ImVec2(X(i), Y(v[i]))); else flush(); }
    flush();
    if (frameTimes) for (size_t i = 0; i < v.size(); i++) if (v[i] > 25 && v[i] > avg * 2.5f) dl->AddCircleFilled(ImVec2(X(i), Y(v[i])), Sc(2.5f), IM_COL32(240, 80, 70, 255));
    if (ImGui::IsItemHovered()) {
        float mxp = ImGui::GetIO().MousePos.x;
        int i = std::clamp((int)std::lround((mxp - x0) / (x1 - x0) * (v.size() - 1)), 0, (int)v.size() - 1);
        dl->AddLine(ImVec2(X(i), y0), ImVec2(X(i), y1), U32(V4(S.text, 0.25f)));
        if (frameTimes) ImGui::SetTooltip("%.2f ms", v[i]);
        else {
            int sec = i * 10;
            std::string when = Fmt("%d:%02d", sec / 60, sec % 60);
            if (v[i] > 0) ImGui::SetTooltip("%s  -  %.0f FPS", when.c_str(), v[i]);
            else ImGui::SetTooltip("%s  -  no frames measured\n(game in the background, loading, paused or minimized - or ANTI OCD couldn't see the game's frames)", when.c_str());
        }
    }
}
// "Frames measured for 31 of 33 minutes"
static void Coverage(const std::vector<float>& line, int64_t sessionSecs) {
    int with = 0; for (float x : line) if (x > 0) with++;
    if (line.empty()) return;
    ImGui::PushFont(F_Small);
    float share = with / (float)line.size();
    ImVec4 c = share < 0.7f ? ImVec4(0.95f, 0.6f, 0.2f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    ImGui::TextColored(c, "Frames measured for %s of %s%s", FmtDuration((int64_t)with * 10).c_str(), FmtDuration(sessionSecs).c_str(),
                       share < 0.7f ? " - the grey parts had no frame data (averages only count the measured parts)" : "");
    ImGui::PopFont();
}
static void DrawPerformanceTab(Game& g) {
    using namespace perf;
    ImGui::Dummy(ImVec2(0, Sc(2)));
    ImGui::BeginChild("##perfscroll", ImVec2(0, 0));
    PerfStatusLine();
    float avail = ImGui::GetContentRegionAvail().x, gap = Sc(8);
    auto it = live.find(g.id);
    if (g.running && it != live.end()) {
        Live& L = it->second;
        SectionLabel("RIGHT NOW");
        int per = avail > Sc(820) ? 8 : 4;
        float w = (avail - gap * (per - 1)) / per;
        int k = 0;
        auto tile = [&](const char* l, const std::string& v, const char* sub, ImU32 c = 0) { if (k % per) ImGui::SameLine(0, gap); StatTile(l, v, sub, w, c); k++; };
        bool fps = L.frames > 0 && GetTickCount64() - L.lastFrameAt < 3000;
        bool bg = S.perfFgOnly && !L.inFront;
        tile("FPS", fps && !bg ? Fmt("%.0f", L.fps) : "-", bg ? "game in the background" : fps ? SrcName(L.src) : (!S.fpsTrack ? "off" : L.frames ? "no frames right now" : "no frames yet"));
        tile("1% LOW", fps && L.low1 > 0 ? Fmt("%.0f", L.low1) : "-", "last 20 s");
        tile("FRAME TIME", fps ? Fmt("%.1f ms", L.ftAvg) : "-", nullptr);
        tile("GPU", Num(L.gpu, "%.0f%%"), L.gpuTotal >= 0 ? Fmt("all apps %.0f%%", L.gpuTotal).c_str() : nullptr);
        tile("GPU TEMP", Num(L.gpuHw.temp, "%.0f °C"), L.gpuHw.fan > 0 ? Fmt("fan %.0f rpm", L.gpuHw.fan).c_str() : nullptr,
             L.gpuHw.temp >= 85 ? IM_COL32(240, 90, 70, 255) : 0);
        tile("GPU CLOCK", Num(L.gpuHw.clockMHz, "%.0f MHz"), L.gpuHw.power >= 0 ? Fmt("power %.0f%%", L.gpuHw.power).c_str() : nullptr);
        tile("VIDEO MEMORY", L.vram >= 0 ? Fmt("%.1f GB", L.vram / 1024) : "-", gpuMemMB > 0 ? Fmt("allocated, of %.0f GB", gpuMemMB / 1024).c_str() : "allocated");
        tile("CPU", Num(L.cpu, "%.0f%%"), L.cpuTotal >= 0 ? Fmt("all apps %.0f%%", L.cpuTotal).c_str() : nullptr);
        if (per == 4) {}
        ImGui::PushFont(F_Small);
        ImGui::TextDisabled("Memory: the game %s, the PC %s used", L.ram >= 0 ? Fmt("%.1f GB", L.ram / 1024).c_str() : "-", L.sysRam >= 0 ? Fmt("%.0f%%", L.sysRam).c_str() : "-");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        SectionLabel("FRAME TIMES (LAST 20 SECONDS)");
        std::vector<float> ft(L.recent.begin(), L.recent.end());
        if (ft.size() > 2400) ft.erase(ft.begin(), ft.end() - 2400);
        PerfChart("##ftlive", ft, Sc(110), true);
        if (L.frames > 0 && !L.line.empty()) {
            SectionLabel("FRAMES PER SECOND, THIS SESSION");
            std::vector<float> fl(L.line.begin(), L.line.end());
            PerfChart("##fpsnow", fl, Sc(110), false);
        }
        ImGui::Dummy(ImVec2(0, Sc(6)));
    } else if (g.running) {
        ImGui::TextDisabled("Starting to measure...");
    }
    // sessions
    std::vector<const Session*> ss;
    for (int i = (int)g.sessions.size() - 1; i >= 0; i--) if (g.sessions[i].perf.is_object()) ss.push_back(&g.sessions[i]);
    SectionLabel("SESSIONS");
    if (ss.empty()) {
        ImGui::TextDisabled(g.running ? "This session is added when you stop playing." : "Nothing measured yet - play the game once and the numbers show up here.");
        ImGui::EndChild();
        return;
    }
    // weighted averages over measured sessions
    {
        double tFps = 0, wFps = 0, tLow = 0, tTemp = 0, wTemp = 0, tGpu = 0, wGpu = 0; float worstTemp = -1;
        for (auto* s : ss) {
            double w = (double)s->seconds;
            if (s->perf.contains("fps")) { tFps += s->perf["fps"].get<double>() * w; tLow += s->perf.value("low1", 0.0) * w; wFps += w; }
            if (s->perf.contains("gpuTemp")) { tTemp += s->perf["gpuTemp"].get<double>() * w; wTemp += w; worstTemp = std::max(worstTemp, s->perf.value("gpuTempMax", -1.0f)); }
            if (s->perf.contains("gpu")) { tGpu += s->perf["gpu"].get<double>() * w; wGpu += w; }
        }
        int per = 4; float w = (avail - gap * (per - 1)) / per; int k = 0;
        auto tile = [&](const char* l, const std::string& v, const char* sub) { if (k % per) ImGui::SameLine(0, gap); StatTile(l, v, sub, w); k++; };
        tile("AVERAGE FPS", wFps ? Fmt("%.0f", tFps / wFps) : "-", Fmt("%d sessions", (int)ss.size()).c_str());
        tile("AVERAGE 1% LOW", wFps ? Fmt("%.0f", tLow / wFps) : "-", nullptr);
        tile("GPU", wGpu ? Fmt("%.0f%%", tGpu / wGpu) : "-", nullptr);
        tile("GPU TEMP", wTemp ? Fmt("%.0f °C", tTemp / wTemp) : "-", worstTemp > 0 ? Fmt("hottest %.0f °C", worstTemp).c_str() : nullptr);
    }
    ImGui::Dummy(ImVec2(0, Sc(4)));
    static std::string selFor; static int sel = 0;
    if (selFor != g.id) { selFor = g.id; sel = 0; }
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("##perfsess", 12, tf, ImVec2(0, std::min(Sc(300), ImGui::GetFrameHeightWithSpacing() * (ss.size() + 1.6f))))) {
        const char* cols[] = {"Date", "Length", "FPS", "1% low", "0.1% low", "Frame time", "Stutters", "GPU", "GPU °C", "VRAM avg", "CPU", "RAM"};
        const float wts[] = {2.2f, 1.1f, 0.7f, 0.8f, 0.9f, 1.1f, 0.9f, 0.7f, 1.0f, 0.9f, 0.7f, 0.9f};
        for (int c = 0; c < 12; c++) ImGui::TableSetupColumn(cols[c], 0, wts[c]);
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableHeadersRow();
        auto num = [](const json& p, const char* k, const char* fmt, double div = 1) { if (!p.contains(k)) ImGui::TextDisabled("-"); else ImGui::Text(fmt, p[k].get<double>() / div); };
        for (size_t i = 0; i < ss.size(); i++) {
            const json& p = ss[i]->perf;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(Fmt("%s##ps%d", FmtDate(ss[i]->start, "%d %b %Y, %H:%M").c_str(), (int)i).c_str(), sel == (int)i, ImGuiSelectableFlags_SpanAllColumns)) sel = (int)i;
            if (ImGui::IsItemHovered() && p.contains("src")) ImGui::SetTooltip("%s%s%s", p.value("src", std::string()).c_str(), p.contains("gpuName") ? " on " : "", p.value("gpuName", std::string()).c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtDuration(ss[i]->seconds).c_str());
            ImGui::TableNextColumn(); num(p, "fps", "%.0f");
            ImGui::TableNextColumn(); num(p, "low1", "%.0f");
            ImGui::TableNextColumn(); num(p, "low01", "%.0f");
            ImGui::TableNextColumn(); num(p, "ft", "%.1f ms");
            ImGui::TableNextColumn(); num(p, "stutters", "%.0f");
            ImGui::TableNextColumn(); num(p, "gpu", "%.0f%%");
            ImGui::TableNextColumn(); if (p.contains("gpuTemp")) ImGui::Text("%.0f / %.0f", p["gpuTemp"].get<double>(), p.value("gpuTempMax", 0.0)); else ImGui::TextDisabled("-");
            ImGui::TableNextColumn(); num(p, "vram", "%.1f GB", 1024);
            ImGui::TableNextColumn(); num(p, "cpu", "%.0f%%");
            ImGui::TableNextColumn(); num(p, "ram", "%.1f GB", 1024);
        }
        ImGui::EndTable();
    }
    if (sel < (int)ss.size()) {
        const json& p = ss[sel]->perf;
        if (p.contains("line") && p["line"].is_array() && p["line"].size() >= 2) {
            SectionLabel(("Frames per second - " + FmtDate(ss[sel]->start, "%d %b %Y, %H:%M")).c_str());
            std::vector<float> fl; for (auto& x : p["line"]) fl.push_back(x.get<float>());
            PerfChart("##fpssel", fl, Sc(130), false);
            Coverage(fl, ss[sel]->seconds);
        }
        ImGui::PushFont(F_Small);
        std::string extra;
        if (p.contains("gpuClock")) extra += Fmt("GPU clock %d MHz   ", p["gpuClock"].get<int>());
        if (p.contains("gpuPower")) extra += Fmt("GPU power %.0f%%   ", p["gpuPower"].get<double>());
        if (p.contains("ftMax")) extra += Fmt("Worst frame %.0f ms   ", p["ftMax"].get<double>());
        if (p.contains("vramPeak")) extra += Fmt("VRAM peak %.1f GB%s   ", p["vramPeak"].get<double>() / 1024, p.contains("vramOf") ? Fmt(" of %.0f", p["vramOf"].get<double>() / 1024).c_str() : "");
        if (p.contains("bgSecs")) extra += Fmt("In the background %s (not counted)   ", FmtDuration(p["bgSecs"].get<int64_t>()).c_str());
        if (p.contains("cpuTotal")) extra += Fmt("CPU (all apps) %.0f%%", p["cpuTotal"].get<double>());
        if (!extra.empty()) ImGui::TextDisabled("%s", extra.c_str());
        ImGui::PopFont();
    }
    if (ImGui::TreeNode("Frame events (for troubleshooting)")) {
        ImGui::PushFont(F_Small);
        static const char* st[] = {"off", "running", "no permission", "failed", "", "restarting"};
        int s0 = state;
        ImGui::TextDisabled("Session: %s%s   restarts: %d", st[std::clamp(s0, 0, 5)], lastError.empty() || s0 == 1 ? "" : (" (" + lastError + ")").c_str(), restarts.load());
        ImGui::TextDisabled("Events Windows dropped: %llu   Counting frames from process %lu%s", (unsigned long long)evLost.load(),
                            it != live.end() ? (unsigned long)it->second.framePid : 0ul, it != live.end() && !it->second.inFront ? " (game in the background)" : "");
        ImGui::TextDisabled("Seen since start: DirectX %llu   DirectX 9 %llu   kernel 215: %llu  171: %llu  184: %llu",
                            (unsigned long long)evCount[SRC_DXGI].load(), (unsigned long long)evCount[SRC_D3D9].load(), (unsigned long long)evCount[SRC_K215].load(),
                            (unsigned long long)evCount[SRC_K171].load(), (unsigned long long)evCount[SRC_K184].load());
        ImGui::PopFont();
        ImGui::TreePop();
    }
    ImGui::PushFont(F_Small); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Stutters: frames over 25 ms that took 2.5x longer than the frames just before them. Loading screens, pauses "
                       "(over 1 s) and time with the game in the background aren't counted. Video memory is what the game has allocated "
                       "(like Task Manager shows) - games reserve more when your card has room, so it's not what they need. "
                       "VRAM in sessions from before this version is the peak. CPU temperature isn't shown - Windows doesn't give it "
                       "to programs without installing a driver (HWiNFO does that).");
    ImGui::PopStyleColor(); ImGui::PopFont();
    ImGui::EndChild();
}

// ---------------------------------------------------------------- the FPS counter in a corner (optional)
// A tiny always-on-top window that clicks pass through. Hidden from recordings and screenshots.
static HWND g_fpsWnd = nullptr;
static std::wstring g_fpsText;
static LRESULT CALLBACK FpsWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH bg = CreateSolidBrush(RGB(12, 12, 14)); FillRect(dc, &r, bg); DeleteObject(bg);
        static HFONT f = CreateFontW(-MulDiv(11, GetDpiForWindow(h), 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
        HGDIOBJ old = SelectObject(dc, f);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB((BYTE)(S.accent[0] * 255), (BYTE)(S.accent[1] * 255), (BYTE)(S.accent[2] * 255)));
        RECT tr = r; InflateRect(&tr, -8, -3);
        DrawTextW(dc, g_fpsText.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}
static void FpsOverlayHide() { if (g_fpsWnd) ShowWindow(g_fpsWnd, SW_HIDE); }
static void TickFpsOverlay() {
    using namespace perf;
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 500;
    Game* g = nullptr; Live* L = nullptr;
    if (S.fpsOverlay && S.perfTrack && S.fpsTrack)
        for (auto& x : G) if (x.running && x.id != g_pausedGameId) { auto it = live.find(x.id); if (it != live.end() && it->second.frames && now - it->second.lastFrameAt < 3000) { g = &x; L = &it->second; break; } }
    if (!g) { FpsOverlayHide(); return; }
    if (!g_fpsWnd) {
        WNDCLASSW wc{}; wc.lpfnWndProc = FpsWndProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"AOCD_FPS"; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        g_fpsWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"AOCD_FPS", L"", WS_POPUP,
                                   0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
        if (!g_fpsWnd) return;
        SetLayeredWindowAttributes(g_fpsWnd, 0, 200, LWA_ALPHA);
        SetWindowDisplayAffinity(g_fpsWnd, 0x11 /*WDA_EXCLUDEFROMCAPTURE*/);
    }
    std::wstring t = U2W(Fmt("%.0f FPS", L->fps));
    if (S.fpsOverlayDetail) {
        t += U2W(Fmt("  %.1f ms", L->ftAvg));
        if (L->gpu >= 0) t += U2W(Fmt("  GPU %.0f%%", L->gpu));
        if (L->gpuHw.temp > 0) t += U2W(Fmt(" %.0f\xC2\xB0" "C", L->gpuHw.temp));
    }
    g_fpsText = t;
    // size to the text, in the chosen corner of the game's screen
    HDC dc = GetDC(g_fpsWnd);
    HFONT f = CreateFontW(-MulDiv(11, GetDpiForWindow(g_fpsWnd), 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz{}; GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
    SelectObject(dc, old); DeleteObject(f); ReleaseDC(g_fpsWnd, dc);
    int W = sz.cx + 16, H = sz.cy + 6;
    HWND gw = GameWindow(L->pids);
    HMONITOR mon = MonitorFromWindow(gw ? gw : GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    RECT a = mi.rcMonitor; int m = 10;
    int x = (S.fpsOverlayCorner & 1) ? a.right - W - m : a.left + m;
    int y = (S.fpsOverlayCorner & 2) ? a.bottom - H - m : a.top + m;
    SetWindowPos(g_fpsWnd, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_fpsWnd, nullptr, TRUE);
}
