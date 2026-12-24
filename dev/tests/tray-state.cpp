// SPDX-License-Identifier: Apache-2.0
// Exercise the production event handler against an LCD with no hardware writes.
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <ntddvdeo.h>
#include <cstdio>

static BYTE physical=40;
static BOOL WINAPI fakeLcd(HANDLE,DWORD request,LPVOID input,DWORD,LPVOID out,DWORD,DWORD* bytes,LPOVERLAPPED){
 if(request==IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS){
  auto& value=*static_cast<DISPLAY_BRIGHTNESS*>(out);
  value.ucDisplayPolicy=DISPLAYPOLICY_AC;
  value.ucACBrightness=physical;
  *bytes=sizeof(value);
  return TRUE;
 }
 if(request==IOCTL_VIDEO_SET_DISPLAY_BRIGHTNESS){
  physical=static_cast<DISPLAY_BRIGHTNESS*>(input)->ucACBrightness;
  return TRUE;
 }
 return FALSE;
}
#define DeviceIoControl fakeLcd
#define CreateFileW(...) CreateEventW(nullptr,TRUE,FALSE,nullptr)
#include "../BrightWheel.cpp"
#undef CreateFileW
#undef DeviceIoControl

static MAGCOLOREFFECT screen;
static bool rejectWrite=false;
static int writes=0,startsCount=0,stopsCount=0;
static BOOL WINAPI start(){++startsCount;return TRUE;}
static BOOL WINAPI stop(){++stopsCount;return TRUE;}
static BOOL WINAPI readFilter(MAGCOLOREFFECT* out){*out=screen;return TRUE;}
static BOOL WINAPI writeFilter(MAGCOLOREFFECT* in){
 ++writes;
 if(rejectWrite)return FALSE;
 screen=*in;return TRUE;
}
int main(){
 initializeDefaults();
 testing=true;
 internalAvailable=active=true;
 owner=CreateWindowW(L"STATIC",L"test",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
 pad=CreateWindowW(L"STATIC",L"input",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
 if(!owner||!pad)return 1;
 meter=pad;
 update(40);
 auto wheel=[](){proc(pad,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);};
 auto key=[](BYTE value){
  physical=value;
  POWERBROADCAST_SETTING note={};note.PowerSetting=currentBrightness;note.DataLength=1;note.Data[0]=value;
  proc(owner,WM_POWERBROADCAST,PBT_POWERSETTINGCHANGE,reinterpret_cast<LPARAM>(&note));
 };
 scroll.last=GetTickCount64();
 key(50);wheel();
 if(physical!=55 || level!=55 || panelDirty)return 2;
 key(65);proc(owner,WM_TIMER,8,0);
 if(level!=65 || panelDirty)return 3;
 // An old notification should not displace the actual level.
 scroll.last=GetTickCount64();
 key(30);physical=65;wheel();
 if(level!=70 || physical!=70)return 4;
 active=false;
 // Hold a real, balanced module reference with fake color functions.
 colorApi={LoadLibraryW(L"kernel32.dll"),start,stop,readFilter,writeFilter};
 if(!colorApi.module)return 5;
 screen=tint(500);
 for(int i=0;i<100;++i){
  if(applyScheduledColor(1000) || writes || ours)return 6;
  if(!colorApi.module || !initialized)return 7;
 }
 if(startsCount!=1 || stopsCount!=0)return 8;
 screen=neutral();
 if(!setColor(1000)||!ours||writes!=1)return 9;
 rejectWrite=true;
 flux=false;schedule();
 if(!initialized || !ours || !equalColor(screen,tint(1000)))return 10;
 rejectWrite=false;schedule();
 if(initialized||ours||colorApi.module||!equalColor(screen,neutral())||stopsCount!=1)return 11;
 DestroyWindow(pad);DestroyWindow(owner);
 std::puts("PASS: hardware keys, delayed reconciliation, filter ownership, paused retries and restoration");
}
