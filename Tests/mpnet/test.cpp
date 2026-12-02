#include "StdAfx.h"
#include "mpNet.h"
#include <cassert>
#include <cstdlib>
// mpNet keeps one session per process, so host and clients run as separate processes.
static void pump(int ms){ DWORD t=GetTickCount(); while(GetTickCount()-t<(DWORD)ms){ NMP::Step(); usleep(2000);} }
static void drainLog(const char*who){ string s; while(NMP::PopLog(&s)) printf("[%s] %s\n",who,s.c_str()); }
int main(int argc,char**argv){
  string role=argv[1]; int port=atoi(argv[2]);
  if(role=="host"){
    assert(NMP::Host(port,"Hosty",1234));
    int chats=0, bigOK=0, left=0; DWORD t0=GetTickCount();
    while(GetTickCount()-t0<25000){
      NMP::Step(); drainLog("host");
      NMP::SMessage m;
      while(NMP::Receive(&m)){
        if(m.nType==NMP::MSG_CHAT){ NMP::CReader r(m.data); printf("[host] chat from %d: %s\n",m.nFrom,r.Str().c_str()); chats++; }
        if(m.nType==NMP::MSG_GAME_FIRST){ unsigned c=NMP::CRC32(&m.data[0],m.data.size()); printf("[host] big frame %zu bytes crc %08x\n",m.data.size(),c); bigOK++;
          NMP::Send(m.nFrom,NMP::MSG_GAME_FIRST+1,vector<unsigned char>(1,(unsigned char)1)); }
        if(m.nType==NMP::MSG_PEER_LEFT){ left++; }
        if(m.nType==NMP::MSG_ROSTER){ vector<NMP::SPeerInfo> p; NMP::GetPeers(&p); printf("[host] roster size %zu\n",p.size()); }
      }
      if(chats>=1 && bigOK>=1 && left>=2) break;
      usleep(2000);
    }
    printf("HOST RESULT chats=%d big=%d left=%d\n",chats,bigOK,left);
    NMP::Leave("bye"); return (chats>=1&&bigOK>=1&&left>=2)?0:1;
  }
  if(role=="badclient"){
    NMP::Join("127.0.0.1",port,"Bad",999); DWORD t0=GetTickCount(); bool rejected=false;
    while(GetTickCount()-t0<5000){ NMP::Step(); string s; while(NMP::PopLog(&s)){ printf("[bad] %s\n",s.c_str()); if(s.find("rejected")!=string::npos) rejected=true;} if(rejected) break; usleep(2000);}
    printf("BAD RESULT rejected=%d\n",rejected); return rejected?0:1;
  }
  // client: name in argv[3]; client A sends chat + big frame; client B receives relayed chat
  string name=argv[3];
  assert(NMP::Join("127.0.0.1",port,name,1234));
  DWORD t0=GetTickCount(); bool sent=false, ack=false, gotRelay=false;
  while(GetTickCount()-t0<15000){
    NMP::Step(); drainLog(name.c_str());
    if(NMP::IsConnected() && !sent && name=="A"){ pump(600); // let B join first
      vector<unsigned char> d; NMP::CWriter(d).Str("hello from A"); NMP::Send(NMP::N_BROADCAST,NMP::MSG_CHAT,d);
      vector<unsigned char> big(40<<20); for(size_t i=0;i<big.size();i++) big[i]=(unsigned char)(i*31+7);
      printf("[A] sending big crc %08x\n",NMP::CRC32(&big[0],big.size())); NMP::Send(NMP::N_HOST_PEER,NMP::MSG_GAME_FIRST,big); sent=true; }
    NMP::SMessage m;
    while(NMP::Receive(&m)){
      if(m.nType==NMP::MSG_CHAT){ NMP::CReader r(m.data); printf("[%s] relayed chat from %d: %s\n",name.c_str(),m.nFrom,r.Str().c_str()); gotRelay=true; }
      if(m.nType==NMP::MSG_GAME_FIRST+1) ack=true;
    }
    if(name=="A" && ack) break;
    if(name=="B" && gotRelay) { pump(300); break; }
    usleep(2000);
  }
  printf("%s RESULT id=%d ack=%d relay=%d\n",name.c_str(),NMP::GetLocalID(),ack,gotRelay);
  NMP::Leave("done"); pump(200);
  return (name=="A"?ack:gotRelay)?0:1;
}
