#pragma once
#include "Support.h"
namespace kasane {
inline constexpr const char* writeNames[]={"Off","Store I","Store II","Store III","Reset I","Reset II","Reset III"};
class Controller final : public IEditController, public IMidiMapping {
    friend class Editor;
    double values[Count]{};
    bool initialized=false;
    IComponentHandler* handler=nullptr;
public:
    Controller(){ defaults(); }
    ~Controller(){ if(handler)handler->release(); }
    void defaults(){for(int i=0;i<Count;++i)values[i]=spec[i].initial;}
    KASANE_REFS(Controller)
    tresult PLUGIN_API queryInterface(const TUID id,void** ptr) override {
        if(!ptr)return kInvalidArgument;
        *ptr=nullptr;
        if(equalID(id,IEditController_iid)||equalID(id,FUnknown_iid)||equalID(id,IPluginBase_iid))
            *ptr=static_cast<IEditController*>(this);
        else if(equalID(id,IMidiMapping_iid)) *ptr=static_cast<IMidiMapping*>(this);
        else return kNoInterface;
        addRef(); return kResultOk;
    }
    tresult PLUGIN_API initialize(FUnknown*) override {
        if(initialized)return kResultFalse;
        initialized=true;defaults();return kResultOk;
    }
    tresult PLUGIN_API terminate() override {
        if(!initialized)return kResultFalse;
        initialized=false;setComponentHandler(nullptr);return kResultOk;
    }
    tresult PLUGIN_API setComponentState(IBStream* s) override {VowelBank bank;return load(s,values,bank);}
    // No separate editor state. The component is the sole source of saved parameters.
    tresult PLUGIN_API setState(IBStream*) override {return kNotImplemented;}
    tresult PLUGIN_API getState(IBStream*) override {return kNotImplemented;}
    int32 PLUGIN_API getParameterCount() override {return Count;}
    tresult PLUGIN_API getParameterInfo(int32 i,ParameterInfo& a)override{
        if(i<0||i>=Count)return kInvalidArgument;
        a={}; const auto& q=spec[i]; a.id=q.id;
        unicode(a.title,q.title);unicode(a.shortTitle,q.title);unicode(a.units,q.unit);
        a.stepCount=q.steps;a.defaultNormalizedValue=q.initial;
        a.flags=ParameterInfo::kCanAutomate;
        if(i==Status)a.flags=ParameterInfo::kIsReadOnly|ParameterInfo::kIsHidden;
        if(i==Write)a.flags|=ParameterInfo::kIsList;
        if(i==Bypass)a.flags|=ParameterInfo::kIsBypass;
        return kResultOk;
    }
    ParamValue PLUGIN_API normalizedParamToPlain(ParamID id,ParamValue v)override{
        int i=indexOf(id);if(i<0)return 0;
        auto& q=spec[i];return q.lo+canonical(i,v)*(q.hi-q.lo);
    }
    ParamValue PLUGIN_API plainParamToNormalized(ParamID id,ParamValue v)override{
        int i=indexOf(id);if(i<0)return 0;
        auto& q=spec[i];return canonical(i,(v-q.lo)/(q.hi-q.lo));
    }
    ParamValue PLUGIN_API getParamNormalized(ParamID id)override{
        int i=indexOf(id);return i<0?0:values[i];
    }
    tresult PLUGIN_API setParamNormalized(ParamID id,ParamValue v)override{
        int i=indexOf(id);if(i<0||!valid(v))return kInvalidArgument;
        values[i]=canonical(i,v);return kResultOk;
    }
    tresult PLUGIN_API getParamStringByValue(ParamID id,ParamValue v,String128 s)override{
        int i=indexOf(id); if(i<0||!s||!valid(v))return kInvalidArgument;
        if(i==Write){unicode(s,writeNames[int(canonical(i,v)*6+.5)]);return kResultOk;}
        if(spec[i].steps==1){unicode(s,v>=.5?"On":"Off");return kResultOk;}
        int x=int(normalizedParamToPlain(id,v)*100+.5);
        int d=x/100;
        if(d>=100)*s++=TChar('0'+d/100);
        if(d>=10)*s++=TChar('0'+d/10%10);
        *s++=TChar('0'+d%10);
        if(x%100){ *s++=u'.';*s++=TChar('0'+x/10%10);if(x%10)*s++=TChar('0'+x%10);}
        *s=0;return kResultOk;
    }
    tresult PLUGIN_API getParamValueByString(ParamID id,TChar* s,ParamValue& v)override{
        int i=indexOf(id); if(i<0||!s)return kInvalidArgument;
        if(i==Write){
            for(int item=0;item<=6;++item){
                auto name=writeNames[item];int j=0;
                while(name[j]&&name[j]==s[j])++j;
                if(!name[j]&&!s[j]){v=item/6.;return kResultOk;}
            }
        }
        if(spec[i].steps==1&&s[0]==u'O'){
            if(s[1]==u'n'&&!s[2]){v=1;return kResultOk;}
            if(s[1]==u'f'&&s[2]==u'f'&&!s[3]){v=0;return kResultOk;}
        }
        int digits=0;double value=0,frac=0;
        for(int j=0;j<128;++j){
            if(!s[j]){
                if(!digits||value<spec[i].lo||value>spec[i].hi)return kResultFalse;
                v=plainParamToNormalized(id,value);return kResultOk;
            }
            if(s[j]==u'.'&&!frac){frac=.1;continue;}
            if(s[j]<u'0'||s[j]>u'9')return kResultFalse;
            ++digits;
            if(frac){value+=(s[j]-u'0')*frac;frac*=.1;}
            else value=value*10+s[j]-u'0';
        }
        return kResultFalse;
    }
    tresult PLUGIN_API setComponentHandler(IComponentHandler* h)override{
        if(h)h->addRef();
        if(handler)handler->release();
        handler=h;return kResultOk;
    }
    IPlugView* PLUGIN_API createView(FIDString type)override;
    tresult PLUGIN_API getMidiControllerAssignment(int32 bus,int16 ch,CtrlNumber cc,ParamID& id)override {
        if(bus||ch<0||ch>15||(cc!=1&&cc!=64))return kResultFalse;
        id=spec[cc==1?Morph:Hold].id;return kResultOk;
    }
};
} // namespace
#if defined(_WIN32) && defined(_MSC_VER)
#include "Editor.h"
#else
inline Steinberg::IPlugView* PLUGIN_API kasane::Controller::createView(Steinberg::FIDString){return nullptr;}
#endif
