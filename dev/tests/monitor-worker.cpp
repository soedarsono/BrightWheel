// SPDX-License-Identifier: Apache-2.0
// Windows-only regression fixture. Exercise the release dispatch and worker
// against fake physical monitor handles; no real panel or brightness is used.
#include "../BrightWheel.cpp"
#include <cstdio>
#include <cstdlib>

static void check(bool ok,const char* what){
 if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}
}
struct FakeDisplay {
 HANDLE entered=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 DWORD raw=30;
 DWORD failing=999;
 bool closed=false;
 unsigned calls=0;
 ~FakeDisplay(){CloseHandle(entered);}
};
static BOOL WINAPI fakeRead(HANDLE monitor,DWORD* low,DWORD* raw,DWORD* high){
 auto& f=*static_cast<FakeDisplay*>(monitor);
 *low=0;*raw=f.raw;*high=100;return !f.closed;
}
static BOOL WINAPI fakeWrite(HANDLE monitor,DWORD raw){
 auto& f=*static_cast<FakeDisplay*>(monitor);
 ++f.calls;
 SetEvent(f.entered);
 Sleep(50);
 check(!f.closed,"physical handle closed during write");
 if(raw==f.failing)return FALSE;
 f.raw=raw;
 return TRUE;
}
static BOOL WINAPI fakeClose(HANDLE monitor){
 static_cast<FakeDisplay*>(monitor)->closed=true;
 return TRUE;
}
static void attach(FakeDisplay& f){
 externalCount=1;selectedExternal=0;
 externalDisplays=static_cast<ExternalDisplay*>(HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(ExternalDisplay)));
 externalDisplays->handle=&f;externalDisplays->maximum=100;externalDisplays->lastValue=f.raw;
 monitorApi.read=fakeRead;monitorApi.write=fakeWrite;monitorApi.close=fakeClose;
 update(readPanel());
}
static void submit(int percent){int optimistic=writePanelValue(percent);check(optimistic==percent,"optimistic level");update(optimistic);}
static void done(){
 DWORD start=GetTickCount();
 while(displayWritePending && GetTickCount()-start<2000){finishDisplayWrite();Sleep(1);}
 check(!displayWritePending,"completion arrived");
}
int main(){
 owner=CreateWindowExW(0,L"STATIC",L"Worker test",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
 check(owner!=nullptr,"message-only test window");
 FakeDisplay first;
 attach(first);
 submit(35);
 check(WaitForSingleObject(first.entered,1000)==WAIT_OBJECT_0,"writer started");
 submit(45);submit(65);
 check(readPanel()==65,"read during work preserves optimistic target");
 done();
 check(first.calls==2 && first.raw==65 && level==65,"coalesced success");
 first.failing=0;submit(0);
 check(!powerMenuReady(),"pending zero is ineligible for power menu");
 done();
 check(level==65 && first.raw==65 && !powerMenuReady(),"failed write restored confirmed level");
 first.failing=999;submit(0);done();
 check(powerMenuReady(),"confirmed zero eligible after readback");
 ResetEvent(first.entered);
 submit(10);check(WaitForSingleObject(first.entered,1000)==WAIT_OBJECT_0,"retirement test started");
 submit(20);releaseDisplays();
 check(first.closed && first.raw==10 && !displayWritePending,"retirement drained in-flight work and discarded queued write");
 FakeDisplay next;next.raw=80;attach(next);
 MSG msg={};unsigned stale=0;
 while(PeekMessageW(&msg,owner,MonitorWorker::completion,MonitorWorker::completion,PM_REMOVE)){
  proc(owner,msg.message,msg.wParam,msg.lParam);++stale;
 }
 check(stale && level==80 && next.calls==0,"late notifications cannot change new monitor");
 submit(85);done();check(level==85&&next.raw==85,"new monitor can write");
 releaseDisplays();DestroyWindow(owner);
 std::puts("PASS 50ms fake: coalesced burst, failed-zero readback, confirmed zero, in-flight retirement, stale completion, next monitor");
}
