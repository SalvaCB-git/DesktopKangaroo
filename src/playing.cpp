// What the programs are playing: Windows gathers it (GlobalSystemMediaTransportControls), with the art, the time and the buttons that
// each one allows, and it also keeps a volume for each program. All of it is asked in a thread that lives while the strip is seen.
#include "playing.h"
#include "common.h"
#include <appmodel.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <inspectable.h>
#include <knownfolders.h>
#include <mmdeviceapi.h>
#include <roapi.h>
#include <shcore.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <uiautomationclient.h>
#include <wincodec.h>
#include <winstring.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

// MinGW does not have these. The methods that are not used only keep their place.
#define UNUSED(n) virtual HRESULT STDMETHODCALLTYPE Unused##n() = 0;
struct Event { __int64 token; };
template <class T> struct IAsync : IInspectable {            // IAsyncOperation
    STDMETHOD(put_Completed)(IUnknown*) = 0;
    STDMETHOD(get_Completed)(IUnknown**) = 0;
    STDMETHOD(GetResults)(T*) = 0;
};
template <class T> struct IList : IInspectable {             // IVectorView
    STDMETHOD(GetAt)(unsigned, T*) = 0;
    STDMETHOD(get_Size)(unsigned*) = 0;
};
struct IRate : IInspectable { STDMETHOD(get_Value)(double*) = 0; };      // IReference
struct IArt : IInspectable { STDMETHOD(OpenReadAsync)(IAsync<IInspectable*>**) = 0; };         // IRandomAccessStreamReference
struct IProperties : IInspectable {
    STDMETHOD(get_Title)(HSTRING*) = 0;
    UNUSED(1) UNUSED(2)
    STDMETHOD(get_Artist)(HSTRING*) = 0;
    UNUSED(4) UNUSED(5) UNUSED(6) UNUSED(7) UNUSED(8)
    STDMETHOD(get_Thumbnail)(IArt**) = 0;
};
struct IControls : IInspectable {
    STDMETHOD(get_Play)(boolean*) = 0;
    STDMETHOD(get_Pause)(boolean*) = 0;
    UNUSED(2) UNUSED(3) UNUSED(4) UNUSED(5)
    STDMETHOD(get_Next)(boolean*) = 0;
    STDMETHOD(get_Previous)(boolean*) = 0;
    UNUSED(8) UNUSED(9) UNUSED(10) UNUSED(11) UNUSED(12) UNUSED(13)
    STDMETHOD(get_Position)(boolean*) = 0;
};
struct IInfo : IInspectable {
    STDMETHOD(get_Controls)(IControls**) = 0;
    STDMETHOD(get_Status)(int*) = 0;
    UNUSED(2) UNUSED(3)
    STDMETHOD(get_Rate)(IRate**) = 0;
};
struct ITimeline : IInspectable {
    STDMETHOD(get_Start)(LONGLONG*) = 0;
    STDMETHOD(get_End)(LONGLONG*) = 0;
    UNUSED(2) UNUSED(3)
    STDMETHOD(get_Position)(LONGLONG*) = 0;
    STDMETHOD(get_Told)(LONGLONG*) = 0;
};
struct ISession : IInspectable {
    STDMETHOD(get_App)(HSTRING*) = 0;
    STDMETHOD(GetProperties)(IAsync<IProperties*>**) = 0;
    STDMETHOD(GetTimeline)(ITimeline**) = 0;
    STDMETHOD(GetInfo)(IInfo**) = 0;
    STDMETHOD(Play)(IAsync<boolean>**) = 0;
    STDMETHOD(Pause)(IAsync<boolean>**) = 0;
    UNUSED(6) UNUSED(7) UNUSED(8) UNUSED(9)
    STDMETHOD(Next)(IAsync<boolean>**) = 0;
    STDMETHOD(Previous)(IAsync<boolean>**) = 0;
    UNUSED(12) UNUSED(13) UNUSED(14) UNUSED(15) UNUSED(16) UNUSED(17)
    STDMETHOD(Seek)(LONGLONG, IAsync<boolean>**) = 0;
    STDMETHOD(add_Timeline)(IUnknown*, Event*) = 0;
    STDMETHOD(remove_Timeline)(Event) = 0;
    STDMETHOD(add_Info)(IUnknown*, Event*) = 0;
    STDMETHOD(remove_Info)(Event) = 0;
    STDMETHOD(add_Properties)(IUnknown*, Event*) = 0;
    STDMETHOD(remove_Properties)(Event) = 0;
};
struct IManager : IInspectable {
    STDMETHOD(GetCurrent)(ISession**) = 0;
    STDMETHOD(GetSessions)(IList<ISession*>**) = 0;
    UNUSED(2) UNUSED(3)
    STDMETHOD(add_Sessions)(IUnknown*, Event*) = 0;
    STDMETHOD(remove_Sessions)(Event) = 0;
};
struct IManagerStatics : IInspectable { STDMETHOD(Request)(IAsync<IManager*>**) = 0; };
constexpr wchar_t kManager[] = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
// Of the generic interfaces, made from the names of their types as the documentation of WinRT says
constexpr GUID kGotManager = {0x10f0074e, 0x923d, 0x5510, {0x8f, 0x4a, 0xdd, 0xe3, 0x77, 0x54, 0xca, 0x0e}}, kGotProperties = {0x84593a3d, 0x951a, 0x55b6, {0x83, 0x53, 0x52, 0x05, 0xe5, 0x77, 0x79, 0x7b}},
               kGotArt = {0x3dddecf4, 0x1d39, 0x58e8, {0x83, 0xb1, 0xdb, 0xed, 0x54, 0x1c, 0x7f, 0x35}},
               kNewSessions = {0x2e2a8630, 0xdc8c, 0x530a, {0x97, 0x46, 0xbc, 0x98, 0x4d, 0x4b, 0x02, 0x9e}}, kNewTimeline = {0xe8bf62af, 0xfac1, 0x5fff, {0x90, 0x53, 0x0b, 0xf1, 0x91, 0xae, 0x77, 0x7e}},
               kNewInfo = {0x2bdf1426, 0xd41f, 0x5896, {0x89, 0x7f, 0xef, 0xc0, 0xb0, 0xfa, 0x73, 0x92}}, kNewProperties = {0x0f2ce2b7, 0xafa7, 0x5ed0, {0x8c, 0xb6, 0x8c, 0x40, 0xcf, 0x9b, 0x3a, 0x5f}};
