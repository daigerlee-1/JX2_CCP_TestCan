#define XL_SEARCH_TEST
#include "../Source/App.cpp"
#include <cassert>
#include <clocale>
#include <fstream>

// Scripted transport for tests only. Never activates a hardware port.
struct TestBus {
    std::vector<uds::Frame> sent, incoming;
    void transmit(uds::Frame f,bool flush) {
        assert(flush==sent.empty());
        sent.push_back(f);
    }
    bool poll(uds::Frame& f) {
        assert(!incoming.empty());
        f=incoming.front();
        incoming.erase(incoming.begin());
        return true;
    }
};
void checkTransfer() {
    lamp::CurrentRequest req;
    assert(lamp::currentRequest(3,80,req));
    TestBus bus;
    bus.incoming={{0x780,8,{0x30}},{0x78C,8,{0x31}},{0x78C,8,{0x30,0,0}},
        {0x78C,8,{3,0x7F,0x31,0x78}},{0x78C,8,{4,0x71,1,0xFA,0xCC}}};
    auto result=exchangeOn(bus,uds::physical,req.key,req.first,req.last);
    assert(bus.sent.size()==2 && bus.sent[0].data==req.first.data && bus.sent[1].data==req.last.data);
    assert(result.log.find(L"Positive SID")!=wstring::npos);
    bus={};
    bus.incoming={{0x78C,8,{0x32}}};
    result=exchangeOn(bus,uds::physical,req.key,req.first,req.last);
    assert(bus.sent.size()==1 && result.log.find(L"Flow Control")!=wstring::npos);
    bus={};
    bus.incoming={{0x780,8,{2,0x7E,0}}};
    result=exchangeOn(bus,uds::functional,{0x7DF,8,{2,0x3E,0}},{},{});
    assert(bus.sent.size()==1 && result.log.find(L"Positive SID")!=wstring::npos);
}
struct DriverSearchTest {
    static int run() {
        VectorCan probe;
        auto paths=VectorCan::paths();
        wstring log;
        try {
            for (unsigned i=0;i<2;++i) {
                probe.start(paths,log);
                const auto channels=probe.channels();
                wprintf(L"%lsChannels: %zu\n",log.c_str(),channels.size());
                if (channels.empty() || log.find(L"XL DLL   "+paths[i])==wstring::npos ||
                    log.find(L"버전 확인 불가")!=wstring::npos) return 1;
                probe.close();
                paths[i]+=L".missing-test";
            }
            probe.start(paths,log);
            return 2;
        } catch (const wstring& e) {
            wprintf(L"%ls%ls\n",log.c_str(),e.c_str());
            return e.find(L"설치하거나 복구")!=wstring::npos &&
                log.find(paths[0])!=wstring::npos && log.find(paths[1])!=wstring::npos &&
                paths[1].find(L".missing-test")!=wstring::npos ? 0 : 3;
        }
    }
};
int main(int argc,char** argv) {
    if (argc==2 && std::strcmp(argv[1],"--dll-search")==0) {
        std::setlocale(LC_ALL,".UTF8");
        return DriverSearchTest::run();
    }
    checkTransfer();
    initControls();
    auto h=CreateDialog(GetModuleHandle(nullptr),MAKEINTRESOURCE(101),nullptr,initDialog);
    assert(h && !online && !IsWindowEnabled(item(Send)) && !IsWindowEnabled(item(ApplyCurrent)));
    wchar_t caption[32]{};
    GetWindowText(item(ApplyCurrent),caption,32);
    assert(wcscmp(caption,L"전류 설정")==0);
    unsigned value=0;
    assert(readCurrent(value) && value==80 && selectedPort==3);
    for (int i=0;i<8;++i) {
        SendMessage(item(Port+i),BM_CLICK,0,0);
        assert(selectedPort==2+i && !job.valid() && !sender.active());
    }
    SendMessage(item(Port),BM_CLICK,0,0);
    for (auto bad:{L"",L"256",L"-1",L"2550",L"1A"}) {
        SetWindowText(item(Current),bad);
        assert(!readCurrent(value));
    }
    SetWindowText(item(Current),L"255");
    assert(readCurrent(value) && value==255);
    SetWindowText(item(Current),L"80");
    assert(choice(Step)==30 && SendMessage(item(Level),TBM_GETRANGEMAX,0,0)==101);
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
    void* bits=nullptr;
    auto bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
    assert(bitmap && bits);
    auto prev=SelectObject(dc,bitmap);
    paint(dc);
    for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        RECT r{};
        GetWindowRect(child,&r);
        MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);
        int state=SaveDC(dc);
        SetViewportOrgEx(dc,r.left,r.top,nullptr);
        SendMessage(child,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_NONCLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
        // Hidden combo boxes omit their selected text during WM_PRINT.
        int id=GetDlgCtrlID(child);
        if (id==Channel || id==Rate || id==Address || id==Step) {
            wchar_t selected[128]{};
            GetWindowText(child,selected,128);
            assert(selected[0]);
            label(dc,5,3,selected,body,IsWindowEnabled(child)?ink:muted);
        }
        RestoreDC(dc,state);
    }
    GdiFlush();
    BITMAPFILEHEADER header{0x4D42,54+width*height*4,0,0,54};
    std::ofstream out("obj/preview.bmp",std::ios::binary);
    out.write(reinterpret_cast<char*>(&header),sizeof(header));
    out.write(reinterpret_cast<char*>(&bi.bmiHeader),40);
    out.write(static_cast<char*>(bits),width*height*4);
    assert(out.good());
    SelectObject(dc,prev);
    DeleteObject(bitmap);
    DeleteDC(dc);
    SendMessage(item(Step),CB_SETCURSEL,101,0);
    control(Step);
    assert(SendMessage(item(Level),TBM_GETPOS,0,0)==101);
    SendMessage(item(Level),TBM_SETPOS,TRUE,0);
    SendMessage(h,WM_HSCROLL,0,reinterpret_cast<LPARAM>(item(Level)));
    assert(choice(Step)==0);
    if (argc==2 && std::strcmp(argv[1],"--scan")==0) {
        assert(!IsWindowEnabled(item(Connect)));
        assert(!devices.empty());
        for (size_t i=0;i<devices.size();++i) {
            SendMessage(item(Channel),CB_SETCURSEL,i+1,0);
            control(Channel);
            wchar_t text[128]{};
            GetWindowText(item(Channel),text,128);
            assert(devices[i].name==text && IsWindowEnabled(item(Connect)));
            wprintf(L"%ls mask=0x%llX\n",text,devices[i].mask);
        }
        SendMessage(item(Scan),BM_CLICK,0,0);
        assert(choice(Channel)==0 && !IsWindowEnabled(item(Connect)));
    }
    DestroyWindow(h);
}
