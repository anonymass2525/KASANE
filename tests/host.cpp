#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <vector>
#include <algorithm>
#include <chrono>
#include <limits>
#include <type_traits>
#if defined(KASANE_MSABI_TEST)
#define _WIN32 1
#define _WIN64 1
#define _M_AMD64 1
#define __stdcall __attribute__((ms_abi))
#define __declspec(x)
#elif defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <pluginterfaces/base/fplatform.h>
#undef SMTG_EXPORT_SYMBOL
#define SMTG_EXPORT_SYMBOL
#endif
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstprocesscontext.h>
using namespace Steinberg;
using namespace Steinberg::Vst;
static IPluginFactory* factory;
static PClassInfo cls[2];
static int checks=0;
#define REQUIRE(t) do{if(!(t)){fprintf(stderr,"FAIL line %d %s\n",__LINE__,#t);std::exit(1);}++checks;}while(0)
#define GOOD(x) REQUIRE((x)==kResultOk)
#define MOCK \
 uint32 PLUGIN_API addRef() override{return 1;} \
 uint32 PLUGIN_API release() override{return 1;} \
 tresult PLUGIN_API queryInterface(const TUID,void** o)override{if(o)*o=nullptr;return kNoInterface;}
struct Stream final:IBStream{
    MOCK
    std::vector<unsigned char> data;int pos=0;int chunk=7;
    tresult PLUGIN_API read(void* p,int32 n,int32* done)override{
        n=std::min({n,chunk,int(data.size())-pos});if(done)*done=n;
        if(!n)return kResultFalse;
        memcpy(p,data.data()+pos,n);pos+=n;return kResultOk;
    }
    tresult PLUGIN_API write(void* p,int32 n,int32* done)override{
        n=std::min(n,chunk);if(done)*done=n;
        auto* bytes=static_cast<unsigned char*>(p);data.insert(data.end(),bytes,bytes+n);return kResultOk;
    }
    tresult PLUGIN_API seek(int64,int32,int64*)override{return kNotImplemented;}
    tresult PLUGIN_API tell(int64* p)override{if(p)*p=pos;return kResultOk;}
};
struct Events final:IEventList{
    MOCK
    Event items[48]{};int n=0;
    int32 PLUGIN_API getEventCount()override{return n;}
    tresult PLUGIN_API getEvent(int32 i,Event& e)override{if(i<0||i>=n||i>=48)return kInvalidArgument;e=items[i];return kResultOk;}
    tresult PLUGIN_API addEvent(Event& e)override{if(n==48)return kResultFalse;items[n++]=e;return kResultOk;}
    void note(int t,int key,int v,int id=-1){
        Event e{};e.sampleOffset=t;
        if(v){e.type=Event::kNoteOnEvent;e.noteOn={0,int16(key),0,v/127.f,0,id};}
        else{e.type=Event::kNoteOffEvent;e.noteOff={0,int16(key),0,id,0};}
        GOOD(addEvent(e));
    }
    void press(int t,int key,float v,int id=-1){
        Event e{};e.sampleOffset=t;e.type=Event::kPolyPressureEvent;
        e.polyPressure={0,int16(key),v,id};GOOD(addEvent(e));
    }
};
struct Queue final:IParamValueQueue{
    MOCK
    ParamID id=0;int n=0,t[8]{};double v[8]{};
    ParamID PLUGIN_API getParameterId()override{return id;}
    int32 PLUGIN_API getPointCount()override{return n;}
    tresult PLUGIN_API getPoint(int32 i,int32& s,double& x)override{
        if(i<0||i>=n||i>=8)return kResultFalse;
        s=t[i];x=v[i];return kResultOk;
    }
    tresult PLUGIN_API addPoint(int32,double,int32&)override{return kNotImplemented;}
};
struct Params final:IParameterChanges{
    MOCK
    Queue q[16];int n=0;
    int32 PLUGIN_API getParameterCount()override{return n;}
    IParamValueQueue* PLUGIN_API getParameterData(int32 i)override{return i>=0&&i<n&&i<16?q+i:nullptr;}
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID&,int32&)override{return nullptr;}
    void set(ParamID id,double v,int t=0){
        int i=0;while(i<n&&q[i].id!=id)++i;
        if(i==n){q[i].n=0;q[i].id=id;++n;}
        int j=q[i].n++;q[i].v[j]=v;q[i].t[j]=t;
    }
};
template<class T> T* make(int idx,const TUID uid){
    void* p=nullptr;GOOD(factory->createInstance(cls[idx].cid,uid,&p));REQUIRE(p);
    return static_cast<T*>(p);
}
struct Device{
    IComponent* c=make<IComponent>(0,IComponent_iid);
    IAudioProcessor* a=nullptr;
    bool alive=false;
    Device(){
        GOOD(c->initialize(nullptr)); void* p=nullptr;GOOD(c->queryInterface(IAudioProcessor_iid,&p));
        a=static_cast<IAudioProcessor*>(p);
    }
    void start(double rate=48000,int block=512,int fmt=kSample32,int ni=2,int no=2,bool midi=true){
        SpeakerArrangement i=ni==1?SpeakerArr::kMono:SpeakerArr::kStereo;
        SpeakerArrangement o=no==1?SpeakerArr::kMono:SpeakerArr::kStereo;
        GOOD(a->setBusArrangements(&i,1,&o,1));
        GOOD(c->activateBus(kAudio,kInput,0,1));GOOD(c->activateBus(kAudio,kOutput,0,1));
        GOOD(c->activateBus(kEvent,kInput,0,midi));
        ProcessSetup setup{kRealtime,fmt,block,rate};GOOD(a->setupProcessing(setup));
        GOOD(c->setActive(1)); GOOD(a->setProcessing(1));alive=true;
    }
    void stop(){if(alive){GOOD(a->setProcessing(0));GOOD(c->setActive(0));alive=false;}}
    void set(ParamID id,double value){
        Params p;p.set(id,value); ProcessData d;d.inputParameterChanges=&p;GOOD(a->process(d));
    }
    ~Device(){stop();GOOD(c->terminate());a->release();REQUIRE(c->release()==0);}
};
template<class S> struct Block {
    ProcessData d;AudioBusBuffers input,output; Events events; Params params;
    S x[2][1024]{},y[2][1024]{}; S* src[2]{x[0],x[1]}; S* dst[2]{y[0],y[1]};
    Block(int frames=256,int ni=2,int no=2){
        d.numSamples=frames;d.numInputs=d.numOutputs=1;d.inputs=&input;d.outputs=&output;
        input.numChannels=ni;output.numChannels=no;
        if constexpr(sizeof(S)==4){input.channelBuffers32=src;output.channelBuffers32=dst;}
        else {d.symbolicSampleSize=kSample64;input.channelBuffers64=src;output.channelBuffers64=dst;}
        d.inputEvents=&events;d.inputParameterChanges=&params;
    }
    tresult process(Device& dev){auto r=dev.a->process(d);params.n=events.n=0;return r;}
    void run(Device& dev){GOOD(process(dev));}
    void tone(int pos,double rate=48000,double hz=221.){
        for(int n=0;n<d.numSamples;++n)x[0][n]=x[1][n]=S(.17*std::sin(6.28318530718*hz*(pos+n)/rate));
    }
    double rms(int start=0){
        double sum=0;
        for(int n=start;n<d.numSamples;++n)sum+=y[0][n]*y[0][n];
        return std::sqrt(sum/(d.numSamples-start));
    }
};
void inspect(){
    PFactoryInfo vendor; GOOD(factory->getFactoryInfo(&vendor));REQUIRE(!strcmp(vendor.vendor,"Metautil"));
    REQUIRE(factory->countClasses()==2);void* p=nullptr;
    GOOD(factory->queryInterface(IPluginFactory2_iid,&p));auto* f=static_cast<IPluginFactory2*>(p);
    for(int i=0;i<2;++i){
        GOOD(f->getClassInfo(i,&cls[i]));PClassInfo2 more;GOOD(f->getClassInfo2(i,&more));
        REQUIRE(!memcmp(cls[i].cid,more.cid,16)&&!strcmp(more.version,"1.5.0"));
        printf("factory %s / %s / %s\n",more.name,more.version,more.sdkVersion);
    }
    REQUIRE(!strcmp(cls[0].category,kVstAudioEffectClass)&&!strcmp(cls[1].category,kVstComponentControllerClass));
    REQUIRE(f->getClassInfo(2,&cls[1])!=kResultOk);f->release();
    auto* ctrl=make<IEditController>(1,IEditController_iid);GOOD(ctrl->initialize(nullptr));
    REQUIRE(ctrl->getParameterCount()==23);
    for(int i=0;i<23;++i){
        ParameterInfo q;GOOD(ctrl->getParameterInfo(i,q));
        for(double x:{0.,.42,1.}) {
            String128 text{};GOOD(ctrl->getParamStringByValue(q.id,x,text));double r=-1;
            GOOD(ctrl->getParamValueByString(q.id,text,r));
            REQUIRE(std::abs(ctrl->normalizedParamToPlain(q.id,r)-ctrl->normalizedParamToPlain(q.id,x))<.011);
        }
        REQUIRE((q.id==199)==bool(q.flags&ParameterInfo::kIsBypass));
        REQUIRE(ctrl->getParamNormalized(q.id)==q.defaultNormalizedValue);
    }
    GOOD(ctrl->queryInterface(IMidiMapping_iid,&p));auto* mapping=static_cast<IMidiMapping*>(p);
    ParamID id=0;GOOD(mapping->getMidiControllerAssignment(0,15,64,id));REQUIRE(id==102);
    GOOD(mapping->getMidiControllerAssignment(0,0,1,id));REQUIRE(id==141);
    REQUIRE(mapping->getMidiControllerAssignment(0,0,2,id)!=kResultOk);
    mapping->release();
    Device v;
    GOOD(v.a->queryInterface(IProcessContextRequirements_iid,&p));
    auto* requirements=static_cast<IProcessContextRequirements*>(p);
    REQUIRE(requirements->getProcessContextRequirements()==IProcessContextRequirements::kNeedTransportState);
    requirements->release();
    GOOD(v.c->setActive(0));
    TUID cid{};GOOD(v.c->getControllerClassId(cid));REQUIRE(!memcmp(cid,cls[1].cid,16));
    REQUIRE(v.c->initialize(nullptr)!=kResultOk);
    REQUIRE(v.a->getLatencySamples()==0&&v.a->getTailSamples()==kInfiniteTail);
    REQUIRE(v.c->getBusCount(kEvent,kInput)==1 && v.c->getBusCount(kEvent,kOutput)==0);
    BusInfo b{};GOOD(v.c->getBusInfo(kEvent,kInput,0,b));REQUIRE(b.channelCount==16);
    v.set(100,.25);Stream state;GOOD(v.c->getState(&state));REQUIRE(state.data.size()==344);
    GOOD(ctrl->setComponentState(&state)); REQUIRE(ctrl->getParamNormalized(100)==.25);
    v.start();v.set(100,.75);state.pos=0;GOOD(v.c->setState(&state));
    Stream fresh;GOOD(v.c->getState(&fresh));REQUIRE(fresh.data==state.data);
    state.pos=0;state.data[16]^=1;REQUIRE(v.c->setState(&state)!=kResultOk);
    state.pos=0;state.data.resize(18);REQUIRE(v.c->setState(&state)!=kResultOk);
    Stream keep;GOOD(v.c->getState(&keep));REQUIRE(keep.data==fresh.data);
    v.stop(); GOOD(v.c->terminate());GOOD(v.c->initialize(nullptr));v.start(96000);v.stop();
    GOOD(ctrl->terminate());GOOD(ctrl->initialize(nullptr));GOOD(ctrl->terminate());REQUIRE(ctrl->release()==0);
    puts("PASS classes, controller, CC64, bus, state integrity and reinitialization");
}
void robustness(){
    Device v; v.start(); Block<float> b(128);b.tone(0);
    b.d.numSamples=513;REQUIRE(b.process(v)!=kResultOk);
    b.d.numSamples=128;b.output.channelBuffers32[1]=nullptr;REQUIRE(b.process(v)!=kResultOk);
    b.dst[1]=b.y[1];b.params.set(100,.1,65);b.params.set(100,.2,8);
    REQUIRE(b.process(v)!=kResultOk);
    b.params.set(100,.1,0);b.params.q[0].n=0x7fffffff;REQUIRE(b.process(v)!=kResultOk);
    b.events.n=999999; REQUIRE(b.process(v)!=kResultOk);
    b.params.set(100,std::numeric_limits<double>::quiet_NaN());REQUIRE(b.process(v)!=kResultOk);
    b.events.note(55,48,120);b.events.note(20,50,120);REQUIRE(b.process(v)!=kResultOk);
    b.events.note(10,48,120);
    b.x[0][85]=std::numeric_limits<float>::infinity();b.x[1][43]=std::numeric_limits<float>::quiet_NaN();
    b.run(v);REQUIRE(std::isfinite(b.rms()));
    v.stop();v.start(48000,512,kSample32,2,2,false);
    b.events.note(0,55,120);b.tone(0);b.run(v);REQUIRE(b.rms()==0&&b.output.silenceFlags==3);
    b.params.set(120,1,79);b.run(v);
    for(int i=0;i<79;++i)REQUIRE(b.y[0][i]==0);
    REQUIRE(b.rms(80)>1.e-6);
    b.params.set(120,0);b.run(v);v.stop();
    v.set(199,1);v.start(44100,512,kSample64);Block<double> d(512);
    d.tone(0);d.x[1][70]=-.3;d.output.channelBuffers64=d.src;
    double val=d.x[0][91];d.run(v); REQUIRE(d.x[1][70]==-.3&&d.x[0][91]==val);
    d.input.silenceFlags=1;d.run(v);REQUIRE(d.x[0][91]==0&&d.output.silenceFlags==1);
    puts("PASS malformed input, offsets, virtual keys, inactive events, 64-bit in-place bypass and silence");
}
void holding(){
    Device v;v.start();Block<float>b;
    b.params.set(102,1);b.events.note(13,48,105,5);b.events.note(17,48,127,9);
    for(int i=0;i<20;++i){b.tone(i*256);b.run(v);}
    b.events.note(60,48,0,5);b.events.note(85,48,0,9);b.input.silenceFlags=3;
    for(int i=0;i<64;++i)b.run(v);
    REQUIRE(b.rms()>.003);
    b.params.set(102,0,40);
    for(int i=0;i<30;++i)b.run(v);
    printf("silence after release / armed %.12e\n",b.rms());
    REQUIRE(b.rms()==0);
    b.params.set(102,1);b.events.note(0,48,112,3);
    for(int i=0;i<40;++i)b.run(v);
    printf("silence after release / armed %.12e\n",b.rms());
    REQUIRE(b.rms()==0);
    b.input.silenceFlags=0;
    for(int i=0;i<22;++i){b.tone(i*256);b.run(v);}
    b.input.silenceFlags=3;for(int i=0;i<32;++i)b.run(v);
    REQUIRE(b.rms()>.005);
    b.events.press(31,48,1,3);
    for(int i=0;i<20;++i)b.run(v);
    REQUIRE(b.rms()<.00001);
    b.events.press(31,48,0,3);for(int i=0;i<30;++i)b.run(v);
    REQUIRE(b.rms()>.005);
    ProcessContext ctx{};ctx.state=ProcessContext::kPlaying;b.d.processContext=&ctx;b.run(v);
    ctx.state=0;b.run(v);REQUIRE(b.rms()==0);
    b.input.silenceFlags=0;
    b.events.note(0,60,99);
    for(int i=0;i<15;++i)b.run(v);
    REQUIRE(b.rms()>.0001);
    GOOD(v.a->setProcessing(0));GOOD(v.a->setProcessing(1));b.run(v);REQUIRE(b.rms()==0);
    puts("PASS independent note IDs, sustain, silent arming, poly pressure and stop/restart");
}
template<class T> void sweep(double rate,int frames,int ni,int no) {
    Device v; v.start(rate,frames,sizeof(T)==8?kSample64:kSample32,ni,no);
    Block<T> b(frames,ni,no); for(int i=0;i<11;++i)b.events.note(i,37+i*3,85);
    double energy=0;
    for(int j=0;j<80;++j){
        b.tone(j*frames,rate); b.run(v);
        for(int k=0;k<no;++k)for(int x=0;x<frames;++x){
            double a=b.y[k][x];if(!(std::abs(a)<1)){fprintf(stderr,"invalid audio\n");exit(1);}energy+=a*a;
        }
    }
    REQUIRE(energy>0);
}
struct Note {int t,k,v;};
std::vector<Note> notes;std::vector<short> voice;
// Hold the very same note with two contrasting formants. This detects a static chord
// carrier that merely outlives its input, without retaining the captured spectrum.
double ratioAt(int formant){
    Device v;v.set(105,0);v.set(104,0);v.start();Block<float> b(480);
    b.events.note(7,55,111,2); // 196 Hz
    double sum[2][2]{};
    for(int j=0;j<70;++j){
        b.tone(j*480,48000,formant);
        if(j==20)b.input.silenceFlags=3;
        b.run(v);
        if(j>=40)for(int k=0;k<480;++k)for(int h=0;h<2;++h){
            double phase=(j*480+k)*6.283185307179586*(h?1176:392)/48000;
            sum[h][0]+=b.y[0][k]*std::cos(phase);
            sum[h][1]+=b.y[0][k]*std::sin(phase);
        }
    }
    return 20*std::log10(std::hypot(sum[0][0],sum[0][1])/std::hypot(sum[1][0],sum[1][1]));
}
void captureTests(){
    double low=ratioAt(392),high=ratioAt(1176);
    printf("same MIDI 55, held harmonic 2 / 6: %.2f dB vs %.2f dB\n",low,high);
    REQUIRE(low>12&&high< -12);
    Device v;v.start();Block<float> b(480);
    for(int j=0;j<15;++j){b.tone(j*480);b.run(v);}
    b.input.silenceFlags=3;b.events.note(0,55,110);
    for(int j=0;j<40;++j)b.run(v);
    REQUIRE(b.rms()<1.e-10);
    b.input.silenceFlags=0;
    for(int j=0;j<25;++j){b.tone(j*480,48000,7000);b.run(v);}
    b.input.silenceFlags=3;
    for(int j=0;j<40;++j)b.run(v);
    REQUIRE(b.rms()<1.e-10);
    puts("PASS distinct stored spectra at the same pitch; no capture in silence or isolated 7 kHz test");
}
void writeAudio(const char*,const std::vector<float>&);
std::vector<float> probe(bool human){
    Device v;
    v.set(105,0);v.set(104,0);v.set(131,0);v.set(133,human?1:0);
    v.start();Block<float> b(240);b.events.note(0,69,115);
    std::vector<float> mono;double phase=0;
    for(int j=0;j<500;++j){
        for(int n=0;n<240;++n){
            double t=(j*240+n)/48000.;
            double f=t<1.6?200*(1+.0085*std::sin(6.28318530718*5*t)):300;
            phase+=6.28318530718*f/48000;
            b.x[0][n]=b.x[1][n]=float(.16*std::sin(phase)+.065*std::sin(phase*2)+.03*std::sin(phase*3));
        }
        b.run(v);for(int i=0;i<240;++i)mono.push_back(b.y[0][i]);
    }
    return mono;
}
void motion(){
    auto flat=probe(false),moved=probe(true);
    REQUIRE(flat!=moved);
    writeAudio("build/Probe0.f32",flat);writeAudio("build/Probe1.f32",moved);
    // Measure the +5 Hz sideband of a 440 Hz note in a one-second window.
    auto depth=[](const std::vector<float>& samples){
        double x=0,y=0;
        for(int k=19200;k<67200;++k){
            double a=6.28318530718*445.*k/48000.;
            x+=samples[k]*std::cos(a);y+=samples[k]*std::sin(a);
        }
        return std::hypot(x,y)/24000;
    };
    printf("FM probe: 445 Hz component, Human off %.7f, on %.7f\n",depth(flat),depth(moved));
    REQUIRE(depth(moved)>.003 && depth(flat)<.001);
    Device v;v.start();Block<float> b; b.events.note(63,48,110);
    for(int j=0;j<280;++j){
        b.tone(j*256);
        if(j==44||j==111||j==181)b.params.set(130,0,123);
        if(j==77||j==127||j==199)b.params.set(130,1,30);
        if(j==211)b.events.note(0,48,0);
        b.run(v);REQUIRE(std::isfinite(b.rms())&&b.rms()<1);
    }
    REQUIRE(b.rms()==0);
    puts("PASS live Classic / Silk changes and release");
}
void timing(bool bank=false){
    puts(bank?"REVOICE 8-note performance":"SILK 8-note performance");
    for(double rate:{48000.,96000.})for(int frames:{32,128,512}){
        Device v;if(bank)v.set(140,1); v.start(rate,frames);Block<float> b(frames);
        for(int i=0;i<8;++i)b.events.note(i,36+i*3,85);
        double us[1000];int over=0;
        for(int j=-128;j<1000;++j){
            b.tone((j+128)*frames,rate);
            auto a=std::chrono::steady_clock::now();
            b.run(v);
            auto end=std::chrono::steady_clock::now();
            if(j>=0){
                us[j]=std::chrono::duration<double,std::micro>(end-a).count();
                if(us[j]>1.e6*frames/rate)++over;
            }
        }
        std::sort(us,us+1000);
        printf("8 voices %.0f Hz / %d frames: p50 %.1f, p95 %.1f, max %.1f, budget %.1f us, over %d/1000\n",
               rate,frames,us[499],us[949],us[999],1.e6*frames/rate,over);
    }
}
void readFiles(bool second=false){
    notes.clear();
    auto* wav=fopen(second?"examples/AfterSky-Voice.wav":"examples/Aoi-Sora-Voice.wav","rb");REQUIRE(wav);
    voice.resize(second?720000:360000);REQUIRE(!fseek(wav,44,SEEK_SET));
    REQUIRE(fread(voice.data(),2,voice.size(),wav)==voice.size());fclose(wav);
    auto* data=fopen(second?"examples/after-sky.txt":"examples/score.txt","r");REQUIRE(data);Note n{};
    while(fscanf(data,"%d%d%d",&n.t,&n.k,&n.v)==3)notes.push_back(n);
    fclose(data);REQUIRE(notes.size()==(second?86:16));
}
template<class T> std::vector<float> render(double memory,int frames,int solo=0,bool legacy=false,double width=-1,double focus=-1){
    Device v;
    if(legacy){
        FILE* file=fopen("ref/KSNE-v1.bin","rb");REQUIRE(file);
        Stream s;s.data.resize(72);REQUIRE(fread(s.data.data(),1,72,file)==72);fclose(file);
        GOOD(v.c->setState(&s));s.pos=0;
        auto* ctrl=make<IEditController>(1,IEditController_iid);GOOD(ctrl->initialize(nullptr));
        GOOD(ctrl->setComponentState(&s));REQUIRE(ctrl->getParamNormalized(130)==0);
        GOOD(ctrl->terminate());ctrl->release();
        s.pos=0;s.data.back()^=1;REQUIRE(v.c->setState(&s)!=kResultOk);
    }
    if(width>=0)v.set(131,width);
    if(focus>=0)v.set(132,focus);
    v.set(100,memory);v.start(48000,frames,sizeof(T)==8?kSample64:kSample32);
    Block<T> b(frames);std::vector<float> dst;
    for(int start=0;start<int(voice.size());start+=frames){
        int length=std::min(frames,int(voice.size())-start); b.d.numSamples=length;
        for(int i=0;i<length;++i)b.x[0][i]=b.x[1][i]=T(voice[i+start]/32768.);
        for(auto n:notes)if(n.t>=start&&n.t<start+length&&(!solo||solo==n.k))b.events.note(n.t-start,n.k,n.v);
        b.run(v);
        for(int i=0;i<length;++i){dst.push_back(float(b.y[0][i]));dst.push_back(float(b.y[1][i]));}
    }
    return dst;
}
double rms(const std::vector<float>& y,double from,double to){
    double s=0;int begin=int(from*96000+.5),end=int(to*96000+.5);
    for(int j=begin;j<end;++j)s+=double(y[j])*y[j];
    return std::sqrt(s/(end-begin));
}
void writeAudio(const char* file,const std::vector<float>& samples){
    FILE* out=fopen(file,"wb");REQUIRE(out);REQUIRE(fwrite(samples.data(),sizeof(float),samples.size(),out)==samples.size());fclose(out);
}
void music(){
    readFiles();
    auto live=render<float>(0,128), held=render<float>(1,128);
    const double a=rms(live,4.85,5.05),b=rms(held,4.85,5.05);
    printf("post-input RMS live=%.9f hold=%.9f\n",a,b);
    REQUIRE(a<.000001&&b>.002&&rms(held,6.65,7.49)==0);
    REQUIRE(held==render<float>(1,511));
    REQUIRE(held==render<double>(1,64));
    REQUIRE(live==render<float>(0,257));
    auto classic=render<float>(1,128,0,true);
    REQUIRE(classic!=held);
    writeAudio("build/Classic.f32",classic);
    writeAudio("build/ClassicLive.f32",render<float>(0,128,0,true));
    auto mono=render<float>(1,128,0,false,0);
    for(size_t n=0;n<mono.size();n+=2)if(mono[n]!=mono[n+1]){puts("Width 0 must be dual mono");exit(1);}
    writeAudio("build/Narrow.f32",mono);
    writeAudio("build/NoFocus.f32",render<float>(1,128,0,false,-1,0));
    writeAudio("build/Live.f32",live);writeAudio("build/Held.f32",held);
    for(int k:{48,55,62}){
        auto solo=render<float>(1,512,k);REQUIRE(rms(solo,4.85,5.05)>.002);
        char name[48];std::snprintf(name,sizeof(name),"build/Voice%d.f32",k);writeAudio(name,solo);
        std::snprintf(name,sizeof(name),"build/Old%d.f32",k);writeAudio(name,render<float>(1,512,k,true));
    }
    readFiles(true);
    auto song=render<float>(1,128);
    REQUIRE(song==render<float>(1,511));REQUIRE(rms(song,12.7,12.9)>.001);
    REQUIRE(rms(song,14.6,14.99)==0);
    writeAudio("build/AfterSky.f32",song);
    writeAudio("build/AfterSky05.f32",render<float>(1,128,0,true));
    puts("PASS render identical at different block sizes / 32-bit and 64-bit I/O; held notes sound without input");
}
#if defined(KASANE_MSABI_TEST)
extern "C" bool PLUGIN_API InitDll();
extern "C" bool PLUGIN_API ExitDll();
#endif
#include "RevoiceTests.h"
#include "WindowsViewTests.h"
int main(int argc,char** argv){
#if defined(_WIN32) && !defined(KASANE_MSABI_TEST)
    if(argc!=2){puts("Pass the inner KASANE.vst3 file path");return 2;}
    HMODULE lib=LoadLibraryA(argv[1]);REQUIRE(lib);
    using Fn=bool(PLUGIN_API*)();
    auto enter=reinterpret_cast<Fn>(GetProcAddress(lib,"InitDll"));
    auto finish=reinterpret_cast<Fn>(GetProcAddress(lib,"ExitDll"));
    auto get=reinterpret_cast<GetFactoryProc>(GetProcAddress(lib,"GetPluginFactory"));
    REQUIRE(enter&&finish&&get&&enter());factory=get();
    puts("Windows native LoadLibrary host");
#else
    (void)argc;(void)argv;
#if defined(KASANE_MSABI_TEST)
    puts("Linux x86-64 host, Microsoft x64 ABI object");REQUIRE(InitDll());
#else
    puts("Linux native host");
#endif
    factory=GetPluginFactory();
#endif
    REQUIRE(factory);inspect();robustness();holding();
    int cases=0;
    for(double r:{44100.,48000.,88200.,96000.,192000.})
        for(int frames:{32,64,128,512})
            for(int channels:{11,12,22}){
                sweep<float>(r,frames,channels/10,channels%10);sweep<double>(r,frames,channels/10,channels%10);cases+=2;
            }
    printf("PASS %d rate / block / audio layout / precision combinations\n",cases);
    captureTests();music();motion();revoiceTests();demoTests();
#if !defined(KASANE_SANITIZE)
    timing();timing(true);
#endif
#if defined(_WIN32) && !defined(KASANE_MSABI_TEST)
    editorTests();
#endif
    factory->release();
#if defined(KASANE_MSABI_TEST)
    REQUIRE(ExitDll());
#elif defined(_WIN32)
    REQUIRE(finish());REQUIRE(FreeLibrary(lib));
#endif
    printf("ALL PASS (%d assertions including process calls)\n",checks);return 0;
}
