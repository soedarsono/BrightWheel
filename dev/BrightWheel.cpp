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
int level,step,lastTier;
DWORD taskbar;
bool active=false,menuUp=false,added=false,testing=false;
bool panelDirty=false,firstHoverCheck=false;
ULONGLONG readTime=0;
NOTIFYICONDATAW ni;
RECT box;
template<class Function>
Function systemProc(HMODULE module,const char* name){
 return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module,name)));
}
#include "registry.h"
#include "displays.h"
constexpr auto prefs=L"Software\\BrightWheel";
// Keep writable globals in one zero-filled section. Set the nonzero defaults
// explicitly before any startup path, including hardware diagnostics.
void initializeDefaults(){
 level=lastTier=selectedExternal=-1;
 step=5;
 ni.cbSize=sizeof(ni);
}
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
 if(colorApi.module){
  initialized=colorApi.start()!=FALSE;
  return initialized;
 }
 ColorApi api={};
 api.module=LoadLibraryExW(L"Magnification.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!api.module)return false;
 api.start=systemProc<decltype(api.start)>(api.module,"MagInitialize");
 api.stop=systemProc<decltype(api.stop)>(api.module,"MagUninitialize");
 api.read=systemProc<decltype(api.read)>(api.module,"MagGetFullscreenColorEffect");
 api.write=systemProc<decltype(api.write)>(api.module,"MagSetFullscreenColorEffect");
 if(!api.start||!api.stop||!api.read||!api.write){FreeLibrary(api.module);return false;}
 colorApi=api;
 initialized=api.start()!=FALSE;
 return initialized;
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
void releaseColorApi(){
 if(initialized){
  if(!colorApi.stop())return;
  initialized=false;
 }
 if(colorApi.module){
  FreeLibrary(colorApi.module);
  colorApi={};ours=false;
 }
}
void endColor(){
 if(ours)setColor(0);
 releaseColorApi();
}
int minuteNow(){
 SYSTEMTIME t;GetLocalTime(&t);return 60*t.wHour+t.wMinute;
}
bool applyScheduledColor(int k){
 // Restarting the session on each paused retry faults in extra private pages.
 // Keep it until neutral, including while restoration still needs a retry.
 if(!setColor(k))return false;
 if(!k)releaseColorApi();
 return true;
}
void schedule(){
 KillTimer(owner,5);
 int m=minuteNow(),k=flux?strength(m):0;
 bool success=applyScheduledColor(k);
 paused=flux&&!success;
 if(!success){
  SetTimer(owner,5,60000,nullptr);
  return;
 }
 if(!flux)return;
 int delay=1;
 while(delay<30&&strength((m+delay)%1440)==k)++delay;
 SYSTEMTIME t;GetLocalTime(&t);
 SetTimer(owner,5,delay*60000-t.wSecond*1000,nullptr);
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
 int ticks(int delta,ULONGLONG now){
  if(now-last>430 || (carry!=0 && (delta>0)!=(carry>0)))carry=0;
  last=now;
  carry+=delta;
  int whole=carry/WHEEL_DELTA;
  carry%=WHEEL_DELTA;
  return whole;
 }
 int apply(int delta,ULONGLONG now,int value){
  if(now-last>430 || delta>0 || value!=0){since=0;amount=0;}
  if(delta<0 && value==0){
   last=now;
   if(!since)since=now;
   amount-=delta;carry=0;
   if(now-since>=500 && amount>=180){since=0;amount=0;return 101;}
   return 0;
  }
  return clamp(value+ticks(delta,now)*step,0,100);
 }
} scroll;

// Tell Windows when the launch/menu resources have gone cold. No idle polling.
void idleLater(){
 if(!testing)SetTimer(owner,6,30000,nullptr);
}
void leave(){
 cancelPowerCheck();
 cancelDisplaySteps();
 idleLater();
 active=false;KillTimer(owner,1);ShowWindow(pad,SW_HIDE);ShowWindow(meter,SW_HIDE);scroll={};
}
void hover(){
 POINT p={};
 if(active||menuUp||!GetCursorPos(&p)||!area(box)||!PtInRect(&box,p))return;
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
 firstHoverCheck=true;
 SetTimer(owner,1,360,nullptr);
}
void paint(){
 PAINTSTRUCT ps={};HDC dc=BeginPaint(meter,&ps);RECT rc={};GetClientRect(meter,&rc);
 int w=rc.right,h=rc.bottom;
 SetBkColor(dc,RGB(58,58,58));
 SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(246,246,246));
 HFONT font=CreateFontW(-MulDiv(12,GetDpiForWindow(meter),96),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
 auto prior=SelectObject(dc,font);
 wchar_t label[40]=L"Use display settings";
 if(level>=0)Text(label).append(L"Brightness: ").integer(level).character(L'%');
 SetTextAlign(dc,TA_CENTER|TA_TOP);
 TEXTMETRICW metrics={};GetTextMetricsW(dc,&metrics);
 ExtTextOutW(dc,w/2,(h-metrics.tmHeight)/2,ETO_OPAQUE|ETO_CLIPPED,&rc,label,lstrlenW(label),nullptr);
 SelectObject(dc,prior);DeleteObject(font);EndPaint(meter,&ps);
}
bool starts(){
 wchar_t saved[MAX_PATH+3]={},file[MAX_PATH]={};
 DWORD bytes=sizeof(saved);
 if(Registry().read(run,name,RRF_RT_REG_SZ,saved,&bytes)!=ERROR_SUCCESS)return false;
 DWORD length=GetModuleFileNameW(nullptr,file,MAX_PATH);
 if(!length||length>=MAX_PATH)return false;
 if(saved[0]!=L'"')return lstrcmpiW(saved,file)==0;
 if(saved[length+1]!=L'"'||saved[length+2])return false;
 saved[length+1]=0;
 return lstrcmpiW(saved+1,file)==0;
}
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
  wchar_t file[MAX_PATH]={};
  UINT count=GetSystemDirectoryW(file,MAX_PATH);
  if(!count||count+_countof(L"\\shutdown.exe")>MAX_PATH)return;
  lstrcatW(file,L"\\shutdown.exe");
  ShellExecuteW(nullptr,L"open",file,restart?L"/r /t 0":L"/s /t 0",nullptr,SW_HIDE);
 }
}
void fillDisplays(HMENU displays){
 while(GetMenuItemCount(displays)>0){
  if(!DeleteMenu(displays,0,MF_BYPOSITION))return;
 }
 if(internalAvailable)AppendMenuW(displays,MF_STRING|(usingInternalPanel()?MF_CHECKED:0),24,L"Built-in screen");
 for(size_t i=0;i<externalCount;i++){
  AppendMenuW(displays,MF_STRING|(int(i)==selectedExternal?MF_CHECKED:0),firstExternal+i,externalDisplays[i].label);
 }
 if(discoveryPending)AppendMenuW(displays,MF_STRING|MF_GRAYED,0,L"Detecting displays\x2026");
 else AppendMenuW(displays,MF_STRING,25,L"Detect displays again");
}
HMENU build(int page){
 HMENU m=CreatePopupMenu();
 auto add=[&](UINT i,const wchar_t* text,UINT flag=0){AppendMenuW(m,MF_STRING|flag,i,text);};
 if(page==0){
  int k=strength(minuteNow());
  add(22,L"Turn OFF BrightWheel");
  add(21,L"Display settings");
  HMENU displays=CreatePopupMenu();
  fillDisplays(displays);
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
RECT trayAnchor={},trayBounds={};
bool keyboardMenu=false;
POINT keyboardPointer={};
void displayListChanged(){
 if(trackedMenu){
  HMENU displays=GetSubMenu(trackedMenu,2);
  if(displays)fillDisplays(displays);
 }
}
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
  bool onMenu=overMenu(mouse.pt);
  bool onIcon=PtInRect(&trayBounds,mouse.pt) && !onMenu;
  if(onIcon || onMenu){
   int delta=static_cast<short>(HIWORD(mouse.mouseData));
   if(keepPowerMenu(msg,delta))return 1;
   if(onIcon && powerDeadline && msg==WM_MOUSEWHEEL)resumeWheel=delta;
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
 if(keyboardMenu){
  if(!havePoint || (p.x==keyboardPointer.x && p.y==keyboardPointer.y))return;
  keyboardMenu=false;
 }
 bool onMenu=havePoint && overMenu(p);
 bool onIcon=havePoint && !onMenu && PtInRect(&trayBounds,p);
 if(onIcon && !wasOnIcon){EndMenu();return;}
 wasOnIcon=onIcon;
 auto now=GetTickCount64();
 if(powerDeadline){
  if(now<powerDeadline && havePoint && (PtInRect(&trayAnchor,p)||onMenu))return;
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
   POINT p={};
   if(powerDeadline && msg.message==WM_MOUSEWHEEL && GetCursorPos(&p) &&
      PtInRect(&trayBounds,p) && !overMenu(p))resumeWheel=delta;
   EndMenu();return 1;
  }
  if(msg.message==WM_KEYDOWN && !powerDeadline){
   outsideSince=0;
   keyboardMenu=GetCursorPos(&keyboardPointer)!=FALSE;
  }
 }
 return CallNextHookEx(nullptr,code,wp,lp);
}
void popup(int page,bool keyboard=false){
 if(menuUp)return;
 RECT r={};
 if(!area(r)){
  POINT p={};if(!GetCursorPos(&p))return;
  r={p.x,p.y,p.x+1,p.y+1};
 }
 menuUp=true;leave();
 SetForegroundWindow(owner);
 for(;;){
  HMENU m=build(page);
  if(!m)break;
  trackedMenu=m;resumeWheel=0;outsideSince=0;
  trayBounds=r;trayAnchor=r;InflateRect(&trayAnchor,5,5);
  keyboardMenu=keyboard && GetCursorPos(&keyboardPointer);
  powerDeadline=page?GetTickCount64()+5000:0;
  HHOOK filter=SetWindowsHookExW(WH_MSGFILTER,filterMenuInput,nullptr,GetCurrentThreadId());
  POINT initial={};wasOnIcon=GetCursorPos(&initial) && PtInRect(&trayBounds,initial);
  HHOOK wheel=SetWindowsHookExW(WH_MOUSE_LL,trayWheel,GetModuleHandleW(nullptr),0);
  auto timer=SetTimer(owner,7,100,checkMenu);
  int item=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_CENTERALIGN|TPM_BOTTOMALIGN,(r.left+r.right)/2,r.top-2,owner,nullptr);
  if(timer)KillTimer(owner,7);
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
  else if(item==25)discoverDisplays();
  else if(item==24 || (item>=int(firstExternal) && size_t(item-firstExternal)<externalCount)){
   selectDisplay(item==24?-1:int(item-firstExternal));
   update(readPanel());
  }
  else if(item>=50 && item<=53)power(item);
  if(!item && keyboardMenu && added)Shell_NotifyIconW(NIM_SETFOCUS,&ni);
  break;
 }
 PostMessageW(owner,WM_NULL,0,0);menuUp=false;idleLater();
 if(resumeWheel){
  int delta=resumeWheel;resumeWheel=0;
  hover();
  if(active)SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,delta),0);
 }
}
void verifiedPowerMenu(){
 POINT p={};
 if(active && !menuUp && GetCursorPos(&p) && PtInRect(&box,p))popup(1);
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
void refreshPanel(){
 panelDirty=false;
 KillTimer(owner,8);
 update(readPanel());
}
LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
 if(h==meter && msg==WM_PAINT){paint();return 0;}
 if(h==pad){
  if(msg==WM_MOUSELEAVE && active){POINT pt={};if(!GetCursorPos(&pt)||!PtInRect(&box,pt))leave();return 0;}
  if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
  if(msg==WM_RBUTTONUP){popup(0);return 0;}
  if(msg==WM_LBUTTONUP){settings();return 0;}
  if(msg==WM_MOUSEWHEEL && active){
   POINT p={};
   if(!testing&&(!GetCursorPos(&p)||!PtInRect(&box,p)))return 0;
   int delta=GET_WHEEL_DELTA_WPARAM(wp);
   if(delta>0)cancelPowerCheck();
   finishDisplayWrite();
   if(!active)return 0;
   auto now=GetTickCount64();
   if(panelDirty || level<0 || now-readTime>3000)refreshPanel();
   if(level<0)return 0;
   if(displayReadPending){
    int change=scroll.ticks(delta,now)*step;
    if(change)deferDisplayStep(change,now);
    return 0;
   }
   if(delta<0 && !level && needsLastStep()){
    scroll={};
    update(writePanelValue(0));
    return 0;
   }
   int b=scroll.apply(delta,now,level);
   if(b==101){if(powerMenuReady())popup(1);return 0;}
   if(b!=level){
    int applied=writePanelValue(b);
    update(applied);
    if(applied<0)requestRecovery();
   }
   return 0;
  }
 }
 if(h==owner){
  if(msg==WM_INITMENUPOPUP && trackedMenu && HMENU(wp)==GetSubMenu(trackedMenu,2)){
   if(!displaysKnown && !discoveryPending)discoverDisplays();
   fillDisplays(HMENU(wp));
   return 0;
  }
  if(msg==MonitorWorker::completion){finishDisplayWrite();return 0;}
  if(msg==trayMsg){
   lp=LOWORD(lp);
   if(lp==WM_MOUSEMOVE||lp==NIN_POPUPOPEN)hover();
   if(lp==WM_LBUTTONUP)settings();
   if(lp==WM_RBUTTONUP||lp==WM_CONTEXTMENU||lp==NIN_KEYSELECT||lp==NIN_SELECT){
    popup(0,lp==NIN_KEYSELECT || lp==NIN_SELECT || (lp==WM_CONTEXTMENU && DWORD(wp)==0xffffffff));
   }
   return 0;
  }
  if(msg==taskbar && taskbar){leave();addTray();return 0;}
  if(msg==WM_TIMER){
   if(wp==2)addTray();
   if(wp==1&&active){
    POINT p={};RECT r;
    if(!GetCursorPos(&p)||!PtInRect(&box,p)||!area(r)||!EqualRect(&box,&r)||WindowFromPoint(p)!=pad)leave();
    else if(firstHoverCheck){
     firstHoverCheck=false;
     SetTimer(owner,1,1200,nullptr);
    }
   }
   if(wp==3 && !menuUp){
    KillTimer(owner,3);leave();topologyChanged();schedule();refreshPanel();
   }
   if(wp==8 && panelDirty)refreshPanel();
   if(wp==9 && !menuUp)retryDisplays();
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
     if(usingInternalPanel()){
      if(!active || GetTickCount64()-scroll.last>500)update(value);
      else if(value!=level){
       // A hardware key can race with notifications from our last wheel write.
       panelDirty=true;
       SetTimer(owner,8,500,nullptr);
      }
     }
    }
   }
   if(wp==PBT_APMRESUMEAUTOMATIC){SetTimer(owner,3,500,nullptr);}
   return TRUE;
  }
  if(msg==WM_TIMECHANGE){schedule();return 0;}
  if(msg==WM_DISPLAYCHANGE){leave();SetTimer(owner,3,900,nullptr);}
  if(msg==WM_CLOSE||msg==WM_ENDSESSION){
   if(msg==WM_CLOSE||wp){
    if(trackedMenu)EndMenu();
    endColor();PostQuitMessage(0);
   }
   return 0;
  }
 }
 return DefWindowProcW(h,msg,wp,lp);
}

