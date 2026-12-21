#pragma once
// Pure layout and GDI+ drawing. The silk curves illustrate the three
// interpolation weights; they are not an input scope or a level meter.
namespace kasane {
namespace gd=Gdiplus;
struct Panel {
    static constexpr int W=960,H=548;
    static constexpr int knobs[]={Memory,Span,Body,Breath,Life,Release,Ensemble,Focus,Human,Level,Mix};
    static constexpr int store=100,live=104,bank=105;
    static constexpr unsigned ice=0x72E1D5,gold=0xFFD49B,rose=0xFF967F,
                              fg=0xF3F5F6,dim=0xA9B6C2,muted=0x8493A2,
                              base=0x11161E,stroke=0x303945,bg=0x1A212C;
    static constexpr unsigned accents[]={ice,gold,rose};
    static constexpr float centre(int n){return 70.f+n*82.f;}
    static int hit(int x,int y){
        if(y>=18&&y<58){
            if(x>=411&&x<506)return live;
            if(x>=506&&x<632)return bank;
            if(x>=694&&x<802)return Silk;
            if(x>=813&&x<936)return Bypass;
        }
        if(x>=24&&x<681&&y>=82&&y<314)return Morph;
        for(int i=0;i<3;++i)if(x>=716&&x<920&&y>=126+48*i&&y<166+48*i)return store+i;
        if(y>=336&&y<460&&x>=29&&x<931)return knobs[(x-29)/82];
        if(y>=482&&y<523){
            for(int i=0;i<4;++i)if(x>=97+i*95&&x<185+i*95)return Low+i;
            if(x>=500&&x<610)return Hold;
            if(x>=660&&x<936)return LiveFrom;
        }
        return -1;
    }
    gd::Graphics& g;
    const double* p;
    int hover;
    static gd::Color rgb(unsigned c,int a=255){return gd::Color((unsigned(a)<<24)|c);}
    static unsigned mix(unsigned l,unsigned r,float x){
        unsigned c=0;
        for(int k=0;k<=16;k+=8)
            c|=unsigned(.5f+blend(float((l>>k)&255),float((r>>k)&255),x))<<k;
        return c;
    }
    void line(float x,float y,float xx,float yy,unsigned c,float weight=1,int a=255){
        gd::Pen pen(rgb(c,a),weight);g.DrawLine(&pen,x,y,xx,yy);
    }
    void rect(float x,float y,float w,float h,unsigned c,float r=6){
        gd::SolidBrush brush(rgb(c));
        gd::GraphicsPath path;
        float d=r*2;
        path.AddArc(x,y,d,d,180.f,90.f);path.AddArc(x+w-d,y,d,d,270.f,90.f);
        path.AddArc(x+w-d,y+h-d,d,d,0.f,90.f);path.AddArc(x,y+h-d,d,d,90.f,90.f);
        path.CloseFigure();g.FillPath(&brush,&path);
    }
    void disk(float x,float y,float r,unsigned c,int a=255){
        gd::SolidBrush brush(rgb(c,a));
        g.FillEllipse(&brush,x-r,y-r,r*2,r*2);
    }
    void label(const wchar_t* text,float x,float y,float w,float sz,unsigned c,
               bool bold=false,bool left=false){
        gd::Font font(L"Segoe UI",sz,bold?gd::FontStyleBold:gd::FontStyleRegular,gd::UnitPixel);
        gd::SolidBrush brush(rgb(c));
        gd::StringFormat fmt;
        fmt.SetFormatFlags(gd::StringFormatFlagsNoWrap|gd::StringFormatFlagsNoClip);
        fmt.SetLineAlignment(gd::StringAlignmentCenter);
        fmt.SetAlignment(left?gd::StringAlignmentNear:gd::StringAlignmentCenter);
        g.DrawString(text,-1,&font,gd::RectF(x,y-sz,w,2*sz),&fmt,&brush);
    }
    void button(int id,const wchar_t* text,float x,float y,float w,float h,bool selected,unsigned c){
        rect(x,y,w,h,selected?c:hover==id?0x354454:0x242D3A);
        label(text,x,y+h*.5f,w,13,selected?base:fg,true);
    }
    void heading(){
        for(int j=0;j<3;++j){
            gd::Pen pen(rgb(accents[j]),2.6f);
            float y=31.f+7*j;
            g.DrawBezier(&pen,26.f,y+5,41.f,y-19,44.f,y+18,62.f,y-7);
        }
        label(L"KASANE",76,37,158,29,fg,true,true);
        label(L"METAUTIL    /    1.5",211,39,167,12,dim,true,true);
        bool mode=p[Revoice]>.5;
        rect(409,16,225,44,0x0B1017,8);
        button(live,L"LIVE",412,19,94,38,!mode,ice);
        button(bank,L"REVOICE",506,19,125,38,mode,gold);
        button(Silk,p[Silk]>.5?L"SILK":L"CLASSIC",694,19,108,38,p[Silk]>.5,ice);
        button(Bypass,L"BYPASS",813,19,123,38,p[Bypass]>.5,rose);
    }
    void field(){
        rect(24,82,657,232,0x0A1017,12);
        float m=float(p[Morph]);
        unsigned c=m<=.5f?mix(ice,gold,2*m):mix(gold,rose,2*m-1);
        label(L"MORPH",45,107,80,13,fg,true,true);
        wchar_t value[32];swprintf_s(value,L"%.1f %%",p[Morph]*100);
        label(value,119,107,104,14,c,true,true);
        label(p[Revoice]>.5?L"CC 1    /    MOD WHEEL":L"ENABLE REVOICE TO PLAY",466,107,200,12,dim,true);
        for(int i=0;i<=16;++i){
            float x=55+i*37.125f;
            line(x,135,x,261,0x8496A7,1,i%4==0?37:16);
            line(x,268,x,268+(i%4==0?7:3),dim,1,140);
        }
        for(int j=0;j<5;++j)line(55,135+31.5f*j,649,135+31.5f*j,dim,1,15);
        for(int region=0;region<3;++region){
            float distance=std::abs(m*2-region);
            float weight=clip(1.f-distance);
            float mid=.16f+.34f*region;
            float drift=float(p[Span])*.038f;
            for(int strand=0;strand<29;++strand){
                float a=strand/28.f;
                gd::PointF path[157];
                for(int j=0;j<=156;++j){
                    float z=j/156.f;
                    float delta=(z-mid)+drift*(a-.5f);
                    float envelope=1.f/(1.f+delta*delta*(61.f+55.f*a));
                    float radian=6.2831853f*(delta*(2.f+region*.18f)+.42f*a-.23f+region*.07f+.17f*m);
                    float body=std::sin(radian)+.22f*std::sin(2.f*radian+1.8f*a);
                    float taper=clip(z*12)*clip((1-z)*12);
                    path[j]=gd::PointF(55+594*z,197.f+(41.f+16*weight)*envelope*body*taper);
                }
                gd::Pen pen(rgb(accents[region],int(55+weight*65+50.f*a)),.94f);
                g.DrawLines(&pen,path,157);
            }
        }
        float x=55+594*m;
        line(x,132,x,268,c,1.5f);
        line(55,268,649,268,stroke,2);
        line(55,268,x,268,c,2);
        disk(x,268,12,c,40);disk(x,268,6,c);disk(x,268,2,base);
        label(L"I",32,292,46,14,ice,true);label(L"II",329,292,46,14,gold,true);
        label(L"III",626,292,46,14,rose,true);
    }
    void slots(){
        rect(696,82,240,232,bg,12);
        label(L"VOWEL MEMORY",715,105,195,13,fg,true,true);
        const wchar_t* names[]={L"STORE  I",L"STORE  II",L"STORE  III"};
        int writing=int(6*p[Write]+.5),mask=int(15*p[Status]+.5);
        for(int i=0;i<3;++i){
            bool active=writing==i+1;
            float y=126.f+48*i;
            unsigned color=accents[i];
            rect(716,y,204,40,active?color:hover==i+store?0x354454:0x242D3A);
            disk(734,y+20,4,active?base:color);
            label(names[i],746,y+20,103,13,active?base:fg,true,true);
            auto msg=active?((mask&8)?L"SAVED":L"LISTEN"):((mask&(1<<i))?L"USER":L"INIT");
            label(msg,848,y+20,65,11,active?base:color,true);
        }
        label(L"Hold to store    /    Right-click to reset",700,288,232,12,dim);
    }
    void knob(int n){
        static constexpr const wchar_t* titles[]={L"Memory",L"Span",L"Body",L"Breath",L"Life",
            L"Release",L"Ensemble",L"Focus",L"Human",L"Output",L"Mix"};
        int id=knobs[n];float x=centre(n),y=395,amount=float(p[id]);
        unsigned c=n<2?gold:n<6?ice:n<9?rose:fg;
        if(hover==id)c=0xFFFFFF;
        label(titles[n],x-43,348,86,13,hover==id?c:fg,true);
        float degrees=amount*276.f;
        gd::Pen track(rgb(0x384451),3.3f),active(rgb(c),3.3f);
        g.DrawArc(&track,x-29,y-29,58.f,58.f,132.f,276.f);
        if(degrees>0)g.DrawArc(&active,x-29,y-29,58.f,58.f,132.f,degrees);
        disk(x,y+2,24,0x0B0F14);
        gd::LinearGradientBrush face(gd::PointF(x,y-24),gd::PointF(x,y+24),rgb(hover==id?0x586674:0x414C5A),rgb(0x222B36));
        g.FillEllipse(&face,x-23,y-23,46.f,46.f);
        float r=(132.f+degrees)*.01745329252f;
        float dx=std::cos(r),dy=std::sin(r);
        line(x+dx*10,y+dy*10,x+dx*20,y+dy*20,c,2.5f);
        wchar_t text[32];
        if(id==Release)swprintf_s(text,L"%d ms",int(20+amount*500+.5f));
        else swprintf_s(text,L"%d %%",int(amount*(id==Level?200:100)+.5f));
        label(text,x-40,438,80,14,c);
    }
    void keyboard(){
        line(24,464,936,464,stroke);
        label(L"KEYS",25,502,58,13,dim,true,true);
        const wchar_t* names[]={L"C3   48",L"G3   55",L"D4   62",L"E4   64"};
        for(int i=0;i<4;++i)
            button(Low+i,names[i],97.f+95*i,483,88,38,p[Low+i]>.5,i==3?fg:accents[i]);
        button(Hold,L"HOLD",500,483,110,38,p[Hold]>.5,gold);
        label(L"LIVE FROM",660,501,96,12,dim,true,true);
        rect(763,483,173,38,hover==LiveFrom?0x354454:0x242D3A);
        wchar_t text[32];int split=int(p[LiveFrom]*128+.5);
        if(split==128)swprintf_s(text,L"OFF");
        else swprintf_s(text,L"%d",split);
        label(text,796,502,107,15,fg,true);
        label(L"–",763,500,38,18,dim,true);label(L"+",899,502,37,17,dim,true);
    }
    void paint(){
        g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gd::TextRenderingHintAntiAliasGridFit);
        g.Clear(rgb(base));
        heading();field();slots();
        for(int n=0;n<11;++n)knob(n);
        keyboard();
    }
};
} // namespace