constexpr PROPERTYKEY kTarget = {{0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2};       // System.Link.TargetParsingPath
constexpr GUID kStatics = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};

namespace Playing {
template <class T> struct Ptr {           // a reference that is given back
    T* p = nullptr;
    ~Ptr() { Free(); }
    void Free() { if (p) p->Release(); p = nullptr; }
    T** operator&() { Free(); return &p; }
    T* operator->() const { return p; }
    operator T*() const { return p; }
    Ptr() = default;
    Ptr(const Ptr&) = delete;
    Ptr& operator=(const Ptr&) = delete;
};
enum : LONG { TIME = 1, STATE = 2, TEXT = 4, LIST = 8, EVERYTHING = 15 };
enum { CHANGING = 2, PLAYING = 4, PAUSED = 5 };              // the status that Windows gives

struct Worker {                           // of the window and of the thread, which may end later
    LONG refs = 1;
    HWND wnd;
    UINT msg;
    SIZE art;
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    LONG changed = EVERYTHING;
    SRWLOCK lock = SRWLOCK_INIT;          // of what follows
    bool stop = false;
    std::vector<std::pair<What, LONGLONG>> todo;
    void AddRef() { InterlockedIncrement(&refs); }
    void Release() { if (!InterlockedDecrement(&refs)) { CloseHandle(wake); delete this; } }
    void Tell(LONG what) { InterlockedOr(&changed, what); SetEvent(wake); }
};
static Worker* g_worker;                  // of the window

struct Handler : IUnknown {               // Windows calls it when something ends or changes, in any thread
    LONG refs = 1;
    const GUID& own;
    explicit Handler(const GUID& own) : own(own) {}
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        *out = id == IID_IUnknown || id == IID_IAgileObject || id == own ? this : nullptr;
        if (*out) AddRef();
        return *out ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override { const LONG n = InterlockedDecrement(&refs); if (!n) delete this; return n; }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IUnknown*, void*) = 0;
    virtual ~Handler() {}
};
struct Changed final : Handler {
    Worker* worker;
    LONG what;
    Changed(const GUID& own, Worker* w, LONG what) : Handler(own), worker(w), what(what) { w->AddRef(); }
    ~Changed() { worker->Release(); }
    STDMETHODIMP Invoke(IUnknown*, void*) override { worker->Tell(what); return S_OK; }
};
struct Ended final : Handler {
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    using Handler::Handler;
    ~Ended() { CloseHandle(event); }
    STDMETHODIMP Invoke(IUnknown*, void*) override { SetEvent(event); return S_OK; }
};
template <class T> static bool Wait(IAsync<T>* operation, const GUID& got, T* result) {
    Ended* ended = new Ended(got);
    const bool ok = SUCCEEDED(operation->put_Completed(ended)) && WaitForSingleObject(ended->event, 3000) == WAIT_OBJECT_0 &&
                    SUCCEEDED(operation->GetResults(result));
    ended->Release();
    return ok;
}
static std::wstring Take(HSTRING s) {
    UINT32 n = 0;
    const wchar_t* text = WindowsGetStringRawBuffer(s, &n);
    std::wstring all(text, n);
    WindowsDeleteString(s);
    return all;
}

