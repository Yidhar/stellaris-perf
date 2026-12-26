// Random removals, appends (with address reuse) and region boundaries against the engine's plain algorithm.
#include "perf_bulk.hpp"
using namespace perf;
#include <cstdio>
#include <random>
#include <algorithm>
#include <chrono>
using P=uintptr_t;
struct Big{P key;P fn[7];P self;};   // like the engine's {object, std::function}: the last word points into the element
struct BigE{static constexpr int kStride=72,kDirect=8;static void Clear(P e){auto*b=(Big*)e;b->key=0;b->self=0;}
 static void Move(P to,P from){auto*a=(Big*)to,*b=(Big*)from;a->key=b->key;memcpy(a->fn,b->fn,56);a->self=b->self?to+8:0;b->self=0;}
 static bool Whole(P e){auto*b=(Big*)e;return b->fn[1]==b->key&&b->self==e+8;}};
template<class E,class T> int check(std::mt19937_64&g){
 int bad=0;
 for(int t=0;t<300;t++){
  std::vector<T> store(6000);struct{T*d;int cap,n;}arr{store.data(),0,0};std::vector<P> ref;P next=0x1000;
  auto add=[&]{T e{};P p=next+=0x130;e.key=p;e.fn[1]=p;if(arr.n==6000)return;arr.d[arr.n]=e;arr.d[arr.n].self=(P)&arr.d[arr.n]+8;arr.n++;ref.push_back(p);};
  for(int i=0,n=(int)(g()%2500);i<n;i++)add();
  Bulk<E> b;b.Begin((P*)&arr.d,&arr.n,true);
  for(int i=0,n=(int)(g()%2500);i<n;i++){if(g()%4==0||ref.empty())add();else{P p=ref[g()%ref.size()];ref.erase(std::find(ref.begin(),ref.end(),p));
    if(!b.Remove(p)){int to=0;for(int k=0;k<arr.n;k++)if(arr.d[k].key!=p){if(to!=k)E::Move((P)&arr.d[to],(P)&arr.d[k]);to++;}arr.n=to;b.AfterDirect();}}}
  b.End();bool same=arr.n==(int)ref.size();for(int i=0;same&&i<arr.n;i++)same=arr.d[i].key==ref[i];
  bad+=!same+(int)(b.fallbacks+b.mismatches);if(b.checked!=1)bad++;
 }
 printf("72-byte elements bad=%d\n",bad);return bad;}
int main(){
 std::mt19937_64 g(5);int bad=0;unsigned long long bulk=0,reused=0,falls=0;int wrong=0;
 for(int t=0;t<400;t++){
    struct{P* data;int cap,count;}arr;std::vector<P> store(9000),ref;P next=0x10000;std::vector<P> freed;
    arr.data=store.data();arr.count=0;
    auto add=[&]{P p;if(!freed.empty()&&g()%2){size_t i=g()%freed.size();p=freed[i];freed[i]=freed.back();freed.pop_back();}else p=next+=0x60;
        if(arr.count>=(int)store.size())return;arr.data[arr.count++]=p;ref.push_back(p);};
    for(int i=0,n=(int)(g()%4000);i<n;i++)add();
    BulkArray b;
    for(int r=0;r<4;r++){
        b.Begin((P*)&arr.data,&arr.count,t%2);
        if(g()%2)b.Begin((P*)&arr.data,&arr.count,t%2);
        int nested=b.depth;
        for(int i=0,n=(int)(g()%3000);i<n;i++){
            if(t%4>1&&g()%900==0)b.Fail();   // something the table cannot account for: back to the engine's way
            if(g()%5==0||ref.empty())add();
            else{
                P p=g()%50?ref[g()%std::min<size_t>(ref.size(),g()%3?20:100000)]:0xdead0;
                bool in=std::find(ref.begin(),ref.end(),p)!=ref.end();
                ref.erase(std::remove(ref.begin(),ref.end(),p),ref.end());
                if(!b.Remove(p)){P*e=std::remove(arr.data,arr.data+arr.count,p);arr.count=int(e-arr.data);b.AfterDirect();}
                if(in)freed.push_back(p);
            }
        }
        while(nested--)b.End();bad+=(int)((t%4>1?0:b.fallbacks)+b.mismatches);falls+=b.fallbacks;bulk+=b.batched;reused+=b.reused;
        if(arr.count!=(int)ref.size()||memcmp(arr.data,ref.data(),ref.size()*8)){bad++;wrong++;}
        for(int i=0;i<20;i++)add();
    }
    }
 bad+=check<BigE,Big>(g);
 printf("arrays wrong=%d ",wrong);printf("bulk test bad=%d bulk=%llu reused=%llu forced fallbacks=%llu\n",bad,bulk,reused,falls);
 {std::vector<P> a(300000);for(size_t i=0;i<a.size();i++)a[i]=0x10000000+i*0x60;std::vector<P> o=a;std::shuffle(o.begin(),o.end(),g);
  P*d=a.data();int n=(int)a.size();BulkArray b;auto t=std::chrono::steady_clock::now();b.Begin((P*)&d,&n,false);for(P p:o)if(!b.Remove(p)){P*e=std::remove(d,d+n,p);n=int(e-d);}b.End();
  printf("300k: %.1f ms left %d errors %llu\n",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count(),n,b.fallbacks);bad+=n!=0;}
 return bad;
}
