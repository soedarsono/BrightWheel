// SPDX-License-Identifier: Apache-2.0
#define _UNICODE
#define _WIN32_WINNT 0x0a00
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <ntddvdeo.h>
#include <highlevelmonitorconfigurationapi.h>
#include <cstdlib>
#include <cwchar>
#include <magnification.h>
extern "C" {
BOOL WINAPI MagInitialize();
BOOL WINAPI MagUninitialize();
BOOL WINAPI MagGetFullscreenColorEffect(MAGCOLOREFFECT*);
BOOL WINAPI MagSetFullscreenColorEffect(MAGCOLOREFFECT*);
}
#include <powrprof.h>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cassert>

#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
constexpr auto name=L"BrightWheel";
constexpr auto run=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT trayMsg=WM_APP+12;
const GUID currentBrightness={0x8ffee2c6,0x2d01,0x46be,{0xad,0xb9,0x39,0x8a,0xdd,0xc5,0xb4,0xff}};
HWND owner,pad,meter;
HICON icons[4];
int level=-1,step=5,lastTier=-1;
DWORD taskbar;
bool active=false,menuUp=false,added=false,testing=false;
ULONGLONG readTime=0;
NOTIFYICONDATAW ni={sizeof(ni)};
RECT box;
// The laptop LCD exposes percentage control directly. Only adjust the active power source.
int panel(int target=-1){
 HANDLE f=CreateFileW(L"\\\\.\\LCD",0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
 if(f==INVALID_HANDLE_VALUE)return -1;
 DISPLAY_BRIGHTNESS d={};DWORD n=0;
 int b=-1;
 if(DeviceIoControl(f,IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS,nullptr,0,&d,sizeof d,&n,nullptr)&&n>=sizeof d){
  bool ac=d.ucDisplayPolicy==DISPLAYPOLICY_AC;
  if(d.ucDisplayPolicy!=DISPLAYPOLICY_DC&&!ac){
   SYSTEM_POWER_STATUS s={};ac=GetSystemPowerStatus(&s)&&s.ACLineStatus==1;
  }
  b=ac?d.ucACBrightness:d.ucDCBrightness;
  if(target>=0){
   d.ucDisplayPolicy=ac?DISPLAYPOLICY_AC:DISPLAYPOLICY_DC;
   if(ac)d.ucACBrightness=target;else d.ucDCBrightness=target;
   b=DeviceIoControl(f,IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS,&d,sizeof d,nullptr,0,&n,nullptr)?target:-1;
  }
 }
 CloseHandle(f);return b<=100?b:-1;
}
// Query external displays only on discovery, resume, or a topology change.
// These Windows APIs are optional and only needed while a compatible device is in use.
struct MonitorApi {
 HMODULE module;
 decltype(&GetNumberOfPhysicalMonitorsFromHMONITOR) count;
 decltype(&GetPhysicalMonitorsFromHMONITOR) enumerate;
 decltype(&GetMonitorBrightness) read;
 decltype(&SetMonitorBrightness) write;
 decltype(&DestroyPhysicalMonitor) close;
};
MonitorApi monitorApi={};

template<class Function>
Function systemProc(HMODULE module,const char* name){
 return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module,name)));
}
bool loadMonitorApi(){
 if(monitorApi.module)return true;
 MonitorApi api={};
 api.module=LoadLibraryExW(L"Dxva2.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!api.module)return false;
 api.count=systemProc<decltype(api.count)>(api.module,"GetNumberOfPhysicalMonitorsFromHMONITOR");
 api.enumerate=systemProc<decltype(api.enumerate)>(api.module,"GetPhysicalMonitorsFromHMONITOR");
 api.read=systemProc<decltype(api.read)>(api.module,"GetMonitorBrightness");
 api.write=systemProc<decltype(api.write)>(api.module,"SetMonitorBrightness");
 api.close=systemProc<decltype(api.close)>(api.module,"DestroyPhysicalMonitor");
 if(!api.count||!api.enumerate||!api.read||!api.write||!api.close){FreeLibrary(api.module);return false;}
 monitorApi=api;
 return true;
}
void unloadMonitorApi(){
 if(monitorApi.module)FreeLibrary(monitorApi.module);
 monitorApi={};
}
struct ExternalDisplay {
 HANDLE handle;
 DWORD minimum, maximum, lastValue;
 wchar_t key[128],label[2*PHYSICAL_MONITOR_DESCRIPTION_SIZE+24];
};
ExternalDisplay* externalDisplays=nullptr;
size_t externalCount=0;
int selectedExternal=-1;
bool internalAvailable=false, displaysKnown=false;
constexpr UINT firstExternal=1000;

int brightnessPercent(DWORD minimum,DWORD current,DWORD maximum){
 if(maximum<=minimum || current<minimum || current>maximum)return -1;
 const auto range=static_cast<unsigned long long>(maximum)-minimum;
 return int(((current-minimum)*100ULL+range/2)/range);
}
DWORD brightnessUnits(DWORD minimum,DWORD maximum,int percent){
 return minimum+DWORD(((maximum-minimum)*static_cast<unsigned long long>(std::clamp(percent,0,100))+50)/100);
}
void releaseDisplays(){
 for(size_t i=0;i<externalCount;i++)monitorApi.close(externalDisplays[i].handle);
 free(externalDisplays);
 externalDisplays=nullptr;
 externalCount=0;
 selectedExternal=-1;
 displaysKnown=false;
}
BOOL CALLBACK collectDisplays(HMONITOR monitor,HDC,LPRECT,LPARAM){
 MONITORINFOEXW info={};info.cbSize=sizeof(info);
 DWORD count=0;
 if(!GetMonitorInfoW(monitor,&info) || !monitorApi.count(monitor,&count) || !count || count>256)return TRUE;
 auto* monitors=static_cast<PHYSICAL_MONITOR*>(calloc(count,sizeof(PHYSICAL_MONITOR)));
 if(!monitors)return TRUE;
 if(!monitorApi.enumerate(monitor,count,monitors)){free(monitors);return TRUE;}
 for(DWORD i=0;i<count;i++){
  const auto& physical=monitors[i];
  DWORD low=0,high=0,value=0;
  if(!monitorApi.read(physical.hPhysicalMonitor,&low,&value,&high) || brightnessPercent(low,value,high)<0){
   monitorApi.close(physical.hPhysicalMonitor);
   continue;
  }
  auto* enlarged=static_cast<ExternalDisplay*>(realloc(externalDisplays,(externalCount+1)*sizeof(ExternalDisplay)));
  if(!enlarged){monitorApi.close(physical.hPhysicalMonitor);continue;}
  externalDisplays=enlarged;
  auto& entry=externalDisplays[externalCount++];
  entry={};entry.handle=physical.hPhysicalMonitor;entry.minimum=low;entry.maximum=high;entry.lastValue=value;
  const wchar_t* description=physical.szPhysicalMonitorDescription[0]?physical.szPhysicalMonitorDescription:L"Monitor";
  size_t used=0;
  for(size_t j=0;j<PHYSICAL_MONITOR_DESCRIPTION_SIZE && description[j];j++){
   if(description[j]==L'&')entry.label[used++]=L'&';
   entry.label[used++]=description[j];
  }
  swprintf(entry.label+used,_countof(entry.label)-used,L" (%u)",unsigned(externalCount));
  DISPLAY_DEVICEW device={};device.cb=sizeof(device);
  EnumDisplayDevicesW(info.szDevice,i,&device,EDD_GET_DEVICE_INTERFACE_NAME);
  if(device.DeviceID[0])lstrcpynW(entry.key,device.DeviceID,_countof(entry.key));
  else swprintf(entry.key,_countof(entry.key),L"%ls/%lu",info.szDevice,i);
 }
 free(monitors);
 return TRUE;
}
void discoverDisplays(){
 wchar_t previous[128]={};
 if(selectedExternal>=0)wcscpy(previous,externalDisplays[selectedExternal].key);
 releaseDisplays();
 internalAvailable=panel()>=0;
 if(loadMonitorApi())EnumDisplayMonitors(nullptr,nullptr,collectDisplays,0);
 if(!externalCount)unloadMonitorApi();
 for(size_t i=0;i<externalCount;i++){
  if(wcscmp(externalDisplays[i].key,previous)==0){selectedExternal=int(i);break;}
 }
 if(selectedExternal<0 && !internalAvailable && externalCount)selectedExternal=0;
 displaysKnown=true;
}
int readPanel(){
 if(selectedExternal<0)return internalAvailable?panel():-1;
 auto& display=externalDisplays[selectedExternal];
 DWORD low=0,value=0,high=0;
 if(!monitorApi.read(display.handle,&low,&value,&high))return -1;
 int result=brightnessPercent(low,value,high);
 if(result>=0){display.minimum=low;display.maximum=high;display.lastValue=value;}
 return result;
}
int writePanelValue(int percent){
 if(selectedExternal<0)return internalAvailable?panel(percent):-1;
 auto& display=externalDisplays[selectedExternal];
 DWORD raw=brightnessUnits(display.minimum,display.maximum,percent);
 // A one-percent wheel step must also move panels with coarse hardware levels.
 if(raw==display.lastValue){
  int current=brightnessPercent(display.minimum,raw,display.maximum);
  if(percent>current && raw<display.maximum)++raw;
  if(percent<current && raw>display.minimum)--raw;
 }
 if(!monitorApi.write(display.handle,raw))return -1;
 display.lastValue=raw;
 return brightnessPercent(display.minimum,raw,display.maximum);
}
bool writePanel(int percent){return writePanelValue(percent)>=0;}
constexpr auto prefs=L"Software\\BrightWheel";
bool flux=false,paused=false,initialized=false,ours=false;
MAGCOLOREFFECT applied={};
MAGCOLOREFFECT neutral(){
 MAGCOLOREFFECT a={};for(int i=0;i<5;i++)a.transform[i][i]=1;
 return a;
}
bool equalColor(const MAGCOLOREFFECT& a,const MAGCOLOREFFECT& b){
 return memcmp(&a,&b,sizeof a)==0;
}
// 0 is neutral. Positive values warm the evening, negative values cool the morning.
int strength(int m){
 if(m<270)return 1000;
 if(m<390)return (390-m)*1000/120;
 if(m<420)return -(m-390)*1000/30;
 if(m<480)return -1000;
 if(m<540)return -(540-m)*1000/60;
 if(m<1050)return 0;
 if(m<1140)return (m-1050)*1000/90;
 return 1000;
}
MAGCOLOREFFECT tint(int k){
 auto a=neutral();
 if(k>0){
  a.transform[1][1]-=.17f*k/1000;
  a.transform[2][2]-=.42f*k/1000;
 }else{
  a.transform[0][0]+=.055f*k/1000;
  a.transform[1][1]+=.025f*k/1000;
 }
 return a;
}
struct ColorApi {
 HMODULE module;
 decltype(&MagInitialize) start;
 decltype(&MagUninitialize) stop;
 decltype(&MagGetFullscreenColorEffect) read;
 decltype(&MagSetFullscreenColorEffect) write;
};
ColorApi colorApi={};

bool startColor(){
 if(initialized)return true;
 ColorApi api={};
 api.module=LoadLibraryExW(L"Magnification.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!api.module)return false;
 api.start=systemProc<decltype(api.start)>(api.module,"MagInitialize");
 api.stop=systemProc<decltype(api.stop)>(api.module,"MagUninitialize");
 api.read=systemProc<decltype(api.read)>(api.module,"MagGetFullscreenColorEffect");
 api.write=systemProc<decltype(api.write)>(api.module,"MagSetFullscreenColorEffect");
 if(!api.start||!api.stop||!api.read||!api.write||!api.start()){FreeLibrary(api.module);return false;}
 colorApi=api;initialized=true;
 return true;
}
bool setColor(int k){
 if(!initialized&&!k)return true;
 if(!startColor())return false;
 MAGCOLOREFFECT current={},id=neutral();
 if(!colorApi.read(&current))return false;
 if(!ours||!equalColor(current,applied)){
  ours=false;
  if(!equalColor(current,id))return !k; // another app owns this filter
 }
 auto wanted=tint(k);
 if(!equalColor(current,wanted)){
  if(!colorApi.write(&wanted))return false;
  applied=wanted;ours=k!=0;
  if(!colorApi.read(&current)||!equalColor(current,wanted))return false;
 }
 if(!k)ours=false;
 return true;
}
void endColor(){
 if(initialized){
  setColor(0);
  colorApi.stop();
  FreeLibrary(colorApi.module);
  colorApi={};initialized=false;ours=false;
 }
}
int minuteNow(){
 SYSTEMTIME t;GetLocalTime(&t);return 60*t.wHour+t.wMinute;
}
void schedule(){
 KillTimer(owner,5);
 paused=false;
 if(!flux){endColor();return;}
 int m=minuteNow(),k=strength(m);
 paused=!setColor(k);
 if(!k&&!paused)endColor();
 int delay=1;
 while(delay<30&&strength((m+delay)%1440)==k)++delay;
 SYSTEMTIME t;GetLocalTime(&t);
 SetTimer(owner,5,paused?60000:delay*60000-t.wSecond*1000,nullptr);
}
void toggleFlux(){
 DWORD value=!flux;
 if(RegSetKeyValueW(HKEY_CURRENT_USER,prefs,L"Flux",REG_DWORD,&value,sizeof value)){
  MessageBoxW(owner,L"Could not save Flux mode.",name,MB_OK);return;
 }
 flux=value;schedule();
}
int tier(int b){return b<=0?0:b<=33?1:b<=66?2:3;}
// Supersampled white outline, with a crescent at zero and progressively brighter suns.
HICON sun(int t){
 constexpr int N=32;
 BITMAPINFO info={};info.bmiHeader={sizeof(BITMAPINFOHEADER),N,-N,1,32,BI_RGB};
 DWORD* bits=nullptr;HBITMAP color=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,(void**)&bits,nullptr,0);
 BYTE mb[N*N/8]={};HBITMAP mask=CreateBitmap(N,N,1,1,mb);
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
  int hits=0;
  for(int a=0;a<4;a++)for(int b=0;b<4;b++){
   double x=i+(a+.5)/4-16,y=j+(b+.5)/4-16,d=hypot(x,y);
   bool hit;
   if(!t){double delta=hypot(x-5.8,y+5.8);hit=(d<=12 && delta>=10.6 && (d>9.6||delta<13.0));}
   else{
    double r=t==1?6:7;
    hit=(d<=r && (d>=r-2.25 || t==3 || (t==2 && x<0)));
    double angle=std::remainder(atan2(y,x),3.14159265/4);
    double u=d*cos(angle),v=d*sin(angle);
    double end=t==1?11:t==2?13:14.5;
    hit|=hypot(u-std::clamp(u,r+3.3,end),v)<1.18;
   }
   hits+=hit;
  }
  bits[j*N+i]=(hits*255/16)*0x01010101u;
 }
 ICONINFO ii={TRUE,0,0,mask,color};HICON ic=CreateIconIndirect(&ii);
 DeleteObject(color);DeleteObject(mask);return ic;
}
bool area(RECT &r){
 NOTIFYICONIDENTIFIER id={sizeof(id)};id.hWnd=owner;id.uID=1;
 return SUCCEEDED(Shell_NotifyIconGetRect(&id,&r))&&!IsRectEmpty(&r);
}
void update(int b){
 if(b<0||b>100){
  level=-1;
  if(active)InvalidateRect(meter,nullptr,FALSE);
  return;
 }
 level=b;readTime=GetTickCount64();
 if(b>=0 && tier(b)!=lastTier){
  ni.hIcon=icons[tier(b)];
  if(added && Shell_NotifyIconW(NIM_MODIFY,&ni))lastTier=tier(b);
 }
 if(active)InvalidateRect(meter,nullptr,FALSE);
}
void addTray(){
 ni.hWnd=owner;ni.uID=1;ni.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
 ni.uCallbackMessage=trayMsg;ni.hIcon=icons[tier(level)];ni.szTip[0]=0;
 added=Shell_NotifyIconW(NIM_ADD,&ni);
 if(added){ni.uVersion=NOTIFYICON_VERSION_4;Shell_NotifyIconW(NIM_SETVERSION,&ni);lastTier=tier(level);KillTimer(owner,2);}else SetTimer(owner,2,3000,nullptr);
}
struct Scroll{
 int carry=0,amount=0;ULONGLONG last=0,since=0;
 int apply(int delta,ULONGLONG now,int value){
  if(now-last>430 || delta>0 || value!=0){since=0;amount=0;}
  if(now-last>430 || (carry!=0 && (delta>0)!=(carry>0)))carry=0;
  last=now;
  if(delta<0 && value==0){
   if(!since)since=now;
   amount-=delta;carry=0;
   if(now-since>=1000 && amount>=360){since=0;amount=0;return 101;}
   return 0;
  }
  carry+=delta;int n=carry/120;carry%=120;
  return std::clamp(value+n*step,0,100);
 }
} scroll;