// ---------------------------------------------------------------- The programs
struct Program {                          // who plays: Windows only gives its name for the taskbar
    std::wstring id, name, exe;
    explicit Program(const std::wstring& id) : id(id), name(id) {
        Ptr<IShellItem2> item;
        PWSTR text = nullptr;
        if (PathMatchSpecW(id.c_str(), L"*.exe")) name.resize(id.size() - 4);                  // what Windows says of who has no shortcut
        if (FAILED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, id.c_str(), IID_PPV_ARGS(&item)))) return;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text))) name = text;
        CoTaskMemFree(text);
        text = nullptr;
        if (SUCCEEDED(item->GetString(kTarget, &text))) exe = text;
        CoTaskMemFree(text);
    }
    bool Is(DWORD pid) const {
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return false;
        wchar_t text[MAX_PATH] = L"";
        UINT32 n = MAX_PATH;
        const bool packaged = !GetApplicationUserModelId(process, &n, text);
        bool is = packaged && !lstrcmpiW(text, id.c_str());
        DWORD cch = MAX_PATH;
        if (!packaged && QueryFullProcessImageNameW(process, 0, text, &cch)) {
            is = !lstrcmpiW(text, exe.c_str());
            wchar_t* file = PathFindFileNameW(text);
            is = is || !lstrcmpiW(file, id.c_str());
            PathRemoveExtensionW(file);
            is = is || (exe.empty() && lstrlenW(file) > 2 && StrStrIW(id.c_str(), file));              // as "Chrome.Profile 1"
        }
        CloseHandle(process);
        return is;
    }
};
struct Sound {                            // the volume of a program: it may have several, and in several outputs
    std::vector<ISimpleAudioVolume*> all;
    void Clear() { for (ISimpleAudioVolume* v : all) v->Release(); all.clear(); }
    ~Sound() { Clear(); }
    void Find(const Program& program) {
        Clear();
        Ptr<IMMDeviceEnumerator> devices;
        Ptr<IMMDeviceCollection> outputs;
        UINT count = 0;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
            FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs)) || FAILED(outputs->GetCount(&count))) return;
        for (UINT i = 0; i < count; i++) {
            Ptr<IMMDevice> output;
            Ptr<IAudioSessionManager2> manager;
            Ptr<IAudioSessionEnumerator> sessions;
            int n = 0;
            if (FAILED(outputs->Item(i, &output)) || FAILED(output->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) ||
                FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&n))) continue;
            for (int k = 0; k < n; k++) {
                Ptr<IAudioSessionControl> session;
                Ptr<IAudioSessionControl2> more;
                ISimpleAudioVolume* volume = nullptr;
                DWORD pid = 0;
                if (SUCCEEDED(sessions->GetSession(k, &session)) && SUCCEEDED(session->QueryInterface(IID_PPV_ARGS(&more))) &&
                    SUCCEEDED(more->GetProcessId(&pid)) && pid && program.Is(pid) && SUCCEEDED(session->QueryInterface(IID_PPV_ARGS(&volume)))) all.push_back(volume);
            }
        }
    }
};

