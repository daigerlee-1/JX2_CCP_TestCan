#pragma once
#include "Diagnostic.h"
#include <windows.h>
#include <shlobj.h>
#include <winver.h>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"version.lib")
#include <string>
#include <cstring>
#include <vector>
#include <mutex>

// XL API v3, Classical CAN only. Keep DLL-specific types inside this adapter.
class VectorCan {
    using Mask = uint64_t;
public:
    struct ChannelInfo {
        std::wstring name;
        unsigned index, serial;
        Mask mask;
    };
private:
    // Packed XLchannelConfig (XL API v3). Unused fields retain their ABI offsets.
#pragma pack(push,1)
    struct ChannelConfig {
        char name[32];
        uint8_t hardware, device, channel;
        uint16_t transceiver, state, error;
        uint8_t index;
        Mask mask;
        uint32_t capabilities, busCapabilities;
        uint8_t busAndVersion[89];
        uint32_t serial;
        uint8_t remaining[76];
    };
#pragma pack(pop)
    struct Config {
        uint32_t version, count, reserved[10];
        ChannelConfig channels[64];
    };
    static_assert(sizeof(ChannelConfig)==227 && offsetof(ChannelConfig,mask)==42 &&
                  offsetof(ChannelConfig,serial)==147 && offsetof(Config,channels)==48);
    using Status = short;
    struct Event {
        uint8_t tag, channel;
        uint16_t transaction, port;
        uint8_t flags, reserved;
        uint64_t timestamp;
        uint32_t id;
        uint16_t msgFlags, dlc;
        uint64_t reserved1;
        uint8_t data[8];
        uint64_t reserved2;
    };
    static_assert(sizeof(void*)==8 && sizeof(Event)==48 && offsetof(Event,data)==32);
    HMODULE dll{};
    bool started{}, active{}, opened{};
    long port = -1;
    Mask mask{};
    std::mutex io;
    Status (*openDriver)(){};
    Status (*closeDriver)(){};
    Status (*getConfig)(Config*){};
    Status (*openPort)(long*,char*,Mask,Mask*,unsigned,unsigned,unsigned){};
    Status (*closePort)(long){};
    Status (*setRate)(long,Mask,unsigned){};
    Status (*activate)(long,Mask,unsigned,unsigned){};
    Status (*deactivate)(long,Mask){};
    Status (*flush)(long){};
    Status (*send)(long,Mask,unsigned*,Event*){};
    Status (*receive)(long,unsigned*,Event*){};

