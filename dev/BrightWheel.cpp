// SPDX-License-Identifier: Apache-2.0
#define _UNICODE
#define _WIN32_WINNT 0x0a00
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <ntddvdeo.h>
#include <highlevelmonitorconfigurationapi.h>
#include <magnification.h>
extern "C" {
BOOL WINAPI MagInitialize();
BOOL WINAPI MagUninitialize();
BOOL WINAPI MagGetFullscreenColorEffect(MAGCOLOREFFECT*);
BOOL WINAPI MagSetFullscreenColorEffect(MAGCOLOREFFECT*);
}
#include <powrprof.h>
#include "text.h"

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
#include "registry.h"
#include "monitor-worker.h"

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
 return minimum+DWORD(((maximum-minimum)*static_cast<unsigned long long>(clamp(percent,0,100))+50)/100);
}
MonitorWorker monitorWorker;
bool displayWritePending=false;
void retireDisplayWrites(){
 monitorWorker.retire();
 displayWritePending=false;
}
void releaseDisplays(){
 retireDisplayWrites();
 for(size_t i=0;i<externalCount;i++)monitorApi.close(externalDisplays[i].handle);
 if(externalDisplays)HeapFree(GetProcessHeap(),0,externalDisplays);
 externalDisplays=nullptr;
 externalCount=0;
 selectedExternal=-1;
 displaysKnown=false;
}
BOOL CALLBACK collectDisplays(HMONITOR monitor,HDC,LPRECT,LPARAM){
 MONITORINFOEXW info={};info.cbSize=sizeof(info);
 DWORD count=0;
 if(!GetMonitorInfoW(monitor,&info) || !monitorApi.count(monitor,&count) || !count || count>256)return TRUE;
 auto* monitors=static_cast<PHYSICAL_MONITOR*>(HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,count*sizeof(PHYSICAL_MONITOR)));
 if(!monitors)return TRUE;
 if(!monitorApi.enumerate(monitor,count,monitors)){HeapFree(GetProcessHeap(),0,monitors);return TRUE;}
 for(DWORD i=0;i<count;i++){
  const auto& physical=monitors[i];
  DWORD low=0,high=0,value=0;
  if(!monitorApi.read(physical.hPhysicalMonitor,&low,&value,&high) || brightnessPercent(low,value,high)<0){
   monitorApi.close(physical.hPhysicalMonitor);
   continue;
  }
  const size_t bytes=(externalCount+1)*sizeof(ExternalDisplay);
  auto heap=GetProcessHeap();
  auto* enlarged=static_cast<ExternalDisplay*>(externalDisplays
      ? HeapReAlloc(heap,0,externalDisplays,bytes) : HeapAlloc(heap,0,bytes));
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
  Text(entry.label+used,_countof(entry.label)-used).append(L" (").number(externalCount).character(L')');
  DISPLAY_DEVICEW device={};device.cb=sizeof(device);
  EnumDisplayDevicesW(info.szDevice,i,&device,EDD_GET_DEVICE_INTERFACE_NAME);
  if(device.DeviceID[0])lstrcpynW(entry.key,device.DeviceID,_countof(entry.key));
  else Text(entry.key).append(info.szDevice).character(L'/').number(i);
 }
 HeapFree(GetProcessHeap(),0,monitors);
 return TRUE;
}
void discoverDisplays(){
 wchar_t previous[128]={};
 if(selectedExternal>=0)Text(previous).append(externalDisplays[selectedExternal].key);
 releaseDisplays();
 internalAvailable=panel()>=0;
 if(loadMonitorApi())EnumDisplayMonitors(nullptr,nullptr,collectDisplays,0);
 if(!externalCount)unloadMonitorApi();
 for(size_t i=0;i<externalCount;i++){
  if(sameText(externalDisplays[i].key,previous)){selectedExternal=int(i);break;}
 }
 if(selectedExternal<0 && !internalAvailable && externalCount)selectedExternal=0;
 displaysKnown=true;
}
int readPanel(){
 if(selectedExternal<0)return internalAvailable?panel():-1;
 auto& display=externalDisplays[selectedExternal];
 if(displayWritePending)return brightnessPercent(display.minimum,display.lastValue,display.maximum);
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
 // The diagnostic harness sends synchronous input without a message loop.
 if(testing){
  if(!monitorApi.write(display.handle,raw))return -1;
 }else{
  displayWritePending=monitorWorker.submit(owner,display.handle,monitorApi.write,raw);
  if(!displayWritePending)return -1;
 }
 display.lastValue=raw;
 return brightnessPercent(display.minimum,raw,display.maximum);
}
bool writePanel(int percent){return writePanelValue(percent)>=0;}
bool powerMenuReady(){return !displayWritePending && readPanel()==0;}
constexpr auto prefs=L"Software\\BrightWheel";
bool flux=false,paused=false,initialized=false,ours=false;
MAGCOLOREFFECT applied={};
MAGCOLOREFFECT neutral(){
 MAGCOLOREFFECT a={};for(int i=0;i<5;i++)a.transform[i][i]=1;
 return a;
}
bool equalColor(const MAGCOLOREFFECT& a,const MAGCOLOREFFECT& b){
 for(unsigned row=0;row<5;++row)
  for(unsigned col=0;col<5;++col)
   if(a.transform[row][col]!=b.transform[row][col])return false;
 return true;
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
 if(Registry().write(prefs,L"Flux",REG_DWORD,&value,sizeof value)){
  MessageBoxW(owner,L"Could not save Flux mode.",name,MB_OK);return;
 }
 flux=value;schedule();
}
int tier(int b){return b<=0?0:b<=33?1:b<=66?2:3;}
// Supersampled white outline, with a crescent at zero and progressively brighter suns.
HICON sun(int t){
 return (HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(100+t),IMAGE_ICON,32,32,0);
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
   if(now-since>=500 && amount>=180){since=0;amount=0;return 101;}
   return 0;
  }
  carry+=delta;int n=carry/120;carry%=120;
  return clamp(value+n*step,0,100);
 }
} scroll;
// After a downward wheel dismisses the menu, wait for that gesture to end.
ULONGLONG lastDismissWheel=0;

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
 int x=clamp(int(box.left+box.right-w)/2,int(mi.rcWork.left+8),int(mi.rcWork.right-w-8));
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
 if(level>=0)Text(label).append(L"Brightness: ").integer(level).character(L'%');
 DrawTextW(dc,label,-1,&rc,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
 SelectObject(dc,prior);DeleteObject(font);BitBlt(out,0,0,w,h,dc,0,0,SRCCOPY);
 SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);EndPaint(meter,&ps);
}
bool starts(){return Registry().read(run,name,RRF_RT_REG_SZ,nullptr,nullptr)==ERROR_SUCCESS;}
void toggle(){
 wchar_t file[MAX_PATH];
 const DWORD length=GetModuleFileNameW(nullptr,file,_countof(file));
 if(!length||length>=_countof(file)){MessageBoxW(owner,L"Could not read the startup path.",name,MB_OK);return;}
 wchar_t cmd[MAX_PATH+3];Text(cmd).character(L'"').append(file).character(L'"');
 Registry registry;
 LONG err=starts()?registry.remove(run,name):registry.write(run,name,REG_SZ,cmd,DWORD((length+3)*sizeof(wchar_t)));
 if(err)MessageBoxW(owner,L"Couldn't update startup settings.",name,MB_OK);
}
void settings(){leave();ShellExecuteW(nullptr,L"open",L"ms-settings:display",nullptr,nullptr,SW_SHOWNORMAL);}
void power(int item){
 if(testing)return;
 if(item==50){
  auto lib=LoadLibraryExW(L"PowrProf.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  auto suspend=lib?systemProc<decltype(&SetSuspendState)>(lib,"SetSuspendState"):nullptr;
  bool slept=suspend&&suspend(FALSE,FALSE,FALSE);
  if(lib)FreeLibrary(lib);
  if(!slept)MessageBoxW(owner,L"Sleep is unavailable.",name,MB_OK);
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
  add(22,L"Turn OFF BrightWheel");
  add(21,L"Display settings");
  HMENU displays=CreatePopupMenu();
  if(internalAvailable)AppendMenuW(displays,MF_STRING|(selectedExternal<0?MF_CHECKED:0),24,L"Built-in screen");
  for(size_t i=0;i<externalCount;i++){
   AppendMenuW(displays,MF_STRING|(int(i)==selectedExternal?MF_CHECKED:0),firstExternal+i,externalDisplays[i].label);
  }
  AppendMenuW(displays,MF_STRING,25,L"Detect displays again");
  AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(displays),L"Brightness display");
  AppendMenuW(m,MF_SEPARATOR,0,nullptr);
  add(0,L"Screen brightness",MF_GRAYED);
  constexpr int steps[]={1,2,5,10};
  for(int n:steps){wchar_t label[32];Text(label).integer(n).append(L"% per step");add(n,label,n==step?MF_CHECKED:0);}
  AppendMenuW(m,MF_SEPARATOR,0,nullptr);
  add(20,L"Start with Windows",starts()?MF_CHECKED:0);
  add(23,!flux?L"Flux mode":paused?L"Flux mode (paused)":k>0?L"Flux mode (warm)":k<0?L"Flux mode (cool)":L"Flux mode (daylight)",flux?MF_CHECKED:0);
 }else{
  if(page==1)add(51,L"More\x2026");
  else{add(52,L"Restart\x2026");add(53,L"Shut down\x2026");}
  add(50,L"Sleep");
 }
 return m;
}
// TrackPopupMenuEx runs a nested message loop. Watch its input only while open.
HMENU trackedMenu=nullptr;
RECT trayAnchor={};
ULONGLONG powerDeadline=0, outsideSince=0;
int resumeWheel=0;
bool overMenu(POINT p);
bool wasOnIcon=false;
bool keepPowerMenu(WPARAM message,int delta){
 return powerDeadline && (message==WM_MOUSEHWHEEL || (message==WM_MOUSEWHEEL && delta<=0));
}
LRESULT CALLBACK trayWheel(int code,WPARAM msg,LPARAM data){
 if(code==HC_ACTION && trackedMenu && (msg==WM_MOUSEWHEEL || msg==WM_MOUSEHWHEEL)){
  const auto& mouse=*reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
  bool onIcon=PtInRect(&trayAnchor,mouse.pt) && !overMenu(mouse.pt);
  if(onIcon || overMenu(mouse.pt)){
   int delta=static_cast<short>(HIWORD(mouse.mouseData));
   if(keepPowerMenu(msg,delta))return 1;
   if(onIcon && msg==WM_MOUSEWHEEL)resumeWheel=delta;
   EndMenu();
   return 1;
  }
 }
 return CallNextHookEx(nullptr,code,msg,data);
}
bool overMenu(POINT p){
 HWND h=WindowFromPoint(p);
 if(!h || GetWindowThreadProcessId(h,nullptr)!=GetCurrentThreadId())return false;
 wchar_t cls[16]={};
 GetClassNameW(h,cls,16);
 return sameText(cls,L"#32768"); // Includes the open display-picker submenu.
}
void CALLBACK checkMenu(HWND,UINT,UINT_PTR,DWORD){
 if(!trackedMenu)return;
 POINT p={};bool havePoint=GetCursorPos(&p)!=FALSE;
 bool onMenu=havePoint && overMenu(p);
 bool onIcon=havePoint && !onMenu && PtInRect(&trayAnchor,p);
 if(onIcon && !wasOnIcon){EndMenu();return;}
 wasOnIcon=onIcon;
 auto now=GetTickCount64();
 if(powerDeadline){
  if(now<powerDeadline && havePoint && (onIcon||onMenu))return;
 }else{
  if(onMenu){outsideSince=0;return;}
  if(!outsideSince)outsideSince=now;
  if(now-outsideSince<2500)return;
 }
 EndMenu();
}
LRESULT CALLBACK filterMenuInput(int code,WPARAM wp,LPARAM lp){
 if(code==MSGF_MENU && trackedMenu){
  auto& msg=*reinterpret_cast<MSG*>(lp);
  if(msg.message==WM_RBUTTONDOWN)return 1;
  if(msg.message==WM_RBUTTONUP || msg.message==WM_MOUSEWHEEL || msg.message==WM_MOUSEHWHEEL){
   int delta=GET_WHEEL_DELTA_WPARAM(msg.wParam);
   if(keepPowerMenu(msg.message,delta))return 1;
   if(powerDeadline && msg.message==WM_MOUSEWHEEL)resumeWheel=delta;
   EndMenu();return 1;
  }
  if(msg.message==WM_KEYDOWN)outsideSince=0;
 }
 return CallNextHookEx(nullptr,code,wp,lp);
}
void popup(int page){
 if(menuUp)return;
 menuUp=true;leave();RECT r;
 if(page==0 && !displaysKnown){discoverDisplays();update(readPanel());}
 if(!area(r)){POINT p;GetCursorPos(&p);r={p.x,p.y,p.x,p.y};}
 SetForegroundWindow(owner);
 for(;;){
  HMENU m=build(page);
  trackedMenu=m;resumeWheel=0;outsideSince=0;
  trayAnchor=r;InflateRect(&trayAnchor,5,5);
  powerDeadline=page?GetTickCount64()+5000:0;
  HHOOK filter=SetWindowsHookExW(WH_MSGFILTER,filterMenuInput,nullptr,GetCurrentThreadId());
  POINT initial={};wasOnIcon=GetCursorPos(&initial) && PtInRect(&trayAnchor,initial);
  HHOOK wheel=SetWindowsHookExW(WH_MOUSE_LL,trayWheel,GetModuleHandleW(nullptr),0);
  int item=0;
  if(filter && SetTimer(owner,7,100,checkMenu)){
   item=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_CENTERALIGN|TPM_BOTTOMALIGN,(r.left+r.right)/2,r.top-2,owner,nullptr);
   KillTimer(owner,7);
  }
  if(wheel)UnhookWindowsHookEx(wheel);
  trackedMenu=nullptr;
  if(filter)UnhookWindowsHookEx(filter);
  DestroyMenu(m);
  if(item==51){page=2;continue;}
  if(item>=1&&item<=10){
   DWORD value=DWORD(item);
   if(Registry().write(prefs,L"Step",REG_DWORD,&value,sizeof(value))==ERROR_SUCCESS)step=item;
   else MessageBoxW(owner,L"Could not save the brightness step.",name,MB_OK);
  }
  else if(item==23)toggleFlux();
  else if(item==20)toggle();
  else if(item==21)settings();
  else if(item==22)PostMessageW(owner,WM_CLOSE,0,0);
  else if(item==25){discoverDisplays();update(readPanel());}
  else if(item==24 || (item>=int(firstExternal) && size_t(item-firstExternal)<externalCount)){
   retireDisplayWrites();
   selectedExternal=item==24?-1:int(item-firstExternal);
   update(readPanel());
  }
  else if(item>=50 && item<=53)power(item);
  break;
 }
 PostMessageW(owner,WM_NULL,0,0);menuUp=false;idleLater();
 if(resumeWheel){
  int delta=resumeWheel;resumeWheel=0;
  if(delta<0)lastDismissWheel=GetTickCount64();
  hover();
  if(active && (delta>0||level>0))SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,delta),0);
 }
}
bool sameGuid(const GUID& a,const GUID& b){
 if(a.Data1!=b.Data1||a.Data2!=b.Data2||a.Data3!=b.Data3)return false;
 for(unsigned i=0;i<8;++i)if(a.Data4[i]!=b.Data4[i])return false;
 return true;
}
void releaseUnusedHeapPages(){
 HEAP_OPTIMIZE_RESOURCES_INFORMATION hints={HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION,0};
 HeapSetInformation(nullptr,HeapOptimizeResources,&hints,sizeof(hints));
}
void finishDisplayWrite(){
 MonitorWorker::Result result{};
 if(!displayWritePending||!monitorWorker.pollResult(result))return;
 displayWritePending=false;
 auto& display=externalDisplays[selectedExternal];
 if(result.applied){
  display.lastValue=result.value;
  update(brightnessPercent(display.minimum,result.value,display.maximum));
 }else{
  int actual=readPanel();
  update(actual);
  if(actual<0)SetTimer(owner,3,350,nullptr);
 }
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
   if(lastDismissWheel){
    if(GET_WHEEL_DELTA_WPARAM(wp)<0 && level==0 && now-lastDismissWheel<=430){
     lastDismissWheel=now;return 0;
    }
    lastDismissWheel=0;
   }
   finishDisplayWrite();
   if(level<0||now-readTime>3000)update(readPanel());
   if(level<0)return 0;
   int b=scroll.apply(GET_WHEEL_DELTA_WPARAM(wp),now,level);
   if(b==101){if(powerMenuReady())popup(1);return 0;}
   if(b!=level){
    int applied=writePanelValue(b);
    update(applied);
    if(applied<0)SetTimer(owner,3,350,nullptr);
   }
   return 0;
  }
 }
 if(h==owner){
  if(msg==MonitorWorker::completion){finishDisplayWrite();return 0;}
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
     releaseUnusedHeapPages();
     SetProcessWorkingSetSize(GetCurrentProcess(),SIZE_T(-1),SIZE_T(-1));
    }
   }
   return 0;
  }
  if(msg==WM_POWERBROADCAST){
   if(wp==PBT_POWERSETTINGCHANGE && lp){
    auto note=(POWERBROADCAST_SETTING*)lp;
    if(sameGuid(note->PowerSetting,currentBrightness) && note->DataLength>=1){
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

int runApp(HINSTANCE instance,const wchar_t* cmd){
 if(sameText(cmd,L"--displays")){
  discoverDisplays();
  printLine(internalAvailable?L"Built-in brightness: available":L"Built-in brightness: unavailable");
  wchar_t line[160];Text(line).append(L"Physical displays exposing DDC/CI brightness: ").number(externalCount);printLine(line);
  for(size_t i=0;i<externalCount;i++){
   const auto& display=externalDisplays[i];
   Text(line).append(L"Display ").number(i+1).append(L": range ").number(display.minimum).append(L"..").number(display.maximum).append(L", current ").number(display.lastValue);printLine(line);
  }
  releaseDisplays();unloadMonitorApi();return 0;
 }
 testing=sameText(cmd,L"--test");
 // Reclaim loader scratch space before creating the windows and tray icon.
 releaseUnusedHeapPages();
 // Windows may already have loaded the input-method manager.
 if(auto ime=GetModuleHandleW(L"imm32.dll")){
  auto disable=systemProc<decltype(&ImmDisableIME)>(ime,"ImmDisableIME");
  if(disable)disable(DWORD(-1));
 }
 SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
 HANDLE singleton=CreateMutexW(nullptr,FALSE,testing?L"Local\\BWTestWindow":L"Local\\BrightWheelDesktop");
 if(GetLastError()==ERROR_ALREADY_EXISTS)return 0;
 WNDCLASSW wc={};wc.hInstance=instance;wc.lpfnWndProc=proc;wc.lpszClassName=L"BrightWheelNative";
 wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 auto make=[&](DWORD ex,const wchar_t* title){return CreateWindowExW(WS_EX_TOOLWINDOW|ex,wc.lpszClassName,title,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);};
 owner=make(0,name);
 pad=make(WS_EX_NOACTIVATE|WS_EX_LAYERED,L"Brightness Input");
 meter=make(WS_EX_NOACTIVATE,L"Brightness Level");
 if(!owner||!pad||!meter)return 2;
 SetLayeredWindowAttributes(pad,0,2,LWA_ALPHA);
 for(int i=0;i<4;i++)icons[i]=sun(i);
 DWORD n=sizeof(step),pref=5;
 if(!Registry().read(L"Software\\BrightWheel",L"Step",RRF_RT_REG_DWORD,&pref,&n)&&(pref==1||pref==2||pref==5||pref==10))step=pref;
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
  ok&=s.apply(-60,200,0)==0;
  ok&=s.apply(-60,500,0)==0;
  ok&=s.apply(-59,699,0)==0;
  ok&=s.apply(-1,700,0)==101;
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
  for(int i=0;i<1440;i++)ok&=(strength(i)-strength((i+1)%1440)>=-34 && strength(i)-strength((i+1)%1440)<=34);
  flux=true;
  HMENU menu=build(0);
  HMENU displays=GetSubMenu(menu,2);
  ok&=GetMenuItemID(menu,0)==22 && GetMenuItemID(menu,1)==21 && displays && GetMenuState(displays,25,MF_BYCOMMAND)!=UINT(-1);
  ok&=GetMenuItemID(menu,10)==20 && GetMenuItemID(menu,11)==23;
  ok&=(GetMenuState(menu,23,MF_BYCOMMAND)&MF_CHECKED)!=0;
  DestroyMenu(menu);
  bool warm=setColor(1000),cool=setColor(-1000),normal=setColor(0);
  MAGCOLOREFFECT check={};normal=normal&&colorApi.read(&check)&&equalColor(check,neutral());
  wchar_t line[128];Text(line).append(L"warm ").number(warm).append(L" cool ").number(cool).append(L" normal ").number(normal);printLine(line);
  endColor();ok&=warm&&cool&&normal;
  if(!ok||after!=orig+direction*5||restored!=orig)code=5;
  Text(line).append(L"Panel ").integer(orig).append(L" -> ").integer(after).append(L" -> ").integer(restored).append(ok?L"; gesture timing, icons and power menu OK":L"; self-test failed");printLine(line);
 }else{
  auto notify=RegisterPowerSettingNotification(owner,&currentBrightness,DEVICE_NOTIFY_WINDOW_HANDLE);
  DWORD flag=0; n=sizeof flag;
  flux=Registry().read(prefs,L"Flux",RRF_RT_REG_DWORD,&flag,&n)==ERROR_SUCCESS&&flag==1;
  addTray();schedule();SetTimer(owner,6,8000,nullptr);
  RECT r={};area(r);
  wchar_t title[128];Text(title).append(L"BrightWheel | ").integer(level).append(L"% | tray ").integer(r.left).character(L',').integer(r.top).character(L' ').integer(r.right-r.left).character(L'x').integer(r.bottom-r.top);SetWindowTextW(owner,title);
  MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
  if(notify)UnregisterPowerSettingNotification(notify);
  Shell_NotifyIconW(NIM_DELETE,&ni);
 }
 releaseDisplays();unloadMonitorApi();
 DestroyWindow(pad);DestroyWindow(meter);DestroyWindow(owner);
 for(auto ic:icons)DestroyIcon(ic);
 CloseHandle(singleton);return code;
}

// Explorer and the Run key normally supply only an executable name. In that
// case there is nothing to parse. Delegate switches and unusual command lines
// to the Windows parser so quoted diagnostic arguments keep working.
bool mayHaveArguments(const wchar_t* command){
 if(!*command || *command==L' ' || *command==L'\t')return true;
 if(*command==L'"'){
  ++command;
  while(*command && *command!=L'"')++command;
  if(*command)++command;
 }else{
  while(*command && *command!=L' ' && *command!=L'\t'){
   if(*command==L'"')return true;
   ++command;
  }
 }
 while(*command==L' ' || *command==L'\t')++command;
 return *command!=0;
}

extern "C" void entry(){
 const wchar_t* command=GetCommandLineW();
 int argc=0;
 auto args=mayHaveArguments(command)?CommandLineToArgvW(command,&argc):nullptr;
 const wchar_t* option=(args && argc==2)?args[1]:L"";
 int rc=runApp(GetModuleHandleW(nullptr),option);
 if(args)LocalFree(args);
 ExitProcess(rc);
}
