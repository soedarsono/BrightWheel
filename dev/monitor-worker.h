// SPDX-License-Identifier: Apache-2.0
#pragma once

// Only the UI thread submits requests, takes results, or retires a display.
// pollResult also consumes a result if Windows could not post its wake message.
class MonitorWorker {
public:
 using Write=BOOL (WINAPI*)(HANDLE,DWORD);
 struct Result { DWORD value; bool applied; };
 static constexpr UINT completion=WM_APP+43;

 bool submit(HWND destination,HANDLE monitor,Write write,DWORD target){
  AcquireSRWLockExclusive(&lock);
  outputReady=false;
  job={destination,monitor,write,target};
  queued=true;
  if(!running){
   HANDLE thread=CreateThread(nullptr,0,run,this,0,nullptr);
   if(!thread){
    queued=false;
    ReleaseSRWLockExclusive(&lock);
    return false;
   }
   running=true;
   CloseHandle(thread);
  }
  ReleaseSRWLockExclusive(&lock);
  return true;
 }

 bool pollResult(Result& result){
  AcquireSRWLockExclusive(&lock);
  bool ready=outputReady;
  if(ready){result=output;outputReady=false;}
  ReleaseSRWLockExclusive(&lock);
  return ready;
 }

 // Keep the current driver function and handle valid until the in-flight
 // call returns. Superseded, unstarted writes can be discarded immediately.
 void retire(){
  AcquireSRWLockExclusive(&lock);
  queued=false;
  while(running)SleepConditionVariableSRW(&finished,&lock,INFINITE,0);
  outputReady=false;
  job={};
  ReleaseSRWLockExclusive(&lock);
 }

private:
 struct Job { HWND window; HANDLE monitor; Write write; DWORD target; };
 SRWLOCK lock=SRWLOCK_INIT;
 CONDITION_VARIABLE finished=CONDITION_VARIABLE_INIT;
 bool running=false,queued=false,outputReady=false;
 Job job={};
 Result output={};
 static DWORD WINAPI run(void* context){
  auto& self=*static_cast<MonitorWorker*>(context);
  AcquireSRWLockExclusive(&self.lock);
  while(self.queued){
   const Job current=self.job;
   self.queued=false;
   ReleaseSRWLockExclusive(&self.lock);
   bool applied=current.write(current.monitor,current.target)!=FALSE;
   AcquireSRWLockExclusive(&self.lock);
   if(!self.queued){
    self.output={current.target,applied};
    self.outputReady=true;
    PostMessageW(current.window,completion,0,0);
   }
  }
  self.running=false;
  WakeAllConditionVariable(&self.finished);
  ReleaseSRWLockExclusive(&self.lock);
  return 0;
 }
};
