// Run with g++ -std=c++17 -fsyntax-only tests/StoreWindowChecks.cpp
#include "../src/StoreWindow.h"

namespace {
constexpr bool timing(){
    StoreWindow w;
    float bands[40]{.25f,.5f};
    int checks=0;
    for(int i=1;i<=80;++i){
        bool saved=w.push(true,.5f,bands,[&]{++checks;return true;});
        if(saved!=(i==80)||checks!=(i>16?(i-16)/16:0))return false;
    }
    return w.sum[0]==16&&w.sum[1]==64;
}

constexpr bool interruption(int badTick){
    StoreWindow w;
    float bands[40]{1};
    for(int i=1;i<=80;++i)
        if(w.push(true,1,bands,[i,badTick]{return i!=badTick;}))return false;

    // Releasing STORE or changing slots discards the whole candidate.
    w.reset();
    bands[0]=0;
    bands[1]=1;
    for(int i=1;i<=80;++i)
        if(w.push(true,1,bands,[]{return true;})!=(i==80))return false;
    return w.sum[0]==0&&w.sum[1]==64;
}

constexpr bool drift(){
    StoreWindow w;
    float bands[40]{1};
    for(int i=0;i<80;++i){
        // Small steps individually. The endpoints differ by over 7 degrees.
        if(i>=16)bands[1]=.03f*((i-16)/8);
        if(w.push(true,1,bands,[]{return true;}))return false;
    }
    return true;
}

constexpr bool retryWeight(){
    StoreWindow w;
    float bands[40]{1};
    for(int i=0;i<32;++i)
        if(w.push(true,1,bands,[]{return false;}))return false;
    for(int i=1;i<=80;++i)
        if(w.push(true,1,bands,[]{return true;})!=(i==80))return false;
    // The first 16 amplitude weights are 1/16, 2/16, ... 16/16.
    return w.sum[0]==48.f+1496.f/256;
}

constexpr bool dropout(bool clean,float peak){
    StoreWindow w;
    float bands[40]{1};
    for(int i=0;i<79;++i)
        if(w.push(true,1,bands,[]{return true;}))return false;
    if(w.push(clean,peak,bands,[]{return true;}))return false;
    for(int i=1;i<=80;++i)
        if(w.push(true,1,bands,[]{return true;})!=(i==80))return false;
    return w.sum[0]==64;
}

static_assert(timing());
static_assert(interruption(32)&&interruption(48)&&interruption(64)&&interruption(80));
static_assert(drift());
static_assert(retryWeight());
static_assert(dropout(false,1)&&dropout(true,.0009f));
}
