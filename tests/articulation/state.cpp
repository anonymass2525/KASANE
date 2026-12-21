// Exercise only the actual KSNE routines extracted from Support.h. No SDK.
// This in-memory byte stream deliberately returns short reads and writes.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include "Engine.h"
namespace kasane {
using tresult=int;
using int32=int32_t;
constexpr int kResultOk=0,kResultFalse=1,kInvalidArgument=2;
struct IBStream {
    std::vector<unsigned char> raw;
    size_t pos=0;
    tresult read(void* p,int32 n,int32* done){
        *done=std::min({n,7,int(raw.size()-pos)});
        if(*done)std::memcpy(p,raw.data()+pos,*done);
        pos+=*done;return kResultOk;
    }
    tresult write(void* p,int32 n,int32* done){
        auto b=static_cast<unsigned char*>(p);
        *done=std::min(n,7);raw.insert(raw.end(),b,b+*done);return kResultOk;
    }
};
#include "codec.inc"
}
int main(int argc,char**argv){
    using namespace kasane;
    assert(argc==4);
    for(int i=1;i<=3;++i){
        IBStream in;
        std::ifstream f(argv[i],std::ios::binary);
        assert(f);
        in.raw.assign(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());
        assert(in.raw.size()==(i==1?72u:i==2?88u:344u));
        Engine e;
        assert(load(&in,e.p,e.recall.bank)==kResultOk);
        assert(e.p[Write]==0);
        if(i==1)assert(e.p[Silk]==0);
        if(i<3)assert(e.p[Revoice]==0 && e.recall.bank.mask()==0);
        if(i==3)assert(e.recall.bank.mask()==7);
        IBStream out;
        assert(save(&out,e.p,e.recall.bank)==kResultOk && out.raw.size()==344);
        if(i==3)assert(out.raw==in.raw);
        auto prev=e.recall.bank;
        in.raw.back()^=4;in.pos=0;
        assert(load(&in,e.p,e.recall.bank)!=kResultOk);
        in.raw.pop_back();in.pos=0;
        assert(load(&in,e.p,e.recall.bank)!=kResultOk);
        assert(std::memcmp(&prev,&e.recall.bank,sizeof(prev))==0);
        std::fwrite(out.raw.data(),1,out.raw.size(),stdout);
    }
}