int runApp(HINSTANCE instance,const wchar_t* cmd){
 initializeDefaults();
 if(sameText(cmd,L"--displays")){
  discoverDisplays(true);
  printLine(internalAvailable?L"Built-in brightness: available":L"Built-in brightness: unavailable");
  wchar_t line[160];Text(line).append(L"Physical displays exposing DDC/CI brightness: ").number(externalCount);printLine(line);
  for(size_t i=0;i<externalCount;i++){
   const auto& display=externalDisplays[i];
   Text(line).append(L"Display ").number(i+1).append(L": range ").number(display.minimum).append(L"..").number(display.maximum).append(L", current ").number(display.lastValue);printLine(line);
  }
  releaseDisplays();return 0;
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
 if(!singleton)return 1;
 if(GetLastError()==ERROR_ALREADY_EXISTS)return 0;
 WNDCLASSW wc={};wc.hInstance=instance;wc.lpfnWndProc=proc;wc.lpszClassName=L"BrightWheelNative";
 wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 auto make=[&](DWORD ex,const wchar_t* title){return CreateWindowExW(WS_EX_TOOLWINDOW|ex,wc.lpszClassName,title,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);};
 owner=make(0,name);
 pad=make(WS_EX_NOACTIVATE|WS_EX_LAYERED,L"Brightness Input");
 meter=make(WS_EX_NOACTIVATE,L"Brightness Level");
 if(!owner||!pad||!meter)return 2;
 if(!SetLayeredWindowAttributes(pad,0,2,LWA_ALPHA))return 2;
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
  const DWORD originalRaw=displayRaw(orig);
  int expected=representableTarget(orig+direction*5,orig);
  if(expected==orig){
   direction=-direction;
   expected=representableTarget(clamp(orig+direction*5,0,100),orig);
  }
  SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,120*direction),0);Sleep(300);int after=readPanel();
  int reverse=after<0?-1:representableTarget(clamp(after-direction*5,0,100),after);
  for(int i=0;i<4;i++)SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(MK_CONTROL,-30*direction),0);
  Sleep(300);int reversed=readPanel();
  if(!restoreDiagnosticLevel(originalRaw,orig))return 5;
  int restored=level;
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
   ok&=level==expected;
   SendMessageW(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,-120*direction),0);
   ok&=restoreDiagnosticLevel(originalRaw,orig);
  }
  Sleep(250);
  ok&=restoreDiagnosticLevel(originalRaw,orig);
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
  MAGCOLOREFFECT check={};normal=normal&&colorApi.read&&colorApi.read(&check)&&equalColor(check,neutral());
  wchar_t line[128];Text(line).append(L"warm ").number(warm).append(L" cool ").number(cool).append(L" normal ").number(normal);printLine(line);
  endColor();ok&=warm&&cool&&normal;
  ok&=after>=0 && after==expected && reversed>=0 && reversed==reverse && restored==orig;
  if(!ok)code=5;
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
 releaseDisplays();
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
 if(monitorWorker.deferExit(rc))ExitThread(rc);
 ExitProcess(rc);
}
