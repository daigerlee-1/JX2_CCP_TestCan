#ifdef USE_MFC
#include <afxwin.h>
#else
#include <windows.h>
#endif
#include <commctrl.h>
#include <mmsystem.h>
#pragma comment(lib,"winmm.lib")
#include <future>
#include <chrono>
#include <condition_variable>
#include <thread>
#include "Lamp.h"
#include "VectorCan.h"
#pragma comment(lib,"comctl32.lib")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
using namespace std::chrono_literals;
using std::wstring;
enum Id { Channel=101, Rate, Connect, Address, Payload, Send, Trace, Clear, Level, Scan, Step, Cycle, Current, ApplyCurrent, Port=120 };
std::vector<VectorCan::ChannelInfo> devices;
int selectedPort=3;
constexpr auto ink=RGB(24,38,62), muted=RGB(85,103,128), blue=RGB(27,91,222), white=RGB(255,255,255);
constexpr unsigned rates[]={500000,250000,125000,1000000};
constexpr int width=900,height=636;
struct Reply { bool connected; wstring log; };
VectorCan driver;
std::future<Reply> job;
HWND dialog{};
HFONT body{},bold{},title{},mono{};
bool online=false;
int level=30;
wstring status=L"연결 대기";
HWND item(int id){return GetDlgItem(dialog,id);}
int choice(int id){return static_cast<int>(SendMessage(item(id),CB_GETCURSEL,0,0));}
uds::Route route(){return choice(Address)==0 ? uds::physical : uds::functional;}
wstring stamp() {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t buf[32]{};
    swprintf_s(buf,L"%02u:%02u:%02u.%03u   ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    return buf;
}
wstring frameText(const uds::Frame& f) {
    wchar_t buf[32]{};
    swprintf_s(buf,L"0x%03X    [%u]   ",f.id,f.dlc);
    wstring s=buf;
    for (unsigned i=0; i<f.dlc; ++i) {
        swprintf_s(buf,L"%02X ",f.data[i]);
        s+=buf;
    }
    return s;
}
// The UI owns start/stop. Join the sender before closing the XL port.
class LampSender {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable wake;
    bool stopping=false;
    unsigned requested=0;
    wstring records, error;
    void run() {
        using Clock=std::chrono::steady_clock;
        const bool fineTimer=timeBeginPeriod(1)==TIMERR_NOERROR;
        auto next=Clock::now();
        std::unique_lock<std::mutex> lock(mutex);
        while (!stopping) {
            const unsigned current=requested;
            uds::Frame frame;
            if (!lamp::encode(current,frame)) { error=L"밝기 범위 오류"; break; }
            lock.unlock();
            try {
                auto line=stamp()+L"TX LED   "+frameText(frame)+
                    L"  Level "+std::to_wstring(current)+L"\r\n";
                driver.transmit(frame,false);
                lock.lock();
                if (records.size()<8192) records+=line;
            } catch(const wstring& e) {
                if (!lock.owns_lock()) lock.lock();
                error=e; break;
            } catch(...) {
                if (!lock.owns_lock()) lock.lock();
                error=L"LED 송신 실패"; break;
            }
            const auto now=Clock::now();
            if (now>=next) next+=200ms;
            if (next<=now) next=now+200ms;
            wake.wait_until(lock,next,[&]{return stopping || requested!=current;});
        }
        if (fineTimer) timeEndPeriod(1);
    }
public:
    ~LampSender(){ stop(); }
    bool active() const {return worker.joinable();}
    void start(unsigned value) {
        if (active() || value>lamp::maxLevel) return;
        stopping=false;
        requested=value;
        error.clear();
        records.clear();
        worker=std::thread(&LampSender::run,this);
    }
    void update(unsigned value) {
        if (!active() || value>lamp::maxLevel) return;
        std::lock_guard<std::mutex> lock(mutex);
        requested=value;
        wake.notify_one();
    }
    void stop() {
        if (!active()) return;
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping=true;
            wake.notify_one();
        }
        worker.join();
    }
    bool read(wstring& lines) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.swap(records);
        if (!error.empty()) {lines+=stamp()+error; return false;}
        if (lines.size()>=2) lines.resize(lines.size()-2);
        return true;
    }
} sender;
// Only one consecutive frame is needed after CTS for this routine.
template<class Bus>
Reply exchangeOn(Bus& bus,uds::Route r,uds::Frame key,uds::Frame first,uds::Frame last) {
    using Clock=std::chrono::steady_clock;
    const bool split=first.dlc!=0;
    const auto& tx=split?first:key;
    wstring log=stamp()+L"TX REQ   "+frameText(tx)+L"\r\n";
    try {
        bus.transmit(tx,true);
        if (split) {
            auto fcDeadline=Clock::now()+1s;
            unsigned waits=0;
            for (;;) {
                if (Clock::now()>=fcDeadline) return {true,log+stamp()+L"Flow Control 시간 초과"};
                uds::Frame fc{};
                if (!bus.poll(fc) || fc.id!=r.response) continue;
                log+=stamp()+L"RX       "+frameText(fc)+L"\r\n";
                if (fc.dlc<3 || fc.dlc>8) return {true,log+L"잘못된 Flow Control"};
                if (fc.data[0]==0x31 && ++waits<=3) {
                    fcDeadline=Clock::now()+1s;
                    continue;
                }
                if (fc.data[0]!=0x30) return {true,log+L"Flow Control 거부 또는 형식 오류"};
                log+=stamp()+L"TX REQ   "+frameText(last)+L"\r\n";
                bus.transmit(last,false);
                break;
            }
        }
        auto deadline=Clock::now()+1s;
        const auto limit=Clock::now()+15s;
        while (Clock::now()<deadline) {
            uds::Frame rx{};
            if (!bus.poll(rx)) continue;
            auto result=uds::classify(r,key,rx);
            if (result==uds::Result::Ignore) continue;
            log+=stamp()+L"RX       "+frameText(rx);
            switch(result) {
            case uds::Result::Pending:
                log+=L"   NRC 78\r\n";
                deadline=(std::min)(Clock::now()+5s,limit);
                continue;
            case uds::Result::Positive: return {true,log+L"   Positive SID"};
            case uds::Result::Negative: {
                wchar_t nrc[20]{};
                swprintf_s(nrc,L"   NRC 0x%02X",rx.data[3]);
                return {true,log+nrc};
            }
            case uds::Result::Unsupported: return {true,log+L"   Multi-frame unsupported"};
            default: return {true,log+L"   Invalid frame"};
            }
        }
        return {true,log+stamp()+L"TIMEOUT  적용 여부 미확인"};
    } catch (const wstring& error) {
        return {false,log+stamp()+error+L" / 적용 여부 미확인"};
    }
}
Reply exchangeFrame(uds::Route route,uds::Frame key,uds::Frame first,uds::Frame last) {
    return exchangeOn(driver,route,key,first,last);
}
void append(const wstring& s) {
    HWND h=item(Trace);
    if (GetWindowTextLength(h)>50000) SetWindowText(h,L"");
    SendMessage(h,EM_SETSEL,static_cast<WPARAM>(-1),-1);
    SendMessage(h,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>((s+L"\r\n").c_str()));
    SendMessage(h,EM_SCROLLCARET,0,0);
}
void refresh() {
    bool idle=!job.valid();
    EnableWindow(item(Cycle),sender.active() || (idle && online));
    SetWindowText(item(Cycle),sender.active()?L"밝기 송신 정지":L"밝기 송신 시작");
    EnableWindow(item(Connect),idle && (online || choice(Channel)>0));
    EnableWindow(item(Scan),idle && !online);
    for (int id:{Channel,Rate}) EnableWindow(item(id),idle && !online);
    for (int id:{Address,Payload}) EnableWindow(item(id),idle);
    EnableWindow(item(Send),idle && online);
    EnableWindow(item(ApplyCurrent),idle && online);
    EnableWindow(item(Current),idle);
    for (int i=0;i<lamp::portCount;++i) EnableWindow(item(Port+i),idle);
    SetWindowText(item(Connect),online?L"연결 해제":L"연결");
    status=!idle?L"처리 중":online?L"Vector 연결":L"연결 대기";
    InvalidateRect(dialog,nullptr,FALSE);
}
void collectLamp(bool stop) {
    if (!sender.active()) return;
    if (stop) sender.stop();
    wstring lines;
    bool ok=sender.read(lines);
    if (!lines.empty()) append(lines);
    if (!ok || stop) {
        sender.stop();
        append(stamp()+L"LED STOP");
        refresh();
    }
}
void setLevel(int value) {
    if (value<0 || value>static_cast<int>(lamp::maxLevel)) return;
    level=value;
    SendMessage(item(Step),CB_SETCURSEL,level,0);
    SendMessage(item(Level),TBM_SETPOS,TRUE,level);
    sender.update(level);
    InvalidateRect(dialog,nullptr,FALSE);
}
void startLamp() {
    uds::Frame f;
    if (!lamp::encode(level,f)) return;
    {
        auto prompt=devices.at(choice(Channel)-1).name+L"\nL_HU_State  /  200 ms + 변경 시\n"+
            frameText(f)+L"\nHU_PwrState = 2   /   HU_HardReset_Available = 1\n\n"+
            L"시험 벤치에서 동일 ID 송신기가 없는지 확인하세요.\n밝기 변경 시 즉시 반영됩니다. 송신할까요?";
        if (MessageBox(dialog,prompt.c_str(),L"LED 밝기 송신",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
    }
    sender.start(level);
}
void option(HWND h,const wchar_t* s);
void scan() {
    HWND h=item(Channel);
    SendMessage(h,CB_RESETCONTENT,0,0);
    devices.clear();
    option(h,L"CAN 채널 선택");
    SendMessage(h,CB_SETCURSEL,0,0);
    wstring log;
    try {
        devices=VectorCan::discover(log);
        append(stamp()+log+L"CAN 채널 검색 완료");
        log.clear();
        for (const auto& d:devices) {
            if (SendMessage(h,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(d.name.c_str()))<0)
                throw wstring(L"채널 목록 생성 실패");
            append(stamp()+d.name);
        }
        if (devices.empty()) append(stamp()+L"실물 CAN 채널 없음 / 장비 연결 후 재검색하세요.");
    } catch (const wstring& e) {append(stamp()+log+e);}
}
bool readCurrent(unsigned& value) {
    wchar_t text[5]{};
    int count=GetWindowText(item(Current),text,5);
    if (count<1 || count>3) return false;
    value=0;
    for (int i=0;i<count;++i) {
        if (text[i]<L'0' || text[i]>L'9') return false;
        value=value*10U+static_cast<unsigned>(text[i]-L'0');
    }
    return value<=255U;
}
void sendCurrent() {
    unsigned value=0;
    lamp::CurrentRequest request;
    if (!readCurrent(value) || !lamp::currentRequest(selectedPort,value,request)) {
        append(stamp()+L"LED 전류는 0~255 사이의 정수로 입력하세요.");
        SetFocus(item(Current));
        SendMessage(item(Current),EM_SETSEL,0,-1);
        return;
    }
    job=std::async(std::launch::async,exchangeFrame,uds::physical,request.key,request.first,request.last);
}
void control(int id) {
    if (id>=Port && id<Port+lamp::portCount && !job.valid()) {
        selectedPort=lamp::firstPort+id-Port;
        for (int i=0;i<lamp::portCount;++i) InvalidateRect(item(Port+i),nullptr,FALSE);
        return;
    }
    if (id==Clear) SetWindowText(item(Trace),L"");
    if (id==Step) {setLevel(choice(Step)); return;}
    if (id==Cycle && sender.active()) {collectLamp(true); return;}
    if (job.valid()) return;
    if (id==ApplyCurrent && online) {
        sendCurrent();
    } else if (id==Cycle && online) {
        startLamp();
    } else if (id==Scan && !online) {
        scan();
    } else if (id==Connect) {
        const int index=choice(Channel)-1, speed=choice(Rate);
        if (online) {
            collectLamp(true);
            driver.close();
            online=false;
            append(stamp()+L"DISCONNECTED");
        } else if (index>=0 && static_cast<size_t>(index)<devices.size() && speed>=0 && speed<4) {
            job=std::async(std::launch::async,[selected=devices[index],speed]()->Reply{
                wstring log;
                try {
                    driver.connect(selected,rates[speed],log);
                    return {true,stamp()+log+L"VECTOR   "+selected.name+L" / "+std::to_wstring(rates[speed])};
                } catch(const wstring& e) {driver.close(); return {false,stamp()+log+e};}
            });
        }
    } else if (id==Send && online) {
        wchar_t hex[80]{};
        GetWindowText(item(Payload),hex,80);
        uds::Frame tx;
        auto r=route();
        if (!uds::encode(r,hex,tx)) {
            append(stamp()+L"ERROR    1~7바이트를 두 자리 HEX로 입력하세요.");
            return;
        }
        {
            wchar_t prompt[400]{};
            swprintf_s(prompt,L"%s  /  %u kbit/s\n%s\n\n%s\n\n시험 벤치에서 1회 송신하시겠습니까?",
                devices.at(choice(Channel)-1).name.c_str(),rates[choice(Rate)]/1000,r.request==uds::functional.request?
                L"기능 요청입니다. 여러 ECU에 전달될 수 있습니다.":L"물리 요청",frameText(tx).c_str());
            if (MessageBox(dialog,prompt,L"Vector CAN",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
        }
        job=std::async(std::launch::async,exchangeFrame,r,tx,uds::Frame{},uds::Frame{});
    }
    refresh();
}

void fill(HDC dc,RECT r,COLORREF c) {
    SetDCBrushColor(dc,c);
    FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void label(HDC dc,int x,int y,const wchar_t* s,HFONT font,COLORREF c=ink) {
    auto old=SelectObject(dc,font);
    SetTextColor(dc,c);
    SetBkMode(dc,TRANSPARENT);
    TextOut(dc,x,y,s,lstrlen(s));
    SelectObject(dc,old);
}
void paint(HDC dc) {
    fill(dc,{0,0,width,height},RGB(239,243,249));
    fill(dc,{0,0,width,72},ink);
    fill(dc,{25,20,30,53},RGB(80,210,206));
    label(dc,44,16,L"JX2   /   Mood Lamp",title,white);
    label(dc,330,28,L"CCP      CAN DIAGNOSTICS",body,RGB(175,193,217));
    label(dc,772,25,status.c_str(),bold,online?RGB(85,236,195):white);
    for (auto r:{RECT{20,90,880,179},RECT{20,195,500,427},RECT{516,195,880,427},RECT{20,443,880,616}})
        fill(dc,r,white);
    label(dc,40,103,L"인터페이스",body,muted);
    label(dc,40,131,L"Vector XL  /  CAN",bold);
    label(dc,222,103,L"Vector CAN 채널",body,muted);
    label(dc,588,103,L"Classical CAN",body,muted);
    label(dc,40,211,L"UDS 진단 요청",bold);
    label(dc,40,286,L"UDS 데이터   /   HEX  ·  1–7 bytes",body,muted);
    label(dc,40,370,L"길이와 00 패딩은 자동으로 추가됩니다.",body,muted);
    label(dc,40,394,L"실장비 모드   ·   송신 전 데이터를 확인하세요.",body,blue);
    label(dc,536,207,L"LED 포트",bold);
    label(dc,681,211,L"0x784   →   0x78C",body,muted);
    label(dc,536,274,L"전류",body);
    label(dc,659,274,L"0–255",body,muted);
    fill(dc,{536,306,860,307},RGB(219,226,237));
    label(dc,536,320,L"밝기",body);
    label(dc,536,357,L"0–101   /   200 ms",body,muted);
    label(dc,536,382,sender.active()?L"● 밝기 송신 중":L"밝기 송신 정지",
          bold,sender.active()?RGB(0,125,98):muted);
    label(dc,40,460,L"통신 기록",bold);
    label(dc,164,464,L"시간  /  방향  /  CAN ID  /  DLC  /  데이터  /  결과",body,muted);
}
void draw(const DRAWITEMSTRUCT& d) {
    auto dc=d.hDC;
    RECT r=d.rcItem;
    {
        const bool unselected=d.CtlID>=Port && d.CtlID!=static_cast<UINT>(Port+selectedPort-lamp::firstPort);
        auto bg=unselected?RGB(230,237,248):(d.itemState&ODS_DISABLED)?RGB(169,185,209):(d.itemState&ODS_SELECTED)?ink:
            (d.CtlID==Cycle && sender.active())?RGB(189,54,59):blue;
        fill(dc,r,bg);
        wchar_t buf[32]{};
        GetWindowText(d.hwndItem,buf,32);
        auto old=SelectObject(dc,body);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,unselected?ink:white);
        DrawText(dc,buf,-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        SelectObject(dc,old);
    }
    if (d.itemState&ODS_FOCUS) DrawFocusRect(dc,&r);
}

HFONT font(int size,int weight,const wchar_t* face=L"Malgun Gothic") {
    return CreateFont(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,face);
}
HWND add(int id,const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int w,int h,HFONT f) {
    auto ctrl=CreateWindowEx(0,cls,text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,x,y,w,h,dialog,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandle(nullptr),nullptr);
    SendMessage(ctrl,WM_SETFONT,reinterpret_cast<WPARAM>(f),TRUE);
    return ctrl;
}
void option(HWND h,const wchar_t* s) {SendMessage(h,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(s));}
void combo(int id,int x,int y,int w,std::initializer_list<const wchar_t*> options) {
    auto h=add(id,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,x,y,w,230,body);
    for(auto s:options) option(h,s);
    SendMessage(h,CB_SETCURSEL,0,0);
}
void button(int id,const wchar_t* s,int x,int y,int w,int h) {
    add(id,L"BUTTON",s,BS_OWNERDRAW,x,y,w,h,body);
}
LRESULT CALLBACK events(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    switch(msg) {
    case WM_COMMAND:
        if (LOWORD(wp)==IDCANCEL) {PostMessage(h,WM_CLOSE,0,0);return 0;}
        if (LOWORD(wp)==IDOK) return 0;
        if (HIWORD(wp)==BN_CLICKED || HIWORD(wp)==CBN_SELCHANGE) {
            try {control(LOWORD(wp));}
            catch(...) {append(L"작업 시작 실패"); refresh();}
            return 0;
        }
        break;
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lp)==item(Level))
            setLevel(static_cast<int>(SendMessage(item(Level),TBM_GETPOS,0,0)));
        return 0;
    case WM_TIMER:
        if (wp==1) collectLamp(false);
        if (wp==1 && job.valid() && job.wait_for(0ms)==std::future_status::ready) {
            try {
                auto reply=job.get();
                online=reply.connected;
                if (!online) {collectLamp(true); driver.close();}
                append(reply.log);
            } catch(...) {
                collectLamp(true);
                driver.close(); online=false;
                append(L"통신 작업 실패");
            }
            refresh();
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        paint(BeginPaint(h,&ps));
        EndPaint(h,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(wp)); return 0;
    case WM_DRAWITEM: draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(wp),white);
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    case WM_CLOSE:
        collectLamp(true);
        if (job.valid()) return 0;
        driver.close();
        EndDialog(h,IDCANCEL);
        return 0;
    case WM_NCDESTROY:
        sender.stop();
        KillTimer(h,1);
        RemoveWindowSubclass(h,events,1);
        for(auto f:{body,bold,title,mono}) DeleteObject(f);
        break;
    }
    return DefSubclassProc(h,msg,wp,lp);
}
void setup(HWND h) {
    dialog=h;
    RECT r{0,0,width,height};
    AdjustWindowRectEx(&r,static_cast<DWORD>(GetWindowLongPtr(h,GWL_STYLE)),FALSE,
        static_cast<DWORD>(GetWindowLongPtr(h,GWL_EXSTYLE)));
    RECT area{};
    SystemParametersInfo(SPI_GETWORKAREA,0,&area,0);
    const int w=r.right-r.left, ht=r.bottom-r.top;
    SetWindowPos(h,nullptr,(area.left+area.right-w)/2,(area.top+area.bottom-ht)/2,w,ht,SWP_NOZORDER);
    if (!SetWindowSubclass(h,events,1,0) || !SetTimer(h,1,40,nullptr)) {
        EndDialog(h,IDCANCEL); return;
    }
    body=font(15,400); bold=font(18,700); title=font(28,700,L"Segoe UI"); mono=font(17,400,L"Consolas");

    combo(Channel,222,131,262,{L"CAN 채널 선택"});
    button(Scan,L"재검색",494,127,78,33);
    combo(Rate,588,131,141,{L"500 kbit/s",L"250 kbit/s",L"125 kbit/s",L"1000 kbit/s"});
    button(Connect,L"연결",744,127,116,33);
    combo(Address,40,249,439,{L"물리 요청       TX  0x784       →       RX  0x78C",
                                  L"기능 요청       TX  0x7DF       →       RX  0x780"});
    add(Payload,L"EDIT",L"3E 00",WS_BORDER|ES_AUTOHSCROLL,40,317,302,33,mono);
    SendMessage(item(Payload),EM_SETLIMITTEXT,60,0);
    button(Send,L"1회 송신",355,315,124,36);
    for (int i=0;i<lamp::portCount;++i)
        button(Port+i,std::to_wstring(lamp::firstPort+i).c_str(),536+41*i,235,37,28);
    add(Current,L"EDIT",L"80",WS_BORDER|ES_NUMBER|ES_CENTER,578,272,75,26,mono);
    button(ApplyCurrent,L"전류 설정",714,268,146,33);
    combo(Step,578,318,75,{L"0"});
    for (unsigned i=1;i<=lamp::maxLevel;++i) option(item(Step),std::to_wstring(i).c_str());
    SendMessage(item(Step),CB_SETCURSEL,level,0);
    add(Level,TRACKBAR_CLASS,L"",TBS_NOTICKS,663,318,197,32,body);
    SendMessage(item(Level),TBM_SETRANGEMAX,TRUE,lamp::maxLevel);
    SendMessage(item(Level),TBM_SETPOS,TRUE,level);
    button(Cycle,L"밝기 송신 시작",714,364,146,44);
    button(Clear,L"지우기",778,455,82,32);
    add(Trace,L"EDIT",L"",ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL|WS_BORDER,40,495,820,104,mono);
    SendMessage(item(Trace),EM_SETLIMITTEXT,65000,0);
    scan();
    refresh();
}
void initControls(){
    INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_BAR_CLASSES|ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
}
}
#ifdef USE_MFC
class MainDialog final : public CDialog {
public:
    MainDialog():CDialog(101U){}
    BOOL OnInitDialog() override {
        CDialog::OnInitDialog();
        setup(m_hWnd);
        return TRUE;
    }
};
class LampApp final : public CWinApp {
    BOOL InitInstance() override {
        initControls();
        CWinApp::InitInstance();
        MainDialog main;
        m_pMainWnd=&main;
        main.DoModal();
        m_pMainWnd=nullptr;
        return FALSE;
    }
} application;
#else
INT_PTR CALLBACK initDialog(HWND h,UINT msg,WPARAM,LPARAM) {
    if (msg!=WM_INITDIALOG) return FALSE;
    setup(h);
    return TRUE;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    initControls();
    return DialogBox(instance,MAKEINTRESOURCE(101),nullptr,initDialog)==-1?1:0;
}
#endif
