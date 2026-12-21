#pragma once
// Windows editor, hosted in a child of the HWND supplied by the DAW.
// All graphics, timers and edit gestures live on the UI thread.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
using std::min;
using std::max;
#include <gdiplus.h>
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/gui/iplugviewcontentscalesupport.h>
#include "Panel.h"
#pragma comment(lib,"gdiplus.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")

namespace kasane {
class Editor final : public IPlugView, public IPlugViewContentScaleSupport {
    Controller* owner;
    std::atomic<unsigned> refs{1};
    IPlugFrame* frame=nullptr;
    HWND window=nullptr;
    WNDPROC previous=nullptr;
    ULONG_PTR graphics=0;
    ViewRect bounds{0,0,Panel::W,Panel::H};
    int drag=-1,hover=-1,anchor=0;
    double initial=0,shown[Count]{};
    bool tracking=false;
    IComponentHandler* editHost=nullptr;

    void repaint(){if(window)InvalidateRect(window,nullptr,FALSE);}
    void draw(HDC dc){
        int width=bounds.getWidth(),height=bounds.getHeight();
        gd::Bitmap surface(width,height,PixelFormat32bppPARGB);
        if(surface.GetLastStatus()!=gd::Ok)return;
        {
            gd::Graphics canvas(&surface);
            canvas.ScaleTransform(float(width)/Panel::W,float(height)/Panel::H);
            for(int i=0;i<Count;++i)shown[i]=owner->values[i];
            Panel{canvas,shown,hover}.paint();
        }
        gd::Graphics screen(dc);
        screen.DrawImage(&surface,0,0,width,height);
    }
    void begin(int id){
        if(drag>=0)return;
        drag=id;editHost=owner->handler;
        if(editHost){editHost->addRef();editHost->beginEdit(spec[id].id);}
    }
    void send(double value){
        int id=drag;if(id<0)return;
        value=canonical(id,value);
        owner->setParamNormalized(spec[id].id,value);
        if(editHost)editHost->performEdit(spec[id].id,value);
        repaint();
    }
    void finish(){
        if(drag<0)return;
        if(drag==Write)send(0);
        auto host=editHost;int id=drag;
        editHost=nullptr;drag=-1;
        if(window&&GetCapture()==window)ReleaseCapture();
        if(host){host->endEdit(spec[id].id);host->release();}
    }
    void setOnce(int id,double value){
        if(drag>=0)return;
        begin(id);send(value);finish();
    }
    void press(int x,int y,bool right,bool twice){
        if(drag>=0)return;
        int hit=Panel::hit(x,y);
        if(hit<0)return;
        if(hit==Panel::live||hit==Panel::bank){
            if(!right)setOnce(Revoice,hit==Panel::bank?1.:0.);
        }else if(hit>=Panel::store){
            int slot=hit-Panel::store;
            if(right){SetCapture(window);begin(Write);send((4+slot)/6.);}
            else{SetCapture(window);begin(Write);send((1+slot)/6.);}
        }else if(twice||right)setOnce(hit,spec[hit].initial);
        else if(spec[hit].steps==1)setOnce(hit,owner->values[hit]>.5?0.:1.);
        else if(hit==LiveFrom&&(x<800||x>898))setOnce(hit,owner->values[hit]+(x<800?-1.:1.)/128.);
        else{
            SetCapture(window);anchor=y;initial=owner->values[hit];begin(hit);
            if(hit==Morph)send((x-55)/594.);
        }
    }
    bool wheel(float delta){
        if(drag>=0||hover<0||hover>=Count||spec[hover].steps==1)return false;
        setOnce(hover,owner->values[hover]+double(delta)*(hover==LiveFrom?1./128.:.01));
        return true;
    }
    LRESULT message(HWND hwnd,UINT msg,WPARAM w,LPARAM l){
        int x=MulDiv(int(short(LOWORD(l))),Panel::W,bounds.getWidth());
        int y=MulDiv(int(short(HIWORD(l))),Panel::H,bounds.getHeight());
        switch(msg){
            case WM_PAINT:{
                PAINTSTRUCT ps{};HDC dc=BeginPaint(hwnd,&ps);
                if(dc)draw(dc);
                EndPaint(hwnd,&ps);return 0;}
            case WM_PRINTCLIENT:if(w)draw(reinterpret_cast<HDC>(w));return 0;
            case WM_ERASEBKGND:return 1;
            case WM_TIMER:
                if(w!=71)break;
                for(int i=0;i<Count;++i)if(shown[i]!=owner->values[i]){repaint();break;}
                return 0;
            case WM_LBUTTONDBLCLK:case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
                press(x,y,msg==WM_RBUTTONDOWN,msg==WM_LBUTTONDBLCLK);return 0;
            case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_CANCELMODE:case WM_CAPTURECHANGED:finish();return 0;
            case WM_MOUSELEAVE:hover=-1;tracking=false;repaint();return 0;
            case WM_MOUSEWHEEL:
                if(wheel(short(HIWORD(w))/120.f))return 0;
                break;
            case WM_MOUSEMOVE:{
                int hit=Panel::hit(x,y);
                if(!tracking){
                    TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT),TME_LEAVE,hwnd,0};
                    tracking=TrackMouseEvent(&event)!=0;
                }
                if(hover!=hit){hover=hit;repaint();}
                if(drag==Morph)send((x-55)/594.);
                else if(drag>=0&&drag!=Write)send(initial+(anchor-y)/((w&MK_SHIFT)?1280.:160.));
                return 0;}
            case WM_NCDESTROY:{
                finish();KillTimer(hwnd,71);
                SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
                window=nullptr;tracking=false;hover=-1;
                break;}
        }
        return CallWindowProcW(previous,hwnd,msg,w,l);
    }
    static LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l){
        auto* view=reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        return view?view->message(hwnd,msg,w,l):DefWindowProcW(hwnd,msg,w,l);
    }
    ~Editor(){removed();setFrame(nullptr);owner->release();}
