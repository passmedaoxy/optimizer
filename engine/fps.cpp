// fps.cpp: FPS measurement: ETW frame tracing, average and 1% low.
#include "pch.h"
#include "engine.h"

// ============================================================
// FRAME TIMES  (real FPS and 1% lows: no overlay, nothing injected)
// ============================================================
// Reads the game's Present calls from Windows event tracing, the way PresentMon
// does: DXGI (DirectX 10/11/12) and D3D9. Nothing touches the game process, so it's
// safe with anti-cheat. Windows only delivers the game's own events (PID filter),
// and frame times go into a fixed histogram, so a five-hour session costs no more
// memory than a five-minute one. Games that present another way (some Vulkan and
// OpenGL ones) just show no FPS.
static const GUID DXGI_PROVIDER = { 0xca11c036, 0x0102, 0x4a2d, { 0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9 } };
static const GUID D3D9_PROVIDER = { 0x783aca0a, 0x790e, 0x4d7f, { 0x84, 0x51, 0xaa, 0x85, 0x05, 0x11, 0xc6, 0xb9 } };
static const wchar_t FRAME_TRACE_NAME[] = L"OptimizerFrameTrace";

struct FrameStats {
    std::mutex m;
    DWORD pid = 0;
    double qpc_ms = 0;              // milliseconds per QPC tick
    LONGLONG last = 0;              // previous present
    uint32_t buckets[2001] = {};    // 0.1 ms each up to 200 ms; the last one is "slower"
    uint64_t frames = 0;
    double total_ms = 0;
    std::deque<LONGLONG> recent;    // presents in the last second, for the live number
};
static FrameStats g_frames;
static TRACEHANDLE g_trace_session = 0;
static TRACEHANDLE g_trace_consumer = INVALID_PROCESSTRACE_HANDLE;
static std::thread g_trace_thread;

static void WINAPI frame_event(PEVENT_RECORD rec)
{
    const USHORT id = rec->EventHeader.EventDescriptor.Id;
    const bool dxgi = IsEqualGUID(rec->EventHeader.ProviderId, DXGI_PROVIDER) != FALSE;
    if (dxgi ? id != 42 : id != 1) return;   // Present_Start
    std::lock_guard<std::mutex> lk(g_frames.m);
    if (rec->EventHeader.ProcessId != g_frames.pid || g_frames.qpc_ms <= 0) return;
    const LONGLONG ts = rec->EventHeader.TimeStamp.QuadPart;
    if (g_frames.last) {
        const double ms = (ts - g_frames.last) * g_frames.qpc_ms;
        if (ms > 0 && ms < 1000) {   // longer gaps are loading screens and alt-tabs, not frames
            ++g_frames.buckets[std::min(2000, (int)(ms * 10))];
            ++g_frames.frames;
            g_frames.total_ms += ms;
        }
    }
    g_frames.last = ts;
    g_frames.recent.push_back(ts);
    const LONGLONG second = (LONGLONG)(1000.0 / g_frames.qpc_ms);
    while (!g_frames.recent.empty() && ts - g_frames.recent.front() > second) g_frames.recent.pop_front();
}

// Stops the trace session by name. Also clears one a crashed run left running
// (ETW sessions outlive the process that started them).
void stop_frame_trace_session()
{
    std::vector<BYTE> buf(sizeof(EVENT_TRACE_PROPERTIES) + 256 * sizeof(wchar_t));
    auto* p = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
    p->Wnode.BufferSize = (ULONG)buf.size();
    p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    ControlTraceW(0, FRAME_TRACE_NAME, p, EVENT_TRACE_CONTROL_STOP);
}

FpsResult stop_frame_trace()
{
    if (g_trace_session) { stop_frame_trace_session(); g_trace_session = 0; }
    if (g_trace_consumer != INVALID_PROCESSTRACE_HANDLE) { CloseTrace(g_trace_consumer); g_trace_consumer = INVALID_PROCESSTRACE_HANDLE; }
    if (g_trace_thread.joinable()) g_trace_thread.join();
    std::lock_guard<std::mutex> lk(g_frames.m);
    FpsResult r;
    r.frames = g_frames.frames;
    if (g_frames.frames >= 100 && g_frames.total_ms > 0) {   // anything shorter says nothing
        r.avg = g_frames.frames / (g_frames.total_ms / 1000.0);
        const double target = g_frames.frames * 0.99;   // the 99th percentile frame time = "1% low"
        double seen = 0;
        for (int b = 0; b <= 2000; ++b) {
            seen += g_frames.buckets[b];
            if (seen >= target) { r.low = 1000.0 / ((b + 0.5) / 10.0); break; }
        }
    }
    g_frames.pid = 0;
    g_frames.recent.clear();
    return r;
}

