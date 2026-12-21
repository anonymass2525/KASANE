#pragma once
// End-to-end tests through the public VST interfaces. No engine headers here.
struct Feedback final:IParameterChanges,IParamValueQueue {
    MOCK
    double value=-1;
    int32 PLUGIN_API getParameterCount()override{return 0;}
    IParamValueQueue* PLUGIN_API getParameterData(int32)override{return nullptr;}
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID& id,int32& idx)override{
        REQUIRE(id==144);idx=0;return this;
    }
    ParamID PLUGIN_API getParameterId()override{return 144;}
    int32 PLUGIN_API getPointCount()override{return 0;}
    tresult PLUGIN_API getPoint(int32,int32&,double&)override{return kResultFalse;}
    tresult PLUGIN_API addPoint(int32 at,double v,int32& idx)override{
        REQUIRE(at>=0);idx=0;value=v;return kResultOk;
    }
    int state()const{return int(value*15+.5);}
};
Stream saveState(Device& device){
    Stream s;GOOD(device.c->getState(&s));REQUIRE(s.data.size()==344);return s;
}
void recallState(Device& d,Stream& state){state.pos=0;GOOD(d.c->setState(&state));}

std::vector<float> playBank(Stream state,double pos,double span,int key,bool classic=false){
    Device d;recallState(d,state);
    d.set(140,1);d.set(141,pos);d.set(142,span);
    d.set(130,classic?0:1);d.set(131,0);d.set(105,0);
    d.start();Block<float>b(480);b.input.silenceFlags=3;
    b.events.note(37,key,111);
    std::vector<float> result;
    for(int j=0;j<60;++j){
        b.run(d);
        if(j==0)for(int i=0;i<=37;++i)REQUIRE(b.y[0][i]==0);
        result.insert(result.end(),b.y[0],b.y[0]+480);
    }
    if(key<64)REQUIRE(b.rms()>.005);
    else REQUIRE(b.rms()==0);
    return result;
}

double component(const std::vector<float>& samples,double hz){
    double x=0,y=0;
    for(size_t i=4800;i<samples.size();++i){
        double a=6.283185307179586*hz*i/48000.;
        x+=samples[i]*std::cos(a);y+=samples[i]*std::sin(a);
    }
    return std::hypot(x,y);
}
double balance(const std::vector<float>& v){return 20*std::log10(component(v,392)/component(v,1176));}

// A voiced sound with a fading third harmonic has a stable pitch but a
// changing spectral envelope. Keep the old slot until the change is over.
void testStoreTransition(){
    Device d;
    auto initial=saveState(d);
    d.start();
    Block<float> b(480);
    Feedback meter;
    b.d.outputParameterChanges=&meter;
    b.params.set(143,1./6.);
    for(int block=0;block<20;++block){
        for(int i=0;i<480;++i){
            double t=(block*480+i)/48000.;
            double phase=6.283185307179586*392*t;
            double fade=std::min(1.,std::max(0.,(.060-t)/.025));
            b.x[0][i]=b.x[1][i]=float(.16*(std::cos(phase)+.42*fade*std::cos(3*phase)));
        }
        b.run(d);
        if(block==9)REQUIRE(meter.state()==0&&saveState(d).data==initial.data);
    }
    REQUIRE(meter.state()==9&&saveState(d).data!=initial.data);
}