// Tell Windows when the launch/menu resources have gone cold. No idle polling.
void idleLater(){
 if(!testing)SetTimer(owner,6,30000,nullptr);
}
void leave(){
 idleLater();
 active=false;KillTimer(owner,1);ShowWindow(pad,SW_HIDE);ShowWindow(meter,SW_HIDE);scroll={};
}
void hover(){
 POINT p;GetCursorPos(&p);
 if(active||menuUp||!area(box)||!PtInRect(&box,p))return;
 KillTimer(owner,6);active=true;scroll={};
 SetWindowPos(pad,HWND_TOPMOST,box.left,box.top,box.right-box.left,box.bottom-box.top,SWP_NOACTIVATE|SWP_SHOWWINDOW);
 update(readPanel());
 MONITORINFO mi={sizeof(mi)};GetMonitorInfoW(MonitorFromRect(&box,MONITOR_DEFAULTTONEAREST),&mi);
 int dpi=GetDpiForWindow(pad),w=MulDiv(level<0?180:128,dpi,96),h=MulDiv(31,dpi,96);
 int x=std::clamp(int(box.left+box.right-w)/2,int(mi.rcWork.left+8),int(mi.rcWork.right-w-8));
 int y=box.top-h-MulDiv(5,dpi,96);if(y<mi.rcWork.top)y=box.bottom+10;
 HRGN rg=CreateRoundRectRgn(0,0,w+1,h+1,h/4,h/4);
 if(!SetWindowRgn(meter,rg,FALSE))DeleteObject(rg);
 SetWindowPos(meter,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
 TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,pad,0};
 TrackMouseEvent(&track);
 SetTimer(owner,1,360,nullptr);
}
void paint(){
 PAINTSTRUCT ps;HDC out=BeginPaint(meter,&ps);RECT rc;GetClientRect(meter,&rc);
 int w=rc.right,h=rc.bottom;
 HDC dc=CreateCompatibleDC(out);HBITMAP bmp=CreateCompatibleBitmap(out,w,h);
 auto old=SelectObject(dc,bmp);
 SetDCBrushColor(dc,RGB(58,58,58));FillRect(dc,&rc,(HBRUSH)GetStockObject(DC_BRUSH));
 SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(246,246,246));
 HFONT font=CreateFontW(-MulDiv(12,GetDpiForWindow(meter),96),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
 auto prior=SelectObject(dc,font);
 wchar_t label[40]=L"Use display settings";
 if(level>=0)swprintf(label,40,L"Brightness: %d%%",level);
 DrawTextW(dc,label,-1,&rc,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
 SelectObject(dc,prior);DeleteObject(font);BitBlt(out,0,0,w,h,dc,0,0,SRCCOPY);
 SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);EndPaint(meter,&ps);
}
bool starts(){return RegGetValueW(HKEY_CURRENT_USER,run,name,RRF_RT_REG_SZ,nullptr,nullptr,nullptr)==ERROR_SUCCESS;}
void toggle(){
 wchar_t file[MAX_PATH];GetModuleFileNameW(nullptr,file,MAX_PATH);
 wchar_t cmd[MAX_PATH+3];swprintf(cmd,MAX_PATH+3,L"\"%ls\"",file);
 LONG err=starts()?RegDeleteKeyValueW(HKEY_CURRENT_USER,run,name):RegSetKeyValueW(HKEY_CURRENT_USER,run,name,REG_SZ,cmd,DWORD((lstrlenW(cmd)+1)*2));
 if(err)MessageBoxW(owner,L"Couldn't update startup settings.",name,MB_OK);
}
void settings(){leave();ShellExecuteW(nullptr,L"open",L"ms-settings:display",nullptr,nullptr,SW_SHOWNORMAL);}
void power(int item){
 if(testing)return;
 if(item==50){
  if(!SetSuspendState(FALSE,FALSE,FALSE))MessageBoxW(owner,L"Sleep is unavailable.",name,MB_OK);
 }else if(item==52||item==53){
  bool restart=item==52;
  if(MessageBoxW(owner,restart?L"Restart this PC now? Save your work first.":L"Shut down this PC now? Save your work first.",name,MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION|MB_SETFOREGROUND)!=IDYES)return;
  wchar_t file[MAX_PATH];GetSystemDirectoryW(file,MAX_PATH);lstrcatW(file,L"\\shutdown.exe");
  ShellExecuteW(nullptr,L"open",file,restart?L"/r /t 0":L"/s /t 0",nullptr,SW_HIDE);
 }
}
HMENU build(int page){
 HMENU m=CreatePopupMenu();
 auto add=[&](UINT i,const wchar_t* text,UINT flag=0){AppendMenuW(m,MF_STRING|flag,i,text);};
 if(page==0){
  int k=strength(minuteNow());
  add(21,L"Display settings");
  AppendMenuW(m,MF_SEPARATOR,0,nullptr);
  add(0,L"Screen brightness",MF_GRAYED);
  for(int n:{1,2,5,10}){wchar_t label[32];swprintf(label,32,L"%d%% per step",n);add(n,label,n==step?MF_CHECKED:0);}
  AppendMenuW(m,MF_SEPARATOR,0,nullptr);
  add(20,L"Start with Windows",starts()?MF_CHECKED:0);
  add(23,!flux?L"Flux mode":paused?L"Flux mode (paused)":k>0?L"Flux mode (warm)":k<0?L"Flux mode (cool)":L"Flux mode (daylight)",flux?MF_CHECKED:0);
  HMENU displays=CreatePopupMenu();
  if(internalAvailable)AppendMenuW(displays,MF_STRING|(selectedExternal<0?MF_CHECKED:0),24,L"Built-in screen");
  for(size_t i=0;i<externalCount;i++){
   AppendMenuW(displays,MF_STRING|(int(i)==selectedExternal?MF_CHECKED:0),firstExternal+i,externalDisplays[i].label);
  }
  AppendMenuW(displays,MF_STRING,25,L"Detect displays again");
  AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(displays),L"Brightness display");
  add(22,L"Exit");
 }else{
  if(page==1)add(51,L"More\x2026");
  else{add(52,L"Restart\x2026");add(53,L"Shut down\x2026");}
  add(50,L"Sleep");
 }
 return m;
}
void popup(int page){
 if(menuUp)return;
 menuUp=true;leave();RECT r;
 if(page==0 && !displaysKnown){discoverDisplays();update(readPanel());}
 if(!area(r)){POINT p;GetCursorPos(&p);r={p.x,p.y,p.x,p.y};}
 SetForegroundWindow(owner);
 for(;;){
  HMENU m=build(page);
  int item=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_CENTERALIGN|TPM_BOTTOMALIGN|TPM_RIGHTBUTTON,(r.left+r.right)/2,r.top-2,owner,nullptr);
  DestroyMenu(m);
  if(item==51){page=2;continue;}
  if(item>=1&&item<=10){step=item;RegSetKeyValueW(HKEY_CURRENT_USER,L"Software\\BrightWheel",L"Step",REG_DWORD,&step,sizeof(step));}
  else if(item==23)toggleFlux();
  else if(item==20)toggle();
  else if(item==21)settings();
  else if(item==22)PostMessageW(owner,WM_CLOSE,0,0);
  else if(item==25){discoverDisplays();update(readPanel());}
  else if(item==24 || (item>=int(firstExternal) && size_t(item-firstExternal)<externalCount)){
   selectedExternal=item==24?-1:int(item-firstExternal);
   update(readPanel());
  }
  else if(item>=50 && item<=53)power(item);
  break;
 }
 PostMessageW(owner,WM_NULL,0,0);menuUp=false;idleLater();
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 if(h==meter && msg==WM_PAINT){paint();return 0;}
 if(h==pad){
  if(msg==WM_MOUSELEAVE && active){POINT pt;GetCursorPos(&pt);if(!PtInRect(&box,pt))leave();return 0;}
  if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
  if(msg==WM_RBUTTONUP){popup(0);return 0;}
  if(msg==WM_LBUTTONUP){settings();return 0;}
  if(msg==WM_MOUSEWHEEL && active){
   POINT p;GetCursorPos(&p);
   if(!testing&&!PtInRect(&box,p))return 0;
   auto now=GetTickCount64();
   if(level<0||now-readTime>3000)update(readPanel());
   if(level<0)return 0;
   int b=scroll.apply(GET_WHEEL_DELTA_WPARAM(wp),now,level);
   if(b==101){if(readPanel()==0)popup(1);return 0;}
   if(b!=level){
    int applied=writePanelValue(b);
    update(applied);
    if(applied<0)SetTimer(owner,3,350,nullptr);
   }
   return 0;
  }
 }
 if(h==owner){
  if(msg==trayMsg){
   lp=LOWORD(lp);
   if(lp==WM_MOUSEMOVE||lp==NIN_POPUPOPEN)hover();
   if(lp==WM_LBUTTONUP)settings();
   if(lp==WM_RBUTTONUP||lp==WM_CONTEXTMENU||lp==NIN_KEYSELECT)popup(0);
   return 0;
  }
  if(msg==taskbar && taskbar){leave();addTray();return 0;}
  if(msg==WM_TIMER){
   if(wp==2)addTray();
   if(wp==1&&active){
    POINT p;GetCursorPos(&p);RECT r;
    if(!PtInRect(&box,p)||!area(r)||!EqualRect(&box,&r)||WindowFromPoint(p)!=pad)leave();

   }
   if(wp==3 && !menuUp){
    KillTimer(owner,3);leave();discoverDisplays();schedule();update(readPanel());idleLater();
   }
   if(wp==5)schedule();
   if(wp==6){
    KillTimer(owner,6);
    if(!active&&!menuUp){
     HEAP_OPTIMIZE_RESOURCES_INFORMATION hints={HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION,0};
     HeapSetInformation(nullptr,HeapOptimizeResources,&hints,sizeof(hints));
     SetProcessWorkingSetSize(GetCurrentProcess(),SIZE_T(-1),SIZE_T(-1));
    }
   }
   return 0;
  }
  if(msg==WM_POWERBROADCAST){
   if(wp==PBT_POWERSETTINGCHANGE && lp){
    auto note=(POWERBROADCAST_SETTING*)lp;
    if(note->PowerSetting==currentBrightness && note->DataLength>=1){
     int value=note->Data[0];
     if(internalAvailable && selectedExternal<0 && (!active || GetTickCount64()-scroll.last>500))update(value);
    }
   }
   if(wp==PBT_APMRESUMEAUTOMATIC){SetTimer(owner,3,500,nullptr);}
   return TRUE;
  }
  if(msg==WM_TIMECHANGE){schedule();return 0;}
  if(msg==WM_DISPLAYCHANGE){leave();SetTimer(owner,3,900,nullptr);}
  if(msg==WM_CLOSE||msg==WM_ENDSESSION){if(msg==WM_CLOSE||wp){endColor();PostQuitMessage(0);}return 0;}
 }
 return DefWindowProcW(h,msg,wp,lp);
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR cmd,int){
 if(wcscmp(cmd,L"--displays")==0){
  discoverDisplays();
  printf("Built-in brightness: %s\n",internalAvailable?"available":"unavailable");
  printf("Physical displays exposing DDC/CI brightness: %zu\n",externalCount);
  for(size_t i=0;i<externalCount;i++){
   const auto& display=externalDisplays[i];
   printf("Display %zu: range %lu..%lu, current %lu\n",i+1,display.minimum,display.maximum,display.lastValue);
  }
  releaseDisplays();unloadMonitorApi();return 0;
 }
 testing=wcscmp(cmd,L"--test")==0;
 ImmDisableIME(-1);
 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
 HANDLE singleton=CreateMutexW(nullptr,FALSE,testing?L"Local\\BWTestWindow":L"Local\\BrightWheelDesktop");
 if(GetLastError()==ERROR_ALREADY_EXISTS)return 0;
 WNDCLASSW wc={};wc.hInstance=instance;wc.lpfnWndProc=proc;wc.lpszClassName=L"BrightWheelNative";
 wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 auto make=[&](DWORD ex,const wchar_t* title){return CreateWindowExW(WS_EX_TOOLWINDOW|ex,wc.lpszClassName,title,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);};
 owner=make(0,name);pad=make(WS_EX_NOACTIVATE|WS_EX_LAYERED,L"Brightness Input");meter=make(WS_EX_NOACTIVATE,L"Brightness Level");
 SetLayeredWindowAttributes(pad,0,2,LWA_ALPHA);
 for(int i=0;i<4;i++)icons[i]=sun(i);
 DWORD n=sizeof(step),pref=5;
 if(!RegGetValueW(HKEY_CURRENT_USER,L"Software\\BrightWheel",L"Step",RRF_RT_REG_DWORD,nullptr,&pref,&n)&&(pref==1||pref==2||pref==5||pref==10))step=pref;
 taskbar=RegisterWindowMessageW(L"TaskbarCreated");
 internalAvailable=panel()>=0;
 if(!internalAvailable)discoverDisplays();
 update(readPanel());
 int code=0;
 if(testing){
  int orig=level;step=5;
  if(orig<0)return 4;
  active=true;int direction=orig>94?-1:1;
  SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,120*direction),0);Sleep(300);int after=readPanel();
  for(int i=0;i<4;i++)SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(MK_CONTROL,-30*direction),0);
  Sleep(300);int restored=readPanel();if(restored!=orig)writePanel(orig);
  Scroll s;bool ok=s.apply(-120,100,5)==0;
  for(int i=0;i<5;i++)ok&=s.apply(-120,200+i*200,0)==0;
  ok&=s.apply(-120,1200,0)==101;
  ok&=s.apply(-120,2400,0)==0 && s.apply(-120,3600,0)==0;
  HMENU m=build(1),m2=build(2);
  ok&=GetMenuItemCount(m)==2&&GetMenuItemID(m,0)==51&&GetMenuItemID(m,1)==50&&GetMenuItemCount(m2)==3&&GetMenuItemID(m2,0)==52&&GetMenuItemID(m2,1)==53&&GetMenuItemID(m2,2)==50;
  DestroyMenu(m);DestroyMenu(m2);
  for(auto ic:icons)ok&=ic!=nullptr;
  ok&=tier(0)==0&&tier(1)==1&&tier(33)==1&&tier(34)==2&&tier(66)==2&&tier(67)==3&&tier(100)==3;
  update(-1);ok&=level==-1;update(orig);
  ok&=brightnessPercent(20,70,120)==50 && brightnessUnits(20,120,50)==70;
  ok&=brightnessPercent(0,0,0)==-1 && brightnessPercent(10,9,20)==-1;
  ok&=brightnessPercent(1,0xffffffff,0xffffffff)==100;
  ok&=brightnessUnits(1,0xffffffff,100)==0xffffffff;
  ok&=brightnessUnits(5,25,0)==5 && brightnessUnits(5,25,100)==25;
  for(int i=0;i<4;i++){

   SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,120*direction),0);
   ok&=level==orig+direction*5;
   SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,-120*direction),0);
   ok&=level==orig;
  }
  Sleep(250);
  if(readPanel()!=orig){writePanel(orig);ok=false;}
  ok&=strength(269)==1000&&strength(270)==1000&&strength(330)==500&&strength(360)==250&&strength(389)==8&&strength(390)==0&&strength(420)==-1000&&strength(540)==0&&strength(1050)==0&&strength(1095)==500&&strength(1140)==1000;
  for(int i=0;i<1440;i++)ok&=abs(strength(i)-strength((i+1)%1440))<=34;
  flux=true;
  HMENU menu=build(0);ok&=GetMenuItemID(menu,0)==21&&GetMenuItemID(menu,8)==20&&GetMenuItemID(menu,9)==23&&GetSubMenu(menu,10)!=nullptr&&GetMenuItemID(menu,11)==22&&(GetMenuState(menu,23,MF_BYCOMMAND)&MF_CHECKED);DestroyMenu(menu);
  bool warm=setColor(1000),cool=setColor(-1000),normal=setColor(0);
  MAGCOLOREFFECT check={};normal=normal&&colorApi.read(&check)&&equalColor(check,neutral());
  printf("warm %d cool %d normal %d\n",warm,cool,normal);
  endColor();ok&=warm&&cool&&normal;
  if(!ok||after!=orig+direction*5||restored!=orig)code=5;
  printf("Panel %d -> %d -> %d; gesture timing, icons and power menu %s\n",orig,after,restored,ok?"OK":"failed");
 }else{
  auto notify=RegisterPowerSettingNotification(owner,&currentBrightness,DEVICE_NOTIFY_WINDOW_HANDLE);
  DWORD flag=0; n=sizeof flag;
  flux=RegGetValueW(HKEY_CURRENT_USER,prefs,L"Flux",RRF_RT_REG_DWORD,nullptr,&flag,&n)==ERROR_SUCCESS&&flag==1;
  addTray();schedule();SetTimer(owner,6,8000,nullptr);
  RECT r={};area(r);
  wchar_t title[128];swprintf(title,128,L"BrightWheel | %d%% | tray %ld,%ld %ldx%ld",level,r.left,r.top,r.right-r.left,r.bottom-r.top);SetWindowTextW(owner,title);
  MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
  if(notify)UnregisterPowerSettingNotification(notify);
  Shell_NotifyIconW(NIM_DELETE,&ni);
 }
 DestroyWindow(pad);DestroyWindow(meter);DestroyWindow(owner);
 for(auto ic:icons)DestroyIcon(ic);
 releaseDisplays();unloadMonitorApi();CloseHandle(singleton);return code;
}
