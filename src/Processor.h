#pragma once
#include "Support.h"
namespace kasane {
struct Automation {
    struct Point { double value; int32 pos; };
    struct Lane { int index,begin,end,from; double start; };
    struct Note { int pos,kind,channel,key,id; float amount; };
    Point points[8192]; Note notes[2048]; Lane lanes[Count];
    int laneCount,noteCount,next;
    bool collect(ProcessData& d,bool midi) {
        laneCount=noteCount=next=0;
        int end=d.numSamples>0?d.numSamples:1;
        auto* c=d.inputParameterChanges;
        const int qs=c?c->getParameterCount():0;
        if(qs<0||qs>256)return false;
        int taken=0; unsigned mask=0;
        for(int j=0;j<qs;++j) {
            auto* q=c->getParameterData(j); if(!q)return false;
            int k=indexOf(q->getParameterId());if(k<0||k==Status)continue;
            int n=q->getPointCount(); if(n<0||n>8192-taken||(mask&(1u<<k)))return false;
            if(!n)continue;
            mask|=1u<<k;
            lanes[laneCount++]={k,taken,taken+n,-1,0};
            int previous=-1;
            for(int t=0;t<n;++t) {
                auto& p=points[taken++];
                if(q->getPoint(t,p.pos,p.value)!=kResultOk||!valid(p.value)
                   ||p.pos<previous||p.pos<0||p.pos>=end)return false;
                previous=p.pos;
            }
        }
        auto* e=midi?d.inputEvents:nullptr;
        int n=e?e->getEventCount():0,prev=-1;
        if(n<0||n>2048)return false;
        for(int i=0;i<n;++i){
            Event ev{};
            if(e->getEvent(i,ev)!=kResultOk||ev.sampleOffset<prev||ev.sampleOffset<0||ev.sampleOffset>=end)return false;
            prev=ev.sampleOffset;if(ev.busIndex!=0)continue;
            switch(ev.type) {
            case Event::kNoteOnEvent:{
                const auto& a=ev.noteOn;
                notes[noteCount++]={prev,1,a.channel,a.pitch,a.noteId,a.velocity};break;}
            case Event::kNoteOffEvent:{
                const auto& a=ev.noteOff;
                notes[noteCount++]={prev,0,a.channel,a.pitch,a.noteId,0};break;}
            case Event::kPolyPressureEvent:{
                const auto& a=ev.polyPressure;
                if(valid(a.pressure))notes[noteCount++]={prev,2,a.channel,a.pitch,a.noteId,a.pressure};
                break;}
            default:break;
            }
        }
        return true;
    }
    void begin(const Engine& e){for(int i=0;i<laneCount;++i)lanes[i].start=e.p[lanes[i].index];}
    void tick(int t,Engine& engine){
        for(int i=0;i<laneCount;++i) {
            auto& q=lanes[i];
            if(q.begin>=q.end) continue;
            int k=q.index;
            while(q.begin<q.end && points[q.begin].pos==t){
                q.from=t;q.start=points[q.begin++].value;
                engine.parameter(k,q.start);
            }
            if(q.begin<q.end && !spec[k].steps && t>q.from) {
                auto& b=points[q.begin];
                double r=double(t-q.from)/(b.pos-q.from);
                engine.parameter(k,q.start+(b.value-q.start)*r);
            }
        }
        while(next<noteCount && notes[next].pos==t) {
            auto& n=notes[next++];
            if(n.kind==1)engine.noteOn(n.channel,n.key,n.id,n.amount);
            else if(n.kind==0)engine.noteOff(n.channel,n.key,n.id);
            else engine.pressure(n.channel,n.key,n.id,n.amount);
        }
    }
};
class Processor final : public IComponent, public IAudioProcessor, public IProcessContextRequirements {
    Engine e; Automation lanes; Shared parameters;
    uint32_t rev=0;
    bool init=false,setup=false,active=false,running=false;
    bool in=false,out=false,midi=false,wasPlaying=false;
    int nIn=2,nOut=2;
    ProcessSetup settings{};
    int lastStatus=-1;
    void pull(){
        if(parameters.updated(rev)&&parameters.snapshot(e.p,rev,e.recall.bank)){
            e.recall.changed=false;
            lastStatus=-1;
            e.reset();
        }
    }
    static int channels(SpeakerArrangement a){
        return a==SpeakerArr::kStereo?2:a==SpeakerArr::kMono?1:0;
    }
    template<class S> static S safe(S v){return v>=S(-1.e30)&&v<=S(1.e30)?v:S(0);}
    template<class S> static S compose(S dry,float wet,float mix){
        if(mix==0)return dry;
        if(mix==1)return S(wet);
        return (1-S(mix))*dry+S(mix)*S(wet);
    }
    template<class S> void render(ProcessData& d,S** src,S** dst) {
        uint64 silence=uint64((1<<nOut)-1);
        uint64 muted=src?d.inputs[0].silenceFlags:3;
        for(int i=0;i<d.numSamples;++i){
            if(lanes.laneCount||lanes.next<lanes.noteCount)lanes.tick(i,e);
            S l=src&&!(muted&1)?safe(src[0][i]):S(0);
            S r=nIn==1?l:(src&&!(muted&2)?safe(src[1][i]):S(0));
            auto y=e.tick(float(l),float(r));
            if(dst){
                S a=compose(l,nOut==1?.5f*(y.l+y.r):y.l,e.mix());
                dst[0][i]=a;
                if(a!=0)silence&=~uint64(1);
                if(nOut==2){
                    S b=compose(r,y.r,e.mix());
                    dst[1][i]=b;
                    if(b!=0)silence&=~uint64(2);
                }
            }
        }
        if(dst)d.outputs[0].silenceFlags=silence;
    }
    static bool buffers(AudioBusBuffers* b,int n,int sample) {
        if(!b||b->numChannels!=n)return false;
        if(sample==kSample32){
            if(!b->channelBuffers32)return false;
            for(int i=0;i<n;++i)if(!b->channelBuffers32[i])return false;
        }else{
            if(!b->channelBuffers64)return false;
            for(int i=0;i<n;++i)if(!b->channelBuffers64[i])return false;
        }
        return true;
    }
public:
    KASANE_REFS(Processor)
    tresult PLUGIN_API queryInterface(const TUID id,void** ptr)override{
        if(!ptr)return kInvalidArgument;
        *ptr=nullptr;
        if(equalID(id,IComponent_iid)||equalID(id,FUnknown_iid)||equalID(id,IPluginBase_iid))
            *ptr=static_cast<IComponent*>(this);
        else if(equalID(id,IAudioProcessor_iid)) *ptr=static_cast<IAudioProcessor*>(this);
        else if(equalID(id,IProcessContextRequirements_iid)) *ptr=static_cast<IProcessContextRequirements*>(this);
        else return kNoInterface;
        addRef(); return kResultOk;
    }
    tresult PLUGIN_API initialize(FUnknown*)override{
        if(init)return kResultFalse;
        init=true; nIn=nOut=2;
        for(int i=0;i<Count;++i)e.p[i]=spec[i].initial;
        e.recall.bank.defaults();e.recall.changed=false;lastStatus=-1;
        parameters.restore(e.p,e.recall.bank);parameters.snapshot(e.p,rev,e.recall.bank);
        e.prepare(48000);return kResultOk;
    }
    tresult PLUGIN_API terminate()override{
        if(!init)return kResultFalse;
        init=setup=active=running=in=out=midi=wasPlaying=false;
        return kResultOk;
    }
    tresult PLUGIN_API getControllerClassId(TUID dest)override{
        if(!dest)return kInvalidArgument;
        for(int i=0;i<16;++i)dest[i]=controllerID[i];
        return kResultOk;
    }
    tresult PLUGIN_API setIoMode(IoMode)override{return kResultOk;}
    int32 PLUGIN_API getBusCount(MediaType type,BusDirection dir)override{
        if(!init)return 0;
        return (type==kAudio&&(dir==kInput||dir==kOutput)) || (type==kEvent&&dir==kInput)?1:0;
    }
    tresult PLUGIN_API getBusInfo(MediaType type,BusDirection dir,int32 index,BusInfo& info)override{
        if(index||!getBusCount(type,dir))return kInvalidArgument;
        info={};info.mediaType=type;info.direction=dir;info.busType=kMain;
        info.flags=BusInfo::kDefaultActive;info.channelCount=type==kEvent?16:dir==kInput?nIn:nOut;
        unicode(info.name,type==kEvent?"Keys":dir==kInput?"Voice":"KASANE");
        return kResultOk;
    }
    tresult PLUGIN_API getRoutingInfo(RoutingInfo&,RoutingInfo&)override{return kNotImplemented;}
    tresult PLUGIN_API activateBus(MediaType type,BusDirection dir,int32 index,TBool state)override{
        if(index||!getBusCount(type,dir)||active)return kResultFalse;
        if(type==kEvent){midi=state!=0;if(!midi)e.clearMidi();}
        else if(dir==kInput)in=state!=0;else out=state!=0;
        return kResultOk;
    }
    tresult PLUGIN_API setActive(TBool state)override{
        if(!init||(state&&!setup))return kNotInitialized;
        // A host may finish teardown after an earlier deactivation or reinitialization.
        if(active==(state!=0))return state?kResultFalse:kResultOk;
        active=state!=0; running=wasPlaying=false;pull();e.reset();
        return kResultOk;
    }
    tresult PLUGIN_API setState(IBStream* s)override{
        double tmp[Count];VowelBank bank;
        if(load(s,tmp,bank)!=kResultOk)return kResultFalse;
        parameters.restore(tmp,bank);return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* s)override{
        double tmp[Count];uint32_t epoch;VowelBank bank;
        for(int tries=0;tries<4;++tries){
            if(parameters.snapshot(tmp,epoch,bank))return save(s,tmp,bank);
        }
        return kResultFalse;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* i,int32 ni,SpeakerArrangement* o,int32 no)override{
        if(!init||active||ni!=1||no!=1||!i||!o)return kResultFalse;
        int a=channels(i[0]),b=channels(o[0]);
        if(!a||!b||a>b)return kResultFalse;
        nIn=a;nOut=b;return kResultOk;
    }
    tresult PLUGIN_API getBusArrangement(BusDirection dir,int32 index,SpeakerArrangement& a)override{
        if(index||!getBusCount(kAudio,dir))return kInvalidArgument;
        a=(dir==kInput?nIn:nOut)==2?SpeakerArr::kStereo:SpeakerArr::kMono;
        return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 f)override{
        return f==kSample32||f==kSample64?kResultTrue:kResultFalse;
    }
    uint32 PLUGIN_API getLatencySamples()override{return 0;}
    uint32 PLUGIN_API getProcessContextRequirements()override{return kNeedTransportState;}
    uint32 PLUGIN_API getTailSamples()override{return kInfiniteTail;}
    tresult PLUGIN_API setupProcessing(ProcessSetup& s)override{
        if(!init||active||canProcessSampleSize(s.symbolicSampleSize)!=kResultTrue||
           !(s.sampleRate>=22050.&&s.sampleRate<=192000.)||s.maxSamplesPerBlock<1||
           s.maxSamplesPerBlock>1048576||s.processMode<kRealtime||s.processMode>kOffline)return kResultFalse;
        settings=s;pull();e.prepare(s.sampleRate);setup=true;return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool state)override{
        if(!active)return kNotInitialized;
        if(running!=(state!=0)){running=state!=0;wasPlaying=false;pull();e.reset();}
        return kResultOk;
    }
    tresult PLUGIN_API process(ProcessData& d)override{
        if(!init||d.numSamples<0||d.numInputs<0||d.numOutputs<0||d.numInputs>1||d.numOutputs>1)return kInvalidArgument;
        bool flush=d.numSamples==0 || (!d.numInputs&&!d.numOutputs)
                   ||(d.numInputs==1&&d.inputs&&d.inputs->numChannels==0&&
                     d.numOutputs==1&&d.outputs&&d.outputs->numChannels==0);
        if(d.numSamples>0 && (!setup||d.numSamples>settings.maxSamplesPerBlock))return kInvalidArgument;
        if(!flush && (!active || !running || d.symbolicSampleSize!=settings.symbolicSampleSize ||
           (out&&(!d.numOutputs||!buffers(d.outputs,nOut,d.symbolicSampleSize))) ||
           (in&&(!d.numInputs||!buffers(d.inputs,nIn,d.symbolicSampleSize)))))return kInvalidArgument;
        if(!lanes.collect(d,midi))return kInvalidArgument;
        ScopedAudioFP fp;
        pull();
        if(d.processContext&&!flush) {
            bool playing=(d.processContext->state&ProcessContext::kPlaying)!=0;
            if(wasPlaying&&!playing)e.reset();
            wasPlaying=playing;
        }
        lanes.begin(e);
        if(flush) {
            int len=d.numSamples>0?d.numSamples:1;
            for(int i=0;i<len;++i)lanes.tick(i,e);
        }else if(d.symbolicSampleSize==kSample32)
            render<float>(d,in?d.inputs->channelBuffers32:nullptr,out?d.outputs->channelBuffers32:nullptr);
        else render<double>(d,in?d.inputs->channelBuffers64:nullptr,out?d.outputs->channelBuffers64:nullptr);
        if(e.recall.changed){
            parameters.publish(rev,e.recall.bank);
            e.recall.changed=false;
        }
        int status=int(e.recall.custom)+(e.recall.done?8:0);
        if(status!=lastStatus && d.outputParameterChanges && d.numSamples>0){
            int32 idx=0;
            ParamID id=spec[Status].id;
            auto* q=d.outputParameterChanges->addParameterData(id,idx);
            if(q&&q->addPoint(d.numSamples-1,status/15.,idx)==kResultOk)lastStatus=status;
        }
        for(int i=0;i<lanes.laneCount;++i){
            int k=lanes.lanes[i].index;parameters.edit(rev,k,e.p[k]);
        }
        return kResultOk;
    }
};
} // namespace
