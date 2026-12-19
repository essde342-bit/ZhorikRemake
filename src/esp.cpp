#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <tlhelp32.h>
#include <cstdint>
#include <vector>
#include <mutex>
#include <thread>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <cstdio>

namespace {
constexpr uintptr_t O_ENTITY_LIST=40977840, O_LOCAL_PAWN=39185080, O_VIEW_MATRIX=39207888;
constexpr uintptr_t C_HEALTH=844, C_TEAM=999, C_LIFE=852, C_SCENE=816, C_ORIGIN=200;
constexpr uintptr_t CTRL_PAWN=2348, CTRL_NAME=1788;
struct Vec3 { float x,y,z; };
struct Box { float x,y,w,h; int hp; char name[64]; };
std::atomic_bool running{false}, espOn{true}, menuOn{false};
std::mutex boxesMutex;
std::vector<Box> boxes;
std::thread worker;
HANDLE processHandle{};
DWORD gamePid{};
HWND overlay{}, gameWindow{};

template<class T> T readOr(uintptr_t a,T fallback={}) {
    T v{}; SIZE_T n=0;
    if(!processHandle || !ReadProcessMemory(processHandle,(LPCVOID)a,&v,sizeof(T),&n) || n!=sizeof(T)) return fallback;
    return v;
}
uintptr_t moduleBase(DWORD pid,const wchar_t* name) {
    HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
    if(s==INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W m{sizeof(m)}; uintptr_t base=0;
    if(Module32FirstW(s,&m)) do { if(!_wcsicmp(m.szModule,name)){base=(uintptr_t)m.modBaseAddr;break;} } while(Module32NextW(s,&m));
    CloseHandle(s); return base;
}
BOOL CALLBACK findWindow(HWND h,LPARAM) {
    DWORD p=0; GetWindowThreadProcessId(h,&p);
    if(p==gamePid && IsWindowVisible(h) && !GetWindow(h,GW_OWNER)){gameWindow=h;return FALSE;}
    return TRUE;
}
bool attach(uintptr_t& client) {
    HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(s==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{sizeof(e)};
    if(Process32FirstW(s,&e)) do { if(!_wcsicmp(e.szExeFile,L"cs2.exe")){gamePid=e.th32ProcessID;break;} } while(Process32NextW(s,&e));
    CloseHandle(s); if(!gamePid) return false;
    processHandle=OpenProcess(PROCESS_VM_READ|PROCESS_QUERY_INFORMATION,FALSE,gamePid);
    if(!processHandle) return false;
    client=moduleBase(gamePid,L"client.dll"); EnumWindows(findWindow,0);
    return client && gameWindow;
}
uintptr_t entityAt(uintptr_t list,int i) {
    uintptr_t chunk=readOr<uintptr_t>(list+0x10+8*(i>>9));
    return chunk?readOr<uintptr_t>(chunk+0x78*(i&0x1ff)):0;
}
bool project(const float m[16],Vec3 p,float sw,float sh,POINT& out) {
    float x=p.x*m[0]+p.y*m[1]+p.z*m[2]+m[3];
    float y=p.x*m[4]+p.y*m[5]+p.z*m[6]+m[7];
    float w=p.x*m[12]+p.y*m[13]+p.z*m[14]+m[15];
    if(w<0.01f) return false;
    out.x=LONG(sw*.5f*(1.f+x/w)); out.y=LONG(sh*.5f*(1.f-y/w)); return true;
}
void collect(uintptr_t client,int width,int height) {
    std::vector<Box> next;
    uintptr_t list=readOr<uintptr_t>(client+O_ENTITY_LIST), local=readOr<uintptr_t>(client+O_LOCAL_PAWN);
    float m[16]{}; SIZE_T n=0;
    if(!list||!local||!ReadProcessMemory(processHandle,(LPCVOID)(client+O_VIEW_MATRIX),m,sizeof(m),&n)||n!=sizeof(m)){
        std::lock_guard<std::mutex> l(boxesMutex); boxes.clear(); return;
    }
    int myTeam=readOr<int>(local+C_TEAM,-1);
    for(int i=1;i<=64;i++){
        uintptr_t ctl=entityAt(list,i); if(!ctl) continue;
        uint32_t handle=readOr<uint32_t>(ctl+CTRL_PAWN,0);
        int idx=int(handle&0x7fff); if(!idx) continue;
        uintptr_t pawn=entityAt(list,idx); if(!pawn||pawn==local) continue;
        int hp=readOr<int>(pawn+C_HEALTH,0), team=readOr<int>(pawn+C_TEAM,-1);
        uint8_t life=readOr<uint8_t>(pawn+C_LIFE,1);
        if(hp<=0||hp>100||life!=0||team==myTeam) continue;
        uintptr_t scene=readOr<uintptr_t>(pawn+C_SCENE); if(!scene) continue;
        Vec3 pos=readOr<Vec3>(scene+C_ORIGIN); POINT feet{},head{};
        if(!project(m,pos,(float)width,(float)height,feet)) continue;
        pos.z+=72.f; if(!project(m,pos,(float)width,(float)height,head)) continue;
        float bh=(float)(feet.y-head.y); if(bh<4||bh>height*.9f) continue;
        Box b{}; b.h=bh; b.w=bh*.42f; b.x=head.x-b.w*.5f; b.y=head.y; b.hp=hp;
        char nm[64]{}; SIZE_T got=0;
        ReadProcessMemory(processHandle,(LPCVOID)(ctl+CTRL_NAME),nm,63,&got);
        strncpy_s(b.name,nm,_TRUNCATE); next.push_back(b);
    }
    std::lock_guard<std::mutex> l(boxesMutex); boxes.swap(next);
}
LRESULT CALLBACK wndProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_LBUTTONDOWN && menuOn.load() && GET_X_LPARAM(lp)>=18 && GET_X_LPARAM(lp)<=250 && GET_Y_LPARAM(lp)>=52 && GET_Y_LPARAM(lp)<=82){espOn=!espOn.load();return 0;}
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(h,&ps); RECT r{}; GetClientRect(h,&r);
        HBRUSH black=CreateSolidBrush(RGB(0,0,0)); FillRect(dc,&r,black); DeleteObject(black); SetBkMode(dc,TRANSPARENT);
        if(espOn.load()){
            HPEN pen=CreatePen(PS_SOLID,2,RGB(70,235,140)); HGDIOBJ old=SelectObject(dc,pen);
            std::lock_guard<std::mutex> l(boxesMutex);
            for(const auto& b:boxes){
                Rectangle(dc,(int)b.x,(int)b.y,(int)(b.x+b.w),(int)(b.y+b.h));
                SetTextColor(dc,RGB(255,255,255)); TextOutA(dc,(int)b.x,std::max(0,(int)b.y-16),b.name,(int)strlen(b.name));
                char hp[16]{}; sprintf_s(hp,"%d HP",b.hp); TextOutA(dc,(int)b.x,(int)(b.y+b.h+2),hp,(int)strlen(hp));
            }
            SelectObject(dc,old); DeleteObject(pen);
        }
        if(menuOn.load()){
            RECT p{12,12,270,112}; HBRUSH bg=CreateSolidBrush(RGB(24,27,34)); FillRect(dc,&p,bg); DeleteObject(bg);
            SetTextColor(dc,RGB(245,245,245)); TextOutA(dc,26,22,"Zhorik ESP",10);
            SetTextColor(dc,espOn.load()?RGB(90,240,150):RGB(240,110,110));
            const char* t=espOn.load()?"[X] ESP enabled":"[ ] ESP disabled"; TextOutA(dc,26,58,t,(int)strlen(t));
            SetTextColor(dc,RGB(160,170,185)); TextOutA(dc,26,88,"Right Shift: menu | END: exit",28);
        }
        EndPaint(h,&ps); return 0;
    }
    if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(h,msg,wp,lp);
}
void run(){
    uintptr_t client=0; while(running&&!attach(client)) Sleep(1000); if(!running)return;
    WNDCLASSW wc{}; wc.lpfnWndProc=wndProc; wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"ZhorikESPOverlay";
    RegisterClassW(&wc);
    overlay=CreateWindowExW(WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,800,600,nullptr,nullptr,wc.hInstance,nullptr);
    if(!overlay){running=false;return;}
    SetLayeredWindowAttributes(overlay,RGB(0,0,0),0,LWA_COLORKEY); ShowWindow(overlay,SW_SHOW);
    while(running&&IsWindow(gameWindow)){
        if(GetAsyncKeyState(VK_RSHIFT)&1) menuOn=!menuOn.load();
        LONG style=WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TOOLWINDOW|(menuOn.load()?0:WS_EX_TRANSPARENT);
        SetWindowLongW(overlay,GWL_EXSTYLE,style);
        RECT r{}; GetClientRect(gameWindow,&r); POINT pt{0,0}; ClientToScreen(gameWindow,&pt);
        int w=r.right-r.left,h=r.bottom-r.top; SetWindowPos(overlay,HWND_TOPMOST,pt.x,pt.y,w,h,SWP_NOACTIVATE);
        if(GetForegroundWindow()==gameWindow&&w>0&&h>0) collect(client,w,h);
        else {std::lock_guard<std::mutex> l(boxesMutex);boxes.clear();}
        InvalidateRect(overlay,nullptr,FALSE);
        MSG msg; while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(16);
    }
    if(overlay)DestroyWindow(overlay); overlay=nullptr;
    if(processHandle)CloseHandle(processHandle); processHandle=nullptr; running=false;
}
}
extern "C" __declspec(dllexport) BOOL WINAPI StartZhorikESP(){if(running.exchange(true))return TRUE;worker=std::thread(run);return TRUE;}
extern "C" __declspec(dllexport) void WINAPI StopZhorikESP(){running=false;if(worker.joinable())worker.join();}