// Spotify has a volume of its own, that Windows does not know: its bar is moved as the screen readers do. It is heard about a second later.
struct Own {
    static constexpr int kStep = 10;      // what that bar goes by
    Ptr<IUIAutomation2> automation;
    Ptr<IUIAutomationRangeValuePattern> bar;
    int tries = 0, asked = -1;            // times that it will still be looked for, because the first question is what makes Spotify show it
    bool again = false;
    void Begin(const Program* program) {
        bar.Free();
        asked = -1;
        again = false;
        tries = program && StrStrIW(program->id.c_str(), L"Spotify") && RegRead(kAppKey, kSpotifyVal, 1) ? 5 : 0;
    }
    // shortcut: if Spotify has never been in sight since it began, it may not have a bar to show. Then the volume is that of Windows
    bool Find(const Program& program) {
        Ptr<IUIAutomationElement> window, slider;
        Ptr<IUIAutomationCondition> kind, most, both;
        Ptr<IUIAutomationElementArray> found;
        DWORD pid = 0;
        HWND h = nullptr;
        while ((h = FindWindowExW(nullptr, h, L"Chrome_WidgetWin_1", nullptr)))
            if (GetWindowTextLengthW(h) && GetWindowThreadProcessId(h, &pid) && program.Is(pid)) break;
        if (!h) return false;
        if (!automation && (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&automation))) ||
                            FAILED(automation->put_AutoSetFocus(FALSE)))) { automation.Free(); return false; }        // it would take the keyboard
        automation->put_ConnectionTimeout(1000);
        automation->put_TransactionTimeout(1000);
        VARIANT v;
        v.vt = VT_I4; v.lVal = UIA_SliderControlTypeId;
        automation->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &kind);
        v.vt = VT_R8; v.dblVal = 1;       // the others are of seconds, or of pixels
        automation->CreatePropertyCondition(UIA_RangeValueMaximumPropertyId, v, &most);
        int n = 0;
        return SUCCEEDED(automation->CreateAndCondition(kind, most, &both)) && SUCCEEDED(automation->ElementFromHandle(h, &window)) && window &&
               SUCCEEDED(window->FindAll(TreeScope_Descendants, both, &found)) && found && SUCCEEDED(found->get_Length(&n)) && n == 1 &&
               SUCCEEDED(found->GetElement(0, &slider)) && SUCCEEDED(slider->GetCurrentPatternAs(UIA_RangeValuePatternId, IID_PPV_ARGS(&bar))) && bar;
    }
    int Value() {                         // 0 to 100, or -1
        double value = 0;
        if (!bar || asked >= 0) return asked;
        return SUCCEEDED(bar->get_CurrentValue(&value)) ? static_cast<int>(value * 100 + .5) : -1;
    }
    void Set(int value) {
        again = SUCCEEDED(bar->SetValue(value / 100.));
        asked = value;
        if (!again) { bar.Free(); asked = -1; tries = 5; }         // it is not there any more: perhaps another
    }
    void Repeat() {                       // minimized, it only shows a value when the next one comes: else the old one would be read the next time
        if (again && bar) bar->SetValue(asked / 100.);
        again = false;
    }
};

// ---------------------------------------------------------------- What is told
static HBITMAP Picture(IInspectable* data, SIZE most) {      // as high as it is asked, not wider than that, and with round corners
    Ptr<IStream> stream;
    Ptr<IWICImagingFactory> wic;
    Ptr<IWICBitmapDecoder> file;
    Ptr<IWICBitmapFrameDecode> frame;
    Ptr<IWICBitmapScaler> scaled;
    Ptr<IWICFormatConverter> pixels;
    UINT w = 0, h = 0;
    if (!data || FAILED(CreateStreamOverRandomAccessStream(data, IID_PPV_ARGS(&stream))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &file)) || FAILED(file->GetFrame(0, &frame)) ||
        FAILED(frame->GetSize(&w, &h)) || !w || !h) return nullptr;
    const int high = most.cy, whole = std::max(1, MulDiv(w, high, h)), wide = std::min<int>(whole, most.cx);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = wide; info.bmiHeader.biHeight = -high; info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    DWORD* bits = nullptr;
    const HBITMAP picture = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
    const WICRect middle = {(whole - wide) / 2, 0, wide, high};
    if (!picture || FAILED(wic->CreateBitmapScaler(&scaled)) || FAILED(scaled->Initialize(frame, whole, high, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(&pixels)) ||
        FAILED(pixels->Initialize(scaled, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(pixels->CopyPixels(&middle, wide * 4, wide * high * 4, reinterpret_cast<BYTE*>(bits)))) {
        DeleteObject(picture);
        return nullptr;
    }
    const float r = std::min(high / 10.f, wide / 2.f);
    for (int y = 0; y < high; y++) for (int x = 0; x < wide; x++) {
        const float dx = std::max(0.f, r - std::min(x + .5f, wide - x - .5f)), dy = std::max(0.f, r - std::min(y + .5f, high - y - .5f));
        const float in = std::clamp(r + .5f - std::sqrt(dx * dx + dy * dy), 0.f, 1.f);
        if (in < 1) for (int c = 0; c < 4; c++) { BYTE& b = reinterpret_cast<BYTE*>(&bits[y * wide + x])[c]; b = static_cast<BYTE>(b * in); }
    }
    return picture;
}
// The window of a program: that with the title in its own, as the browsers do, or the first one
static HWND WindowOf(const Program& program, const std::wstring& title) {
    struct Search { const Program& program; const std::wstring& title; HWND best; } search = {program, title, nullptr};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Search& s = *reinterpret_cast<Search*>(lp);
        wchar_t text[300];
        DWORD pid = 0;
        if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW || !GetWindowTextW(h, text, 300)) return TRUE;
        GetWindowThreadProcessId(h, &pid);
        if (!s.program.Is(pid)) return TRUE;
        const bool this_one = !s.title.empty() && StrStrIW(text, s.title.c_str());
        if (this_one || !s.best) s.best = h;
        return !this_one;
    }, reinterpret_cast<LPARAM>(&search));
    return search.best;
}

