// SPDX-License-Identifier: Apache-2.0
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <cstdio>
static POINT pointer;
static BOOL WINAPI testCursor(POINT* p){*p=pointer;return TRUE;}
#define GetCursorPos testCursor
#include "../BrightWheel.cpp"
#undef GetCursorPos
static int scenario;
static bool settingsSeen=false;

static void CALLBACK inject(HWND h,UINT,UINT_PTR,DWORD){
 if(scenario==1){pointer.x+=350;KillTimer(h,77);return;}
 HWND menu=FindWindowExW(nullptr,nullptr,L"#32768",nullptr);
 if(!menu)return;
 DWORD pid=0;GetWindowThreadProcessId(menu,&pid);if(pid!=GetCurrentProcessId())return;
 if(scenario==2){PostMessageW(menu,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);KillTimer(h,77);}
 if(scenario==3){
  if(powerMenu){PostMessageW(menu,WM_RBUTTONDOWN,MK_RBUTTON,0);PostMessageW(menu,WM_RBUTTONUP,0,0);}
  else{settingsSeen=true;EndMenu();KillTimer(h,77);}
 }
}
// Exercise the native menu loop with controlled pointer samples and queued input.
int main(){
 testing=true;::GetCursorPos(&pointer);
 WNDCLASSW wc={};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"BrightWheelDismissQA";
 RegisterClassW(&wc);
 owner=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"Dismiss test",WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,nullptr);
 for(scenario=0;scenario<4;scenario++){
  ::GetCursorPos(&pointer);
  if(scenario)SetTimer(owner,77,300,inject);
  auto t=GetTickCount64();popup(scenario==1?2:1);auto dt=GetTickCount64()-t;
  printf("case %d elapsed %llu ms settingsSeen=%d\n",scenario,dt,settingsSeen);fflush(stdout);
  if((!scenario&&(dt<4900||dt>6200))||(scenario&&(dt<200||dt>1800))||(scenario==3&&!settingsSeen))return 2;
 }
}