public:
    explicit Editor(Controller* c):owner(c){owner->addRef();}
    uint32 PLUGIN_API addRef()override{return ++refs;}
    uint32 PLUGIN_API release()override{
        unsigned count=--refs;if(!count)delete this;return count;
    }
    tresult PLUGIN_API queryInterface(const TUID id,void** ptr)override{
        if(!ptr)return kInvalidArgument;
        *ptr=nullptr;
        if(equalID(id,FUnknown_iid)||equalID(id,IPlugView_iid))*ptr=static_cast<IPlugView*>(this);
        else if(equalID(id,IPlugViewContentScaleSupport_iid))*ptr=static_cast<IPlugViewContentScaleSupport*>(this);
        else return kNoInterface;
        addRef();return kResultOk;
    }
    tresult PLUGIN_API isPlatformTypeSupported(FIDString type)override{
        return type&&!std::strcmp(type,kPlatformTypeHWND)?kResultTrue:kResultFalse;
    }
    tresult PLUGIN_API attached(void* parent,FIDString type)override{
        if(window||!parent||isPlatformTypeSupported(type)!=kResultTrue)return kResultFalse;
        if(!graphics){
            gd::GdiplusStartupInput startup;
            if(gd::GdiplusStartup(&graphics,&startup,nullptr)!=gd::Ok)return kResultFalse;
        }
        window=CreateWindowExW(0,L"STATIC",L"KASANE",WS_CHILD|SS_NOTIFY|WS_CLIPSIBLINGS,
            0,0,bounds.getWidth(),bounds.getHeight(),static_cast<HWND>(parent),nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!window){removed();return kResultFalse;}
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(this));
        previous=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&procedure)));
        if(!previous){removed();return kResultFalse;}
        SetTimer(window,71,40,nullptr);
        ShowWindow(window,SW_SHOWNOACTIVATE);repaint();
        return kResultOk;
    }
    tresult PLUGIN_API removed()override{
        finish();
        if(window)DestroyWindow(window);
        window=nullptr;
        if(graphics){gd::GdiplusShutdown(graphics);graphics=0;}
        return kResultOk;
    }
    tresult PLUGIN_API onWheel(float value)override{return wheel(value)?kResultTrue:kResultFalse;}
    tresult PLUGIN_API onKeyDown(Steinberg::char16,int16,int16)override{return kResultFalse;}
    tresult PLUGIN_API onKeyUp(Steinberg::char16,int16,int16)override{return kResultFalse;}
    tresult PLUGIN_API onFocus(TBool)override{return kResultOk;}
    tresult PLUGIN_API getSize(ViewRect* rect)override{
        if(!rect)return kInvalidArgument;
        *rect=bounds;return kResultOk;
    }
    tresult PLUGIN_API onSize(ViewRect* rect)override{
        if(!rect||rect->getWidth()<=0||rect->getHeight()<=0||
           rect->getWidth()>4096||rect->getHeight()>3072)return kInvalidArgument;
        bounds=*rect;
        if(window)MoveWindow(window,0,0,bounds.getWidth(),bounds.getHeight(),TRUE);
        repaint();return kResultOk;
    }
    tresult PLUGIN_API setFrame(IPlugFrame* f)override{
        if(f)f->addRef();
        if(frame)frame->release();
        frame=f;return kResultOk;
    }
    tresult PLUGIN_API canResize()override{return kResultFalse;}
    tresult PLUGIN_API checkSizeConstraint(ViewRect* rect)override{return getSize(rect);}
    tresult PLUGIN_API setContentScaleFactor(float factor)override{
        if(!(factor>=.5f&&factor<=4.f))return kInvalidArgument;
        ViewRect wanted(0,0,int(Panel::W*factor+.5f),int(Panel::H*factor+.5f));
        if(frame)return frame->resizeView(this,&wanted);
        if(window)return kResultFalse;
        return onSize(&wanted);
    }
};
inline IPlugView* PLUGIN_API Controller::createView(FIDString type){
    if(!type||std::strcmp(type,ViewType::kEditor))return nullptr;
    return new(std::nothrow) Editor(this);
}
} // namespace