struct Listener {                         // the work of the thread
    struct Session { ISession* p; Event state; bool live; };
    Worker* const w;
    Handler *const onList, *const onState, *const onTime, *const onText;
    Ptr<IManager> manager;
    Event list = {}, time = {}, text = {};
    std::vector<Session> all;
    std::vector<ISession*> live;          // what plays or is paused
    ISession* shown = nullptr;            // one of them
    std::unique_ptr<Program> program;     // of the one that is shown
    std::wstring title;
    Sound sound;
    Own own;

    explicit Listener(Worker* w) : w(w), onList(new Changed(kNewSessions, w, LIST)), onState(new Changed(kNewInfo, w, LIST | STATE)),
                                   onTime(new Changed(kNewTimeline, w, TIME)), onText(new Changed(kNewProperties, w, TEXT)) {}
    ~Listener() {
        Show(nullptr);
        for (Session& s : all) Forget(s);
        if (manager) manager->remove_Sessions(list);
        for (Handler* h : {onList, onState, onTime, onText}) h->Release();
    }
    bool Begin() {
        HSTRING_HEADER header;
        HSTRING name;
        Ptr<IManagerStatics> statics;
        Ptr<IAsync<IManager*>> asked;
        return SUCCEEDED(WindowsCreateStringReference(kManager, ARRAYSIZE(kManager) - 1, &header, &name)) &&
               SUCCEEDED(RoGetActivationFactory(name, kStatics, reinterpret_cast<void**>(&statics))) && SUCCEEDED(statics->Request(&asked)) &&
               Wait<IManager*>(asked, kGotManager, &manager) && manager && SUCCEEDED(manager->add_Sessions(onList, &list));
    }
    void Forget(Session& s) {
        if (s.p == shown) Show(nullptr);
        s.p->remove_Info(s.state);
        s.p->Release();
    }
    void Show(ISession* session) {
        if (shown) { shown->remove_Timeline(time); shown->remove_Properties(text); }
        shown = session;
        sound.Clear();
        program = shown ? std::make_unique<Program>(Id(shown)) : nullptr;
        own.Begin(program.get());
        if (!shown) return;
        shown->add_Timeline(onTime, &time);
        shown->add_Properties(onText, &text);
    }
    void List() {
        Ptr<IList<ISession*>> now;
        std::vector<Session> before;
        unsigned n = 0;
        before.swap(all);
        if (SUCCEEDED(manager->GetSessions(&now)) && now) now->get_Size(&n);
        for (unsigned i = 0; i < n; i++) {
            Session s = {};
            if (FAILED(now->GetAt(i, &s.p)) || !s.p) continue;
            const auto had = std::find_if(before.begin(), before.end(), [&](const Session& b) { return b.p == s.p; });
            if (had == before.end()) s.p->add_Info(onState, &s.state);
            else { s.p->Release(); s = *had; before.erase(had); }
            all.push_back(s);
        }
        for (Session& s : before) Forget(s);
    }
    static std::wstring Id(ISession* s) {
        HSTRING id = nullptr;
        s->get_App(&id);
        return Take(id);
    }
    static int Status(ISession* s) {
        Ptr<IInfo> info;
        int status = 0;
        if (SUCCEEDED(s->GetInfo(&info)) && info) info->get_Status(&status);
        return status;
    }
    bool Choose(LONGLONG pick) {          // what is seen stays, though another begins. Else, the one that plays. Is it another?
        live.clear();
        for (Session& s : all) {
            const int status = Status(s.p);
            s.live = status == PLAYING || status == PAUSED || (s.live && status == CHANGING);
            if (s.live) live.push_back(s.p);
        }
        ISession* best = nullptr;
        if (pick >= 0 && pick < static_cast<LONGLONG>(live.size())) best = live[pick];
        else if (std::find(live.begin(), live.end(), shown) != live.end()) best = shown;
        else {
            Ptr<ISession> current;        // for Windows. It is not the same object as in the list
            const std::wstring id = SUCCEEDED(manager->GetCurrent(&current)) && current ? Id(current) : L"";
            int most = -1;
            for (ISession* s : live) {
                const int points = 2 * (Status(s) == PLAYING) + (Id(s) == id);
                if (points > most) { most = points; best = s; }
            }
        }
        if (best == shown) return false;
        Show(best);
        return true;
    }
    void Tell(LONG changed) {
        Now* const now = new Now;
        now->count = static_cast<int>(live.size());
        now->at = static_cast<int>(std::find(live.begin(), live.end(), shown) - live.begin());
        if (shown) {
            Ptr<ITimeline> line;
            Ptr<IInfo> info;
            Ptr<IControls> can;
            Ptr<IRate> rate;
            boolean able = FALSE, next = FALSE, previous = FALSE, seek = FALSE;
            int status = 0;
            if (SUCCEEDED(shown->GetTimeline(&line)) && line) {
                line->get_Start(&now->start);
                line->get_End(&now->end);
                line->get_Position(&now->position);
                line->get_Told(&now->told);
            }
            if (SUCCEEDED(shown->GetInfo(&info)) && info) {
                info->get_Status(&status);
                if (SUCCEEDED(info->get_Rate(&rate)) && rate) rate->get_Value(&now->rate);
                if (SUCCEEDED(info->get_Controls(&can)) && can) {
                    status == PLAYING ? can->get_Pause(&able) : can->get_Play(&able);
                    can->get_Next(&next);
                    can->get_Previous(&previous);
                    can->get_Position(&seek);
                }
            }
            now->playing = status == PLAYING;
            now->able = able; now->next = next; now->previous = previous; now->seek = seek;
            now->app = program->name;
            now->same = !(changed & TEXT);
            if (!now->same) {
                Ptr<IAsync<IProperties*>> asked;
                Ptr<IProperties> properties;
                Ptr<IArt> art;
                Ptr<IAsync<IInspectable*>> opening;
                Ptr<IInspectable> data;
                HSTRING s = nullptr;
                if (SUCCEEDED(shown->GetProperties(&asked)) && Wait<IProperties*>(asked, kGotProperties, &properties) && properties) {
                    if (SUCCEEDED(properties->get_Title(&s))) now->title = Take(s);
                    s = nullptr;
                    if (SUCCEEDED(properties->get_Artist(&s))) now->artist = Take(s);
                    if (SUCCEEDED(properties->get_Thumbnail(&art)) && art && SUCCEEDED(art->OpenReadAsync(&opening)) &&
                        Wait<IInspectable*>(opening, kGotArt, &data)) now->art = Picture(data, w->art);
                }
                title = now->title;
            }
            if (sound.all.empty() || changed & STATE) sound.Find(*program);                    // it may not have one until it is heard
            float volume = 0;
            BOOL mute = FALSE;
            now->sound = !sound.all.empty() && SUCCEEDED(sound.all[0]->GetMasterVolume(&volume)) && SUCCEEDED(sound.all[0]->GetMute(&mute));
            now->volume = static_cast<int>(volume * 100 + .5f);
            now->mute = mute;
            if (own.tries) own.tries = own.Find(*program) ? 0 : own.tries - 1;
            const int bar = own.Value();
            if (bar >= 0 || own.tries) { now->sound = bar >= 0; now->volume = std::max(bar, 0); now->step = Own::kStep; }
        }
        AcquireSRWLockExclusive(&w->lock);
        const bool told = !w->stop && PostMessageW(w->wnd, w->msg, 0, reinterpret_cast<LPARAM>(now));
        ReleaseSRWLockExclusive(&w->lock);
        if (!told) delete now;
    }
    void Do(What what, LONGLONG value) {
        Ptr<IAsync<boolean>> asked;       // nobody waits for the answer: what changes is told
        if (!shown) return;
        switch (what) {
        case TOGGLE: Status(shown) == PLAYING ? shown->Pause(&asked) : shown->Play(&asked); break;
        case PREVIOUS: shown->Previous(&asked); break;
        case NEXT: shown->Next(&asked); break;
        case SEEK: shown->Seek(value, &asked); break;
        case VOLUME:
            if (own.bar) own.Set(static_cast<int>(value));
            else for (ISimpleAudioVolume* v : sound.all) v->SetMasterVolume(value / 100.f, nullptr);
            if (value) for (ISimpleAudioVolume* v : sound.all) v->SetMute(FALSE, nullptr);
            break;
        case MUTE: for (ISimpleAudioVolume* v : sound.all) v->SetMute(value != 0, nullptr); break;
        case SHOW:
            if (const HWND h = WindowOf(*program, title)) {
                if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
                SetForegroundWindow(h);
            } else {                      // it is only beside the clock, or its window is of Windows: started again, it comes
                const std::wstring app = L"shell:AppsFolder\\" + program->id;
                SHELLEXECUTEINFOW s = {};
                s.cbSize = sizeof s; s.fMask = SEE_MASK_FLAG_NO_UI; s.lpFile = app.c_str(); s.nShow = SW_SHOWNORMAL;
                ShellExecuteExW(&s);
            }
            break;
        case PICK: break;
        }
    }
    void Run() {
        if (!Begin()) return;
        for (;;) {
            const bool late = WaitForSingleObject(w->wake, own.again ? 30 : own.tries ? 70 : INFINITE) == WAIT_TIMEOUT;
            if (late && own.again) { own.Repeat(); continue; }
            std::vector<std::pair<What, LONGLONG>> todo;
            AcquireSRWLockExclusive(&w->lock);
            const bool stop = w->stop;
            todo.swap(w->todo);
            ReleaseSRWLockExclusive(&w->lock);
            LONG changed = InterlockedExchange(&w->changed, 0);
            LONGLONG pick = -1;
            for (const auto& [what, value] : todo) {
                Do(what, value);
                if (what == PICK) { pick = value; changed |= STATE; }
            }
            if (stop) {
                if (own.again) Sleep(30);
                own.Repeat();
                return;
            }
            if (!changed && !late && !own.tries) continue;
            if (changed & LIST) List();
            if (changed & (LIST | STATE) && Choose(pick)) changed = EVERYTHING;
            Tell(changed);
        }
    }
};

