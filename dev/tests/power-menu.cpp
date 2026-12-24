// SPDX-License-Identifier: Apache-2.0
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <cstdio>
static POINT pointer;
static BOOL WINAPI testCursor(POINT* p){*p=pointer;return TRUE;}
#define GetCursorPos testCursor
#include "../BrightWheel.cpp"
#undef GetCursorPos

enum Action { wait, moveAway, wheel, horizontalWheel, rightClick, returnToMenu };
struct Case {const char* name;int page;Action action;unsigned minMs,maxMs;};
static const Case cases[]={
 {"Sleep timeout",1,wait,4900,6500},
 {"More pointer departure",2,moveAway,200,1400},
 {"Sleep scroll",1,wheel,200,1400},
 {"Sleep right-click",1,rightClick,200,1400},
 {"Settings scroll",0,wheel,200,1400},
 {"Settings sideways scroll",0,horizontalWheel,200,1400},
 {"Settings right-click",0,rightClick,200,1400},
 {"Settings pointer departure",0,moveAway,2500,3600},
 {"Settings re-entry resets timeout",0,returnToMenu,5500,7200}
};
static Action action;
static ULONGLONG opened;
static void CALLBACK inject(HWND h,UINT,UINT_PTR timer,DWORD){
 HWND menu=nullptr;
 DWORD pid=0;
 while((menu=FindWindowExW(nullptr,menu,L"#32768",nullptr))){
  GetWindowThreadProcessId(menu,&pid);
  if(pid==GetCurrentProcessId())break;
 }
 if(!menu)return;
 switch(action){
 case returnToMenu:{
  auto elapsed=GetTickCount64()-opened;
  if(elapsed>=1100 && elapsed<3200){
   RECT row={};
   if(GetMenuItemRect(nullptr,trackedMenu,0,&row))pointer={(row.left+row.right)/2,(row.top+row.bottom)/2};
   return;
  }
  pointer={-20000,-20000};
  if(elapsed<3200)return;
  break;
 }
 case moveAway:pointer={-20000,-20000};break;
 case wheel:case horizontalWheel:
  PostMessageW(menu,action==wheel?WM_MOUSEWHEEL:WM_MOUSEHWHEEL,MAKEWPARAM(0,120),0);break;
 case rightClick:
  PostMessageW(menu,WM_RBUTTONDOWN,MK_RBUTTON,0);PostMessageW(menu,WM_RBUTTONUP,0,0);break;
 case wait:break;
 }
 KillTimer(h,timer);
}
// Exercise the native menu loop without changing power state or display brightness.
int main(){
 testing=true;displaysKnown=true;
 WNDCLASSW wc={};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"BrightWheelDismissQA";
 if(!RegisterClassW(&wc))return 1;
 owner=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"Dismiss test",WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,nullptr);
 if(!owner)return 1;
 HMENU settingsMenu=build(0);
 wchar_t label[40]={};GetMenuStringW(settingsMenu,22,label,40,MF_BYCOMMAND);DestroyMenu(settingsMenu);
 if(!sameText(label,L"Turn OFF BrightWheel"))return 2;
 for(const auto& c:cases){
  pointer={GetSystemMetrics(SM_CXSCREEN)/2,GetSystemMetrics(SM_CYSCREEN)/2};
  action=c.action;opened=GetTickCount64();
  if(action!=wait)SetTimer(owner,77,300,inject);
  popup(c.page);
  auto elapsed=GetTickCount64()-opened;KillTimer(owner,77);
  printf("%s: %llu ms\n",c.name,elapsed);fflush(stdout);
  if(elapsed<c.minMs || elapsed>c.maxMs || trackedMenu || menuUp)return 3;
 }
}