void revoiceTests(){
    testStoreTransition();
    // 88 bytes saved by the v1.0.0 processor with factory settings.
    Stream old;old.data={
        75,83,78,69,2,0,0,0,18,0,0,0,128,150,152,0,64,75,76,0,0,0,0,0,
        192,48,70,0,128,88,79,0,224,103,53,0,128,132,30,0,64,75,76,0,128,150,152,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,128,150,152,0,192,4,119,0,
        192,4,119,0,192,154,94,0,46,162,3,181};
    Device d;
    Stream initial=saveState(d);d.set(140,1);recallState(d,old);
    REQUIRE(saveState(d).data==initial.data);
    auto* ctrl=make<IEditController>(1,IEditController_iid);GOOD(ctrl->initialize(nullptr));
    old.pos=0;GOOD(ctrl->setComponentState(&old));REQUIRE(ctrl->getParamNormalized(140)==0);
    d.start();Block<float>b(480);Feedback meter;b.d.outputParameterChanges=&meter;
    b.params.set(143,1./6.,117);
    for(int i=0;i<20;++i)b.run(d);
    REQUIRE(meter.state()==0&&saveState(d).data==initial.data);
    for(int i=0;i<20;++i){b.tone(i*480,48000,7000);b.run(d);}
    REQUIRE(saveState(d).data==initial.data);
    for(int i=0;i<22;++i){b.tone(i*480,48000,392);b.run(d);}
    REQUIRE(meter.state()==9);Stream first=saveState(d);REQUIRE(first.data!=initial.data);
    for(int i=0;i<20;++i){b.tone(i*480,48000,1176);b.run(d);}
    REQUIRE(saveState(d).data==first.data); // one capture per arm
    b.params.set(143,2./6.,31);
    for(int i=0;i<18;++i){b.tone(i*480,48000,1176);b.run(d);}
    REQUIRE(meter.state()==11);
    b.params.set(143,.5);
    for(int i=0;i<20;++i){b.tone(i*480,48000,784);b.run(d);}
    REQUIRE(meter.state()==15);
    Stream learned=saveState(d);
    GOOD(ctrl->setComponentState(&learned));
    REQUIRE(ctrl->getParamNormalized(143)==0 && int(15*ctrl->getParamNormalized(144)+.5)==7);
    GOOD(ctrl->terminate());ctrl->release();
    d.stop();d.start(96000);
    REQUIRE(saveState(d).data==learned.data);
    d.stop();d.start();
    auto check=learned;check.data[176]^=2;check.pos=0;
    REQUIRE(d.c->setState(&check)!=kResultOk);
    REQUIRE(saveState(d).data==learned.data);
    d.set(143,4./6.);d.set(143,5./6.);d.set(143,1.);d.set(143,0);
    REQUIRE(saveState(d).data==initial.data);
    recallState(d,learned);REQUIRE(saveState(d).data==learned.data);
    auto a=playBank(learned,0,0,55),o=playBank(learned,.5,0,55),i=playBank(learned,1,0,55);
    REQUIRE(balance(a)>12&&balance(o)<-12&&component(i,784)>4*component(i,392));
    REQUIRE(a==playBank(saveState(d),0,0,55));
    REQUIRE(playBank(learned,.5,1,48)==playBank(learned,0,0,48));
    REQUIRE(playBank(learned,.5,1,62)==playBank(learned,1,0,62));
    REQUIRE(o==playBank(learned,.5,1,55));
    REQUIRE(balance(playBank(learned,0,0,55,true))>12);
    playBank(learned,0,1,64);
    auto midway=playBank(learned,.25,0,55);
    double m=component(midway,784)/(component(midway,392)+component(midway,1176));
    printf("Revoice MIDI 55 H2/H6: I %.2f dB, II %.2f dB; midpoint H4/(H2+H6) %.3f\n",
           balance(a),balance(o),m);
    REQUIRE(m>.45);
    for(double rate:{44100.,48000.,96000.,192000.}){
        Device z;z.start(rate);Block<float> block(512);block.params.set(143,1./6.);
        for(int n=0;n<int(.23*rate/512);++n){block.tone(n*512,rate,220);block.run(z);}
        REQUIRE(saveState(z).data!=initial.data);
        block.params.set(143,0);block.params.set(140,1);block.input.silenceFlags=3;
        block.events.note(9,53,120,4);
        for(int n=0;n<int(.18*rate/512);++n)block.run(z);
        REQUIRE(block.rms()>.002);
        block.events.press(7,53,1,4);
        for(int n=0;n<int(.2*rate/512);++n)block.run(z);
        REQUIRE(block.rms()<.00001);
        block.events.press(18,53,0,4);
        for(int n=0;n<int(.15*rate/512);++n)block.run(z);
        REQUIRE(block.rms()>.002);
        block.events.note(13,53,0,4);
        for(int n=0;n<int(.16*rate/512);++n)block.run(z);
        REQUIRE(block.rms()==0);
    }
    puts("PASS REVOICE capture, silence/hiss rejection, slots, spectral motion, old state, CRC, restore, split and poly pressure");
}

// 96 bpm. Eight beats to sing and learn, then 16 beats with no audio input.
template<class T> std::vector<float> demo(int frames){
    readFiles();
    std::vector<Note> notes15;
    FILE* f=fopen("examples/Revoice-notes.txt","r");REQUIRE(f);
    Note n{};
    while(fscanf(f,"%d%d%d",&n.t,&n.k,&n.v)==3)notes15.push_back(n);
    fclose(f);REQUIRE(notes15.size()==68);
    struct Control {int frame;ParamID id;int value;};
    std::vector<Control> motion;
    f=fopen("examples/Revoice-controls.txt","r");REQUIRE(f);
    Control ctl{};
    while(fscanf(f,"%d%u%d",&ctl.frame,&ctl.id,&ctl.value)==3)motion.push_back(ctl);
    fclose(f);REQUIRE(motion.size()>300);
    Device v;
    v.set(140,1);v.set(142,.74);v.set(106,.42);
    v.start(48000,frames,sizeof(T)==8?kSample64:kSample32);
    Block<T> b(frames);std::vector<float> audio;
    double previous=.5;
    for(int start=0;start<720000;start+=frames){
        auto within=[&](int at){return at>=start&&at<start+b.d.numSamples;};
        b.d.numSamples=std::min(frames,720000-start);
        b.input.silenceFlags=start>=240000?3:0;
        for(int j=0;j<b.d.numSamples;++j)
            b.x[0][j]=b.x[1][j]=start+j<240000?T(voice[start+j]/32768.):T(0);
        for(auto e:notes15)if(within(e.t))b.events.note(e.t-start,e.k,e.v);
        for(auto e:motion)if(within(e.frame)){
            int t=e.frame-start;
            if(e.id==141){
                if(t>0)b.params.set(141,previous,t-1);
                previous=e.value/127.;b.params.set(141,previous,t);
            }else b.params.set(e.id,e.value/(e.id==143?6.:128.),t);
        }
        b.run(v);
        for(int j=0;j<b.d.numSamples;++j){
            audio.push_back(float(b.y[0][j]));audio.push_back(float(b.y[1][j]));
        }
    }
    auto state=saveState(v);auto init=make<IEditController>(1,IEditController_iid);
    GOOD(init->initialize(nullptr));GOOD(init->setComponentState(&state));
    REQUIRE(int(15*init->getParamNormalized(144)+.5)==7);
    GOOD(init->terminate());init->release();
    return audio;
}
void demoTests(){
    auto song=demo<float>(128);
    REQUIRE(song==demo<double>(511));
    REQUIRE(rms(song,4.91,4.99)<.00001);
    for(int i=0;i<4;++i)REQUIRE(rms(song,5+i*2.5,7+i*2.5)>.012);
    REQUIRE(rms(song,14.87,14.99)==0);
    writeAudio("build/Revoice.f32",song);
    puts("PASS REVOICE song, three custom slots, silent input from 5s, f32/128 and f64/511 identical");
}