void start_frame_trace(DWORD pid)
{
    stop_frame_trace();
    {
        std::lock_guard<std::mutex> lk(g_frames.m);
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        g_frames.pid = pid;
        g_frames.qpc_ms = f.QuadPart ? 1000.0 / (double)f.QuadPart : 0;
        g_frames.last = 0;
        std::fill(std::begin(g_frames.buckets), std::end(g_frames.buckets), 0u);
        g_frames.frames = 0;
        g_frames.total_ms = 0;
        g_frames.recent.clear();
    }
    stop_frame_trace_session();
    std::vector<BYTE> buf(sizeof(EVENT_TRACE_PROPERTIES) + sizeof(FRAME_TRACE_NAME));
    auto* p = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
    p->Wnode.BufferSize = (ULONG)buf.size();
    p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    p->Wnode.ClientContext = 1;   // QPC timestamps
    p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    p->BufferSize = 64;           // KB; a few small buffers are plenty for one process's presents
    p->MinimumBuffers = 4;
    p->MaximumBuffers = 16;
    p->FlushTimer = 1;
    if (StartTraceW(&g_trace_session, FRAME_TRACE_NAME, p) != ERROR_SUCCESS) {
        g_trace_session = 0;
        log_msg("[FPS] Couldn't start frame time tracing");
        return;
    }
    // Only this game's events, and only its Present_Start (one event per frame): the
    // PID and event-ID filters run inside Windows, so nothing else is ever delivered.
    // Present events sit on each provider's Analytic keyword (what PresentMon enables).
    const ULONGLONG ANALYTIC = 0x8000000000000000ULL;
    auto enable = [&](const GUID& provider, USHORT present_start) {
        EVENT_FILTER_EVENT_ID ids{};
        ids.FilterIn = TRUE;
        ids.Count = 1;
        ids.Events[0] = present_start;
        EVENT_FILTER_DESCRIPTOR filt[2]{};
        filt[0].Ptr = reinterpret_cast<ULONGLONG>(&pid);
        filt[0].Size = sizeof(DWORD);
        filt[0].Type = EVENT_FILTER_TYPE_PID;
        filt[1].Ptr = reinterpret_cast<ULONGLONG>(&ids);
        filt[1].Size = sizeof(ids);
        filt[1].Type = EVENT_FILTER_TYPE_EVENT_ID;
        ENABLE_TRACE_PARAMETERS params{};
        params.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        params.EnableFilterDesc = filt;
        params.FilterDescCount = 2;
        ULONG r = EnableTraceEx2(g_trace_session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, ANALYTIC, 0, 0, &params);
        if (r != ERROR_SUCCESS) {   // older builds without event-ID filtering: PID filter only, the callback sorts the rest
            params.FilterDescCount = 1;
            r = EnableTraceEx2(g_trace_session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION, ANALYTIC, 0, 0, &params);
        }
        return r;
    };
    const ULONG e1 = enable(DXGI_PROVIDER, 42);
    const ULONG e2 = enable(D3D9_PROVIDER, 1);
    EVENT_TRACE_LOGFILEW lf{};
    lf.LoggerName = const_cast<LPWSTR>(FRAME_TRACE_NAME);
    lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    lf.EventRecordCallback = frame_event;
    if (e1 != ERROR_SUCCESS && e2 != ERROR_SUCCESS) { stop_frame_trace(); log_msg("[FPS] Couldn't enable frame time tracing"); return; }
    g_trace_consumer = OpenTraceW(&lf);
    if (g_trace_consumer == INVALID_PROCESSTRACE_HANDLE) { stop_frame_trace(); log_msg("[FPS] Couldn't read frame times"); return; }
    g_trace_thread = std::thread([] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        TRACEHANDLE h = g_trace_consumer;
        ProcessTrace(&h, 1, nullptr, nullptr);
    });
    log_msg("[FPS] Measuring frame times");
}

// Frames presented in the last second, -1 when nothing is being measured.
double live_fps()
{
    std::lock_guard<std::mutex> lk(g_frames.m);
    if (!g_frames.pid || g_frames.qpc_ms <= 0) return -1;
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const LONGLONG second = (LONGLONG)(1000.0 / g_frames.qpc_ms);
    while (!g_frames.recent.empty() && now.QuadPart - g_frames.recent.front() > second) g_frames.recent.pop_front();
    return g_frames.frames ? (double)g_frames.recent.size() : -1;
}