void Start(HWND h, UINT msg, SIZE art) {
    g_worker = new Worker;
    g_worker->wnd = h; g_worker->msg = msg; g_worker->art = art;
    g_worker->Tell(EVERYTHING);
    g_worker->AddRef();
    const HANDLE thread = CreateThread(nullptr, 0, [](void* p) -> DWORD {
        Worker* const w = static_cast<Worker*>(p);
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Listener(w).Run();
        CoUninitialize();
        w->Release();
        return 0;
    }, g_worker, 0, nullptr);
    if (thread) CloseHandle(thread);
    else g_worker->Release();
}
void Stop() {
    if (!g_worker) return;
    AcquireSRWLockExclusive(&g_worker->lock);
    g_worker->stop = true;
    ReleaseSRWLockExclusive(&g_worker->lock);
    SetEvent(g_worker->wake);
    g_worker->Release();
    g_worker = nullptr;
}
void Do(What what, LONGLONG value) {
    if (!g_worker) return;
    AcquireSRWLockExclusive(&g_worker->lock);
    auto& todo = g_worker->todo;
    if (!todo.empty() && todo.back().first == what && (what == VOLUME || what == SEEK)) todo.back().second = value;           // only the last counts
    else todo.emplace_back(what, value);
    ReleaseSRWLockExclusive(&g_worker->lock);
    SetEvent(g_worker->wake);
}
}
