// Tests the safety logic taken straight from the firmware. Run: sh test/run.sh
#include "core.h"
#include <vector>
#include <string>
#include <cassert>
#include <random>
std::vector<std::string> L; uint32_t t;
void rep(const char*s){L.push_back(s);} bool chk(const char*,uint32_t,const char*c){return !strcmp(c,"12345678");}
bool has(const char*s){for(auto&x:L)if(x.find(s)!=std::string::npos)return true;return false;}
struct R{Core c;float p=20;bool net=1,b=0,lid=0;int n=0;R(){c.check=chk;c.report=rep;L.clear();t=4294960000u;run(5);}
 void run(double s){for(int i=0;i<s*50;i++){t+=20;c.tick(t,p,net,b,lid);}}
 bool cmd(const char*k){char q[60];sprintf(q,"ml %s %d 12345678",k,++n);return c.command(q,t);}};
#define T(x) do{ if(!(x)){printf("FAIL line %d: %s\n",__LINE__,#x);return 1;} k++; }while(0)
int main(){int k=0;
 {R r;T(r.c.st==ACTIVE);T(r.cmd("WARN7"));T(r.c.st==WARNING&&r.c.days==7&&!r.c.cut);T(r.cmd("lock"));r.run(14);T(!r.c.cut);r.run(2);T(r.c.cut&&r.c.st==LOCKED);
  r.run(1);r.cmd("UNLOCK");r.run(2);T(r.c.cut);r.run(8);T(!r.c.cut&&r.c.st==ACTIVE);}
 {R r;r.p=80;r.run(1);r.cmd("LOCK");r.run(500);T(!r.c.cut&&r.c.st==PENDING);r.p=45;r.run(500);T(!r.c.cut);r.p=20;r.run(17);T(!r.c.cut);r.run(2);T(r.c.cut);}
 {R r;r.cmd("LOCK");r.run(12);T(r.c.st==NOTICE);r.p=80;r.run(.1);T(r.c.st==PENDING);r.run(100);T(!r.c.cut);}
 {R r;r.cmd("LOCK");r.p=0;r.run(300);T(!r.c.cut);r.p=100;r.run(300);T(!r.c.cut);}
 {R r;r.cmd("LOCK");r.net=0;r.run(300);T(!r.c.cut);r.net=1;r.run(16);T(r.c.cut);}
 {R r;r.cmd("LOCK");r.run(16);T(r.c.cut);r.net=0;r.b=1;r.run(3);r.b=0;r.run(8);T(!r.c.cut&&r.c.st==OVERRIDE);r.cmd("LOCK");r.run(20);T(!r.c.cut);r.net=1;r.p=80;r.run(60);T(r.c.st==PENDING&&!r.c.cut);}
 {R r;r.cmd("LOCK");r.lid=1;r.run(16);T(r.c.cut&&has("TAMPER"));r.lid=0;r.run(1);T(r.c.cut);}
 {R r;r.cmd("LOCK");r.b=1;r.run(1);r.b=0;r.run(1);T(r.c.st==PENDING);}
 {R r;T(r.cmd("UNLOCK"));T(!r.c.command("ML UNLOCK 1 12345678",t)&&has("already used"));T(!r.c.command("ML LOCK 9 00000000",t));T(!r.c.command("LOCK",t));T(!r.c.command("ML LOCK",t));T(!r.c.command("ML LOCK -5 12345678",t));T(!r.c.command("ML BOOM 9 12345678",t));T(!r.c.command("ML WARN0 10 12345678",t));T(!r.c.command("",t));T(!r.c.command("ML LOCK 9 12345678 x",t));T(!r.c.command("ML LOCK 9 1",t));T(r.c.blocked);r.n=20;T(!r.cmd("LOCK"));r.run(31);T(r.cmd("LOCK"));}
 {R r;r.cmd("LOCK");r.run(17);r.cmd("UNLOCK");r.cmd("LOCK");r.run(12);T(!r.c.cut&&r.c.st==PENDING);}
 // fuzz: relay may only open after a full quiet period of standby/off with signal
 std::mt19937 g(7);long cuts=0,on=0;for(int s=0;s<3000;s++){R r;uint32_t good=t,ct=0;bool pc=0;for(int i=0;i<15000;i++){int q=g()%4000;if(q<4)r.p=g()%101;else if(q==4)r.net=g()%4;else if(q==5)r.b=!r.b;else if(q==6)r.lid=!r.lid;else if(q<10)r.cmd("LOCK");else if(q==10)r.cmd("UNLOCK");else if(q==11)r.cmd("WARN3");
  bool sf=r.p>=2&&r.p<31.5&&r.net; if(!sf&&!r.c.cut)good=t+20; r.run(.02);
  if(r.c.cut&&!pc){cuts++;ct=t;T(t-good>=QUIET_MS+NOTICE_MS-40);} if(!r.c.cut&&pc){on++;good=t;T(t-ct>=MIN_OFF_MS);} pc=r.c.cut;}}
 printf("ALL PASS %d checks, fuzz cuts=%ld restores=%ld\n",k,cuts,on);}