    template<class T> bool bind(T& fn,const char* name) {
        FARPROC p = GetProcAddress(dll,name);
        static_assert(sizeof(fn)==sizeof(p));
        std::memcpy(&fn,&p,sizeof(p));
        return p!=nullptr;
    }
    static void check(Status rc,const wchar_t* name) {
        if (rc==204) throw std::wstring(name)+L" 오류 204 / CAN 채널이 유효하지 않습니다. 다시 검색하세요.";
        if (rc!=0) throw std::wstring(name)+L" 오류 ("+std::to_wstring(rc)+L")";
    }
public:
    VectorCan() = default;
    VectorCan(const VectorCan&) = delete;
    VectorCan& operator=(const VectorCan&) = delete;
    ~VectorCan(){ close(); }
    void close() noexcept {
        if (active) deactivate(port,mask);
        if (opened) closePort(port);
        if (started) closeDriver();
        if (dll) FreeLibrary(dll);
        active = opened = started = false;
        dll = nullptr;
        port = -1;
    }
private:
    static std::wstring fileVersion(const wchar_t* path) {
        DWORD unused=0;
        const DWORD size=GetFileVersionInfoSizeW(path,&unused);
        if (size!=0) {
            std::vector<BYTE> data(size);
            void* block=nullptr;
            UINT bytes=0;
            if (GetFileVersionInfoW(path,0,size,data.data()) &&
                VerQueryValueW(data.data(),L"\\",&block,&bytes) && bytes>=sizeof(VS_FIXEDFILEINFO)) {
                const auto* info=static_cast<const VS_FIXEDFILEINFO*>(block);
                const DWORD high=info->dwFileVersionMS, low=info->dwFileVersionLS;
                return std::to_wstring(HIWORD(high))+L"."+std::to_wstring(LOWORD(high))+
                    L"."+std::to_wstring(HIWORD(low))+L"."+std::to_wstring(LOWORD(low));
            }
        }
        return L"버전 확인 불가";
    }
    using Locations=std::array<std::wstring,2>;
    static Locations paths() {
        Locations result{};
        wchar_t dir[MAX_PATH]{};
        const UINT length=GetSystemDirectoryW(dir,MAX_PATH);
        if (length>0 && length<MAX_PATH) result[0]=std::wstring(dir)+L"\\vxlapi64.dll";
        if (SHGetFolderPathW(nullptr,CSIDL_PROGRAM_FILESX86,nullptr,SHGFP_TYPE_CURRENT,dir)==S_OK)
            result[1]=std::wstring(dir)+L"\\Vector Platform Manager\\VtpDrivers\\Common\\vxlapi64.dll";
        return result;
    }
    bool bindApi() {
        if (!bind(openDriver,"xlOpenDriver") || !bind(closeDriver,"xlCloseDriver")
            || !bind(getConfig,"xlGetDriverConfig")
            || !bind(openPort,"xlOpenPort") || !bind(closePort,"xlClosePort")
            || !bind(setRate,"xlCanSetChannelBitrate") || !bind(activate,"xlActivateChannel")
            || !bind(deactivate,"xlDeactivateChannel") || !bind(flush,"xlFlushReceiveQueue")
            || !bind(send,"xlCanTransmit") || !bind(receive,"xlReceive"))
            return false;
        return true;
    }
#ifdef XL_SEARCH_TEST
    friend struct DriverSearchTest;
#endif
    void start(const Locations& locations,std::wstring& log) {
        close();
        log.clear();
        for (const auto& path:locations) {
            if (path.empty()) continue;
            // Only absolute installation paths and their dependencies are allowed.
            dll=LoadLibraryExW(path.c_str(),nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!dll) {
                const DWORD code=GetLastError();
                log+=L"DLL 로드 실패 ("+std::to_wstring(code)+L") "+path+L"\r\n";
                continue;
            }
            wchar_t loaded[MAX_PATH]{};
            const DWORD n=GetModuleFileNameW(dll,loaded,MAX_PATH);
            const auto actual=(n>0 && n<MAX_PATH)?std::wstring(loaded):path;
            log+=L"XL DLL   "+actual+L"\r\n버전     "+fileVersion(actual.c_str())+L"\r\n";
            if (bindApi()) {
                const Status rc=openDriver();
                if (rc==0) {started=true; return;}
                log+=L"xlOpenDriver 오류 ("+std::to_wstring(rc)+L")\r\n";
            } else {
                log+=L"필수 XL API 함수 누락\r\n";
            }
            close();
        }
        throw std::wstring(L"Vector 장비 드라이버와 64비트 XL Driver Library를 설치하거나 복구하세요.");
    }
    std::vector<ChannelInfo> channels() const {
        Config config{};
        check(getConfig(&config),L"xlGetDriverConfig");
        if (config.count>64) throw std::wstring(L"XL 채널 구성 오류");
        std::vector<ChannelInfo> result;
        constexpr uint32_t activeCan=1U<<16;
        for (unsigned i=0;i<config.count;++i) {
            const auto& c=config.channels[i];
            if (c.hardware==1 || c.error!=0 || (c.busCapabilities&activeCan)==0 ||
                c.index>=64 || c.mask==0 || (c.mask&(c.mask-1))!=0) continue;
            wchar_t name[33]{};
            MultiByteToWideChar(CP_ACP,0,c.name,32,name,32);
            result.push_back({std::wstring(name)+L"  [XL "+std::to_wstring(c.index)+L"]",
                              c.index,c.serial,c.mask});
        }
        return result;
    }
public:
    static std::vector<ChannelInfo> discover(std::wstring& log) {
        VectorCan probe;
        probe.start(paths(),log);
        return probe.channels();
    }
    void connect(const ChannelInfo& selected, unsigned bitrate,std::wstring& log) {
        start(paths(),log);
        mask=0;
        for (const auto& c:channels()) {
            if (selected.index==c.index && selected.serial==c.serial &&
                selected.name==c.name && selected.mask==c.mask) {
                mask=c.mask;
                break;
            }
        }
        if (!mask) throw std::wstring(L"장비 구성이 변경되었습니다. 다시 검색하세요.");
        char app[] = "JX2_CCP";
        Mask permission = mask;
        constexpr unsigned canBus=1, version=3;
        check(openPort(&port,app,mask,&permission,4096,version,canBus),L"xlOpenPort");
        opened = true;
        if (permission!=mask) throw std::wstring(L"채널 초기화 권한 없음");
        check(setRate(port,mask,bitrate),L"xlCanSetChannelBitrate");
        check(activate(port,mask,canBus,0),L"xlActivateChannel");
        active = true;
    }
    void transmit(const uds::Frame& f, bool beginDiagnostic) {
        std::lock_guard<std::mutex> lock(io);
        Event ev{};
        ev.tag=10; // XL_TRANSMIT_MSG
        ev.id=f.id;
        ev.dlc=8;
        std::memcpy(ev.data,f.data.data(),8);
        unsigned count=1;
        if (beginDiagnostic) check(flush(port),L"xlFlushReceiveQueue");
        check(send(port,mask,&count,&ev),L"xlCanTransmit");
        if (count!=1) throw std::wstring(L"송신 대기열 등록 실패");
    }
    bool poll(uds::Frame& out) {
        Event ev{};
        unsigned count=1;
        Status rc;
        {
            std::lock_guard<std::mutex> lock(io);
            rc=receive(port,&count,&ev);
        }
        if (rc==10) { Sleep(1); return false; } // XL_ERR_QUEUE_IS_EMPTY
        check(rc,L"xlReceive");
        if (count!=1 || ev.tag!=1 || ev.id>0x7FF || ev.dlc>8) return false;
        // Reject error, overrun, remote and local transmit events.
        if (ev.flags!=0 || (ev.msgFlags & 0xD3)!=0) return false;
        out={ev.id,ev.dlc};
        std::memcpy(out.data.data(),ev.data,ev.dlc);
        return true;
    }
};
