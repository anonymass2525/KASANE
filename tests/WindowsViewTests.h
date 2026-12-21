#pragma once
#if defined(_WIN32) && !defined(KASANE_MSABI_TEST)
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/gui/iplugviewcontentscalesupport.h>
struct EditSink final : IComponentHandler {
    MOCK
    ParamID current=0;
    int begins=0,ends=0,edits=0;
    std::vector<ParamID> ids;
    std::vector<double> values;
    tresult PLUGIN_API beginEdit(ParamID id)override{
        REQUIRE(!current);current=id;++begins;return kResultOk;
    }
    tresult PLUGIN_API performEdit(ParamID id,ParamValue v)override{
        REQUIRE(id==current&&v>=0&&v<=1);ids.push_back(id);values.push_back(v);++edits;return kResultOk;
    }
    tresult PLUGIN_API endEdit(ParamID id)override{
        REQUIRE(id==current);++ends;current=0;return kResultOk;
    }
    tresult PLUGIN_API restartComponent(int32)override{return kResultOk;}
};
struct TestFrame final : IPlugFrame {
    MOCK
    int calls=0;
    tresult PLUGIN_API resizeView(IPlugView* view,ViewRect* rect)override{
        ++calls;return view->onSize(rect);
    }
};
void checkPixels(HWND child){
    HDC mem=CreateCompatibleDC(nullptr);REQUIRE(mem);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=960;info.bmiHeader.biHeight=-548;info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* pixels=nullptr;
    HBITMAP dib=CreateDIBSection(mem,&info,DIB_RGB_COLORS,&pixels,nullptr,0);REQUIRE(dib&&pixels);
    HGDIOBJ old=SelectObject(mem,dib);
    SendMessageW(child,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(mem),PRF_CLIENT);
    GdiFlush();
    auto* p=static_cast<unsigned char*>(pixels);int lit=0;
    for(int i=0;i<960*548;++i)if(p[4*i+1]>115)++lit;
    REQUIRE(lit>6000&&lit<200000);
    auto* f=fopen("build/editor.bgra","wb");REQUIRE(f);
    REQUIRE(fwrite(p,4,960*548,f)==960*548);fclose(f);
    SelectObject(mem,old);DeleteObject(dib);DeleteDC(mem);
}
void editorTests(){
    auto* controller=make<IEditController>(1,IEditController_iid);
    GOOD(controller->initialize(nullptr));
    EditSink handler;TestFrame frame;
    GOOD(controller->setComponentHandler(&handler));
    REQUIRE(!controller->createView("unknown"));
    auto* view=controller->createView(ViewType::kEditor);REQUIRE(view);
    GOOD(view->isPlatformTypeSupported(kPlatformTypeHWND));
    REQUIRE(view->isPlatformTypeSupported("NSView")!=kResultTrue);
    ViewRect size;GOOD(view->getSize(&size));REQUIRE(size.getWidth()==960&&size.getHeight()==548);
    void* ptr=nullptr;GOOD(view->queryInterface(IPlugViewContentScaleSupport_iid,&ptr));
    auto* scale=static_cast<IPlugViewContentScaleSupport*>(ptr);
    GOOD(scale->setContentScaleFactor(1.25f));GOOD(view->getSize(&size));
    REQUIRE(size.getWidth()==1200&&size.getHeight()==685);
    GOOD(view->setFrame(&frame));
    HWND parent=CreateWindowExW(0,L"STATIC",L"KASANE host",WS_POPUP,
                        0,0,1600,1100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(parent);
    GOOD(view->attached(parent,kPlatformTypeHWND));
    REQUIRE(view->attached(parent,kPlatformTypeHWND)!=kResultOk);
    GOOD(scale->setContentScaleFactor(1));REQUIRE(frame.calls==1);scale->release();
    auto child=GetWindow(parent,GW_CHILD);REQUIRE(child);
    RECT client{};GetClientRect(child,&client);REQUIRE(client.right==960&&client.bottom==548);
    auto mouse=[&](UINT action,int x,int y){SendMessageW(child,action,0,MAKELPARAM(x,y));};
    mouse(WM_LBUTTONDOWN,560,36);mouse(WM_LBUTTONUP,560,36);
    REQUIRE(controller->getParamNormalized(140)==1);
    mouse(WM_LBUTTONDOWN,352,205);mouse(WM_MOUSEMOVE,501,205);mouse(WM_LBUTTONUP,501,205);
    REQUIRE(std::abs(controller->getParamNormalized(141)-.75)<.002);
    // A relative knob commits only on movement. The absolute Morph strip
    // commits on mouse-down too. Exercise and check both pointer paths.
    mouse(WM_LBUTTONDOWN,152,398);REQUIRE(handler.edits==3);
    mouse(WM_MOUSEMOVE,152,414);
    REQUIRE(std::abs(controller->getParamNormalized(142)-.9)<.001);
    mouse(WM_MOUSEMOVE,152,450);mouse(WM_LBUTTONUP,152,450);
    REQUIRE(std::abs(controller->getParamNormalized(142)-.675)<.001);
    mouse(WM_LBUTTONDOWN,124,503);mouse(WM_LBUTTONUP,124,503);
    REQUIRE(controller->getParamNormalized(120)==1);
    mouse(WM_MOUSELEAVE,0,0);
    checkPixels(child);
    mouse(WM_LBUTTONDOWN,798,194);REQUIRE(std::abs(controller->getParamNormalized(143)-1./3.)<.001);
    GOOD(view->removed());REQUIRE(controller->getParamNormalized(143)==0);
    printf("editor edits %d / %d / %d\n",handler.begins,handler.edits,handler.ends);
    REQUIRE(!IsWindow(child));REQUIRE(handler.begins==5);REQUIRE(handler.ends==5);
    const std::vector<ParamID> expected={140,141,141,142,142,120,143,143};
    const double target[]={1,.5,446./594.,.9,.675,1,1./3.,0};
    REQUIRE(handler.ids==expected);
    for(int i=0;i<8;++i)REQUIRE(std::abs(handler.values[i]-target[i])<.000001);
    GOOD(view->attached(parent,kPlatformTypeHWND));
    REQUIRE(DestroyWindow(parent));GOOD(view->removed());GOOD(view->setFrame(nullptr));
    REQUIRE(view->release()==0);GOOD(controller->terminate());REQUIRE(controller->release()==0);
    puts("PASS Win32 editor pixels, resize, automation gestures, cancelled store and reattachment");
}
#endif
