#include "Processor.h"
#include "Controller.h"
namespace kasane {
class Factory final : public IPluginFactory2 {
    std::atomic<unsigned> refs{1}; // Module owns the initial reference.
    template<class T> static tresult make(FIDString iid,void** object) {
        T* instance=Pool<T>::make();
        if(!instance)return kOutOfMemory;
        auto res=instance->queryInterface(iid,object);
        instance->release();return res;
    }
public:
    uint32 PLUGIN_API addRef()override{return ++refs;}
    uint32 PLUGIN_API release()override{return --refs;}
    tresult PLUGIN_API queryInterface(const TUID id,void** ptr)override{
        if(!ptr)return kInvalidArgument;
        *ptr=nullptr;
        if(!equalID(id,FUnknown_iid)&&!equalID(id,IPluginFactory_iid)&&!equalID(id,IPluginFactory2_iid))
            return kNoInterface;
        *ptr=static_cast<IPluginFactory2*>(this);addRef();return kResultOk;
    }
    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* dest)override{
        if(!dest)return kInvalidArgument;
        *dest=PFactoryInfo("Metautil","","",PFactoryInfo::kUnicode);return kResultOk;
    }
    int32 PLUGIN_API countClasses()override{return 2;}
    tresult PLUGIN_API getClassInfo(int32 i,PClassInfo* dest)override{
        if(i<0||i>1||!dest)return kInvalidArgument;
        *dest=PClassInfo(i?controllerID:processorID,PClassInfo::kManyInstances,
                         i?kVstComponentControllerClass:kVstAudioEffectClass,i?"KASANE Controller":"KASANE");
        return kResultOk;
    }
    tresult PLUGIN_API getClassInfo2(int32 i,PClassInfo2* dest)override{
        if(i<0||i>1||!dest)return kInvalidArgument;
        *dest=PClassInfo2(i?controllerID:processorID,PClassInfo::kManyInstances,
                          i?kVstComponentControllerClass:kVstAudioEffectClass,i?"KASANE Controller":"KASANE",
                          0,i?"":"Fx|Vocals","Metautil","1.8.0",kVstVersionString);
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(FIDString cid,FIDString requested,void** ptr)override{
        if(!cid||!requested||!ptr)return kInvalidArgument;
        *ptr=nullptr;
        if(equalID(cid,processorID))return make<Processor>(requested,ptr);
        if(equalID(cid,controllerID))return make<Controller>(requested,ptr);
        return kNoInterface;
    }
};
static Factory factory;
}
extern "C" {
SMTG_EXPORT_SYMBOL Steinberg::IPluginFactory* PLUGIN_API GetPluginFactory(){
    kasane::factory.addRef();return &kasane::factory;
}
#if SMTG_OS_WINDOWS
SMTG_EXPORT_SYMBOL bool PLUGIN_API InitDll(){return true;}
SMTG_EXPORT_SYMBOL bool PLUGIN_API ExitDll(){return true;}
#if defined(KASANE_GNU_PE)
int PLUGIN_API DllMain(void*,int,void*){return 1;}
#endif
#else
SMTG_EXPORT_SYMBOL bool ModuleEntry(void*){return true;}
SMTG_EXPORT_SYMBOL bool ModuleExit(){return true;}
#endif
}
