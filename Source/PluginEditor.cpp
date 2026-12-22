#include "PluginEditor.h"
#include <cmath>

namespace bh {
namespace {
// Two-colour digital print: milky paper, cobalt ink, quantised image tones.
const Colour ink{0xff173962},card{0xffdce9f3},line{0xff9cb7ce},paper{0xfff9faf3},
    mint{0xff216cc0},ice{0xff306baa},gold{0xffae4772},quiet{0xff48677f},metal{0xff88a9be};
const std::array<const char*,12> notes{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
String note(int k){return k<0||k>23?String::fromUTF8("Не определена"):String(notes[(size_t)k%12]).replace("#",String::fromUTF8("♯"))+(k>=12?" minor":" major");}
Font font(float n,bool bold=false){return Font(FontOptions(n,bold?Font::bold:Font::plain));}
Font mono(float n){return Font(FontOptions(Font::getDefaultMonospacedFontName(), n, Font::plain));}
void grad(Graphics& g,Rectangle<int> r,Colour a,Colour b){
    if(r.isEmpty())return;
    g.setGradientFill(ColourGradient(a,0,(float)r.getY(),b,0,(float)r.getBottom(),false));g.fillRect(r);
}
void registration(Graphics& g,int x,int y){g.setColour(Colour(0xff97afc4));g.drawHorizontalLine(y,(float)x-3,(float)x+4);g.drawVerticalLine(x,(float)y-3,(float)y+4);}
void lamp(Graphics& g,Rectangle<int> r,Colour c){g.setColour(c);g.fillRect(r.reduced(1));}
constexpr int screen[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
Image cloud(int w,int h){
    // Registered halftone over a bank of paper-white cumuliform shapes.
    const int pw=jmax(1,(w+2)/3),ph=jmax(1,(h+2)/3);Image img(Image::RGB,pw,ph,true);
    const Colour stock(0xfff8faf5),wash(0xffd4e5ef),blue(0xffa9cce6),deeper(0xff8db8da);
    for(int y=0;y<ph;y++)for(int x=0;x<pw;x++){float u=(float)x/pw,v=(float)y/ph;
        float ridge=.33f+.19f*std::sin(7.7f*u+.3f)+.065f*std::sin(21*u+1.1f)+.025f*std::sin(u*64);
        float a=jlimit(0.f,1.f,(ridge-v)*7.4f+.32f);
        float folds=jlimit(0.f,1.f,.22f*std::cos(16*u+v*9)+.25f*std::sin(10*u-v*8)-.15f)*(1.f-a);
        float dd=(screen[y%4][x%4]+.5f)/16.f;
        Colour value=stock;if(dd<a*.54f+folds)value=a>.65f?blue:wash;if(dd<a*.13f)value=deeper;
        img.setPixelAt(x,y,value);}
    return img;
}
void words(Graphics& g,Rectangle<int> r,const String& t,float sz,Colour c,bool bold=true,Justification j=Justification::centredLeft){
    if(r.isEmpty())return;g.setFont(font(sz,bold));g.setColour(c);g.drawText(t,r,j,true);}
struct Zones{Rectangle<int> top,source,scope,tempo,key,send,midi,foot;};
Zones zones(Rectangle<int> r,bool advanced){
    Zones z;z.top=r.removeFromTop(71);z.foot=r.removeFromBottom(30);
    r=r.reduced(7,4);z.source=r.removeFromTop(42);r.removeFromTop(4);
    z.midi=r.removeFromBottom(advanced?91:39);r.removeFromBottom(4);z.send=r.removeFromBottom(61);r.removeFromBottom(4);
    z.scope=r.removeFromLeft(roundToInt(r.getWidth()*.61f));r.removeFromLeft(4);
    z.tempo=r.removeFromTop((r.getHeight()-4)/2);r.removeFromTop(4);z.key=r;return z;
}
void module(Graphics& g,Rectangle<int> r,String name,String tag,Colour accent){
    g.setColour(paper);g.fillRect(r);g.setColour(line);g.drawRect(r);
    auto h=r.reduced(1).removeFromTop(23);g.setColour(Colour(0xffe6eff5));g.fillRect(h);
    g.setColour(line);g.drawHorizontalLine(h.getBottom()-1,(float)h.getX(),(float)h.getRight());
    g.setColour(accent);g.fillRect(h.getX()+8,h.getCentreY()-4,3,8);g.fillRect(h.getX()+13,h.getCentreY()-4,2,8);
    words(g,h.withTrimmedLeft(23).withTrimmedRight(55),name,14,ink);
    words(g,h.withTrimmedRight(9),tag,11,quiet,true,Justification::centredRight);
}
void plate(Graphics& g,Rectangle<int> r){g.setColour(Colour(0xffe9f1f5));g.fillRect(r);g.setColour(line);g.drawRect(r);}
String duration(double sec){const int n=jmax(0,(int)sec);return String(n/60)+":"+String(n%60).paddedLeft('0',2);}
void keyStrip(Graphics& g,Rectangle<int> r,int key){
    if(r.getWidth()<60||r.getHeight()<11)return; // Two octaves, highlight the measured root.
    const std::array<int,7> whites{0,2,4,5,7,9,11}; const float ww=(float)r.getWidth()/14.f;
    g.setColour(Colour(0xff8ca6c2));g.fillRect(r);
    for(int i=0;i<14;i++){bool hit=key>=0 && whites[(size_t)i%7]==key%12;
        auto rect=Rectangle<float>((float)r.getX()+ww*i+0.5f,r.getY()+1.f,ww-1.f,(float)r.getHeight()-2.f);
        g.setColour(hit?mint:paper);g.fillRect(rect);}
    for(int i=0;i<13;i++){auto pitch=whites[(size_t)i%7];if(pitch==4||pitch==11)continue; bool hit=key>=0&&pitch+1==key%12;
        g.setColour(hit?Colour(0xff398bdb):Colour(0xff27496a));g.fillRect((float)r.getX()+ww*(i+.73f),(float)r.getY(),ww*.57f,r.getHeight()*.61f);}
}
}
class Editor::Skin final:public LookAndFeel_V4{
public:
    Skin(){setColour(TextButton::buttonColourId,card);setColour(TextButton::textColourOffId,ink);
        setColour(TextEditor::backgroundColourId,paper);setColour(TextEditor::textColourId,ink);setColour(TextEditor::outlineColourId,line);setColour(TextEditor::focusedOutlineColourId,ice);
        setColour(ComboBox::backgroundColourId,paper);setColour(ComboBox::outlineColourId,line);setColour(ComboBox::textColourId,ink);
        setColour(ToggleButton::textColourId,ink);setColour(ToggleButton::tickColourId,mint);setColour(Label::textColourId,ink);
        setColour(PopupMenu::backgroundColourId,paper);setColour(PopupMenu::textColourId,ink);setColour(PopupMenu::highlightedBackgroundColourId,mint);}
    void drawButtonBackground(Graphics& g,Button& b,const Colour& base,bool over,bool down) override{
        auto r=b.getLocalBounds();auto c=b.isEnabled()?base:Colour(0xffe6edf0);if(down)c=c.interpolatedWith(ice,.22f);else if(over)c=c.interpolatedWith(ice,.10f);
        g.setColour(c);g.fillRect(r);g.setColour(b.hasKeyboardFocus(false)?mint:line);g.drawRect(r);if(b.isEnabled()){g.setColour(Colour(0xffb7cede));g.fillRect(1,r.getBottom()-2,r.getWidth()-2,1);}}
    Font getTextButtonFont(TextButton&,int h)override{return font(jlimit(12.f,14.4f,h*.49f),true);}
    void drawToggleButton(Graphics& g,ToggleButton& b,bool over,bool)override{
        const int cy=b.getHeight()/2;const auto c=b.getToggleState()?ice:b.isEnabled()?Colour(0xff92aac0):Colour(0xffbac9d3);
        lamp(g,{3,cy-4,9,9},c);words(g,b.getLocalBounds().withTrimmedLeft(18),b.getButtonText(),13,over?(b.isColourSpecified(ToggleButton::textColourId)?Colour(0xff174561):ice):(b.isEnabled()?b.findColour(ToggleButton::textColourId):quiet));}
    void drawComboBox(Graphics& g,int w,int h,bool,int,int,int,int,ComboBox& b)override{
        auto r=Rectangle<int>(0,0,w,h);g.setColour(Colour(0xfff4f8fa));g.fillRect(r);g.setColour(b.hasKeyboardFocus(true)?ice:line);g.drawRect(r);
        Path arrow;float x=w-15.f,y=h*.5f;arrow.addTriangle(x-3.5f,y-2.f,x+3.5f,y-2.f,x,y+2.5f);g.setColour(b.isEnabled()?ice:quiet);g.fillPath(arrow);}
    Font getComboBoxFont(ComboBox&)override{return font(15,true);}
    void drawRotarySlider(Graphics& g,int x,int y,int w,int h,float pos,float lo,float hi,Slider& s)override{
        const float radius=jmax(3.f,jmin(w,h)*.40f);Point<float> c{x+w*.5f,y+h*.5f};auto k=Rectangle<float>(2*radius,2*radius).withCentre(c);
        auto rim=s.isEnabled()?mint:metal;const auto ang=lo+pos*(hi-lo);
        for(int i=0;i<=16;i++){auto a=lo+(hi-lo)*i/16.f;auto d=c.getPointOnCircumference(radius+2,a);
            g.setColour(i<=pos*16?rim:line);g.fillRect((int)d.x,(int)d.y,2,2);}
        g.setColour(Colour(0xffd6e5f1));g.fillEllipse(k.reduced(3));g.setColour(rim);g.drawEllipse(k.reduced(3),1.25f);
        g.setColour(Colour(0xfff7f9f5));g.fillEllipse(k.reduced(6));g.setColour(ink);g.drawLine({c.getPointOnCircumference(radius*.23f,ang),c.getPointOnCircumference(radius*.72f,ang)},2.3f);
        g.setColour(Colour(0xff5285b2));g.fillRect(roundToInt(c.x)-1,roundToInt(c.y)-1,3,3);}

};
class Editor::Landscape final:public Component{
    Processor& p; double zoom=1,left=0; Image sky; int skyW=0,skyH=0;
    double unit(int x) const{return jlimit(0.0,1.0,left+(double)x/jmax(1,getWidth())/zoom);}
public:
    explicit Landscape(Processor& proc):p(proc){setMouseCursor(MouseCursor::CrosshairCursor);setTitle(String::fromUTF8("Волна и маркер первой доли"));}
    void mouseDown(const MouseEvent& e)override{auto s=p.snapshot();if(s.media)p.correctOffset(s.media->duration()*unit(e.x));}
    void mouseDrag(const MouseEvent& e)override{mouseDown(e);}
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& d)override{double at=unit(e.x);zoom=jlimit(1.,64.,zoom*std::exp(d.deltaY*1.5));left=jlimit(0.,1.-1./zoom,at-(double)e.x/jmax(1,getWidth())/zoom);repaint();}
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();if(w<5||h<5)return;auto s=p.snapshot();auto r=getLocalBounds();
        g.fillAll(paper); if(w!=skyW||h!=skyH){skyW=w;skyH=h;sky=cloud(w,h);}g.setImageResamplingQuality(Graphics::lowResamplingQuality);g.drawImage(sky,r.toFloat());
        auto plot=r.withTrimmedTop(24).withTrimmedBottom(19);const float cy=plot.getCentreY();
        for(int j=0;j<=4;j++){int y=plot.getY()+j*plot.getHeight()/4;g.setColour(j==2?Colour(0xff9cbad3):Colour(0xffd4e2eb));g.drawHorizontalLine(y,0,(float)w);}
        const auto valid=s.media&&s.media->duration()>0;double dur=valid?s.media->duration():0,from=left*dur,span=dur/zoom;
        for(int i=0;i<=8;i++){int x=i*(w-1)/8;g.setColour(Colour(0xffd4e2eb));g.drawVerticalLine(x,(float)plot.getY(),(float)plot.getBottom());g.setColour(Colour(0xff90aac0));g.drawVerticalLine(x,(float)plot.getBottom(),(float)plot.getBottom()+3);
            if(valid&&i%2==0){auto str=duration(from+span*i/8);g.setFont(mono(11));g.setColour(Colour(0xff426580));g.drawText(str,jlimit(3,w-42,x+3),plot.getBottom()+3,39,14,Justification::centredLeft);}}
        if(valid){
            auto& m=*s.media;
            if(s.bpm>=20){auto step=60./s.bpm;int stride=jmax(1,(int)std::ceil(20*span/(w*step)));int first=(int)std::floor((from-s.offset)/(step*stride));int count=2+(int)(span/(step*stride));
                for(int i=0;i<count;i++){int z=first+i;int x=roundToInt((s.offset+z*step*stride-from)/span*w);if(x<=0||x>=w)continue;g.setColour(mint.withAlpha(z*stride%4==0?.23f:.10f));g.drawVerticalLine(x,(float)plot.getY(),(float)plot.getBottom());}}
            Path env; const auto amp=plot.getHeight()*.43f; std::vector<float> peaks; peaks.reserve((size_t)w/2+1);
            for(int x=0;x<w;x+=2){auto n=m.waveform.size();auto a=jmin(n-1,(size_t)(unit(x)*n)),b=jmin(n,jmax(a+1,(size_t)std::ceil(unit(x+2)*n)));
                float pk=jlimit(.006f,1.f,*std::max_element(m.waveform.begin()+(ptrdiff_t)a,m.waveform.begin()+(ptrdiff_t)b));
                peaks.push_back(pk);if(x==0)env.startNewSubPath(0,cy-pk*amp);else env.lineTo((float)x,cy-pk*amp);}
            for(int i=(int)peaks.size()-1;i>=0;i--)env.lineTo(i*2.f,cy+peaks[(size_t)i]*amp);env.closeSubPath();
            g.setColour(Colour(0xff94bddf));g.fillPath(env);
            g.saveState();g.reduceClipRegion(env);g.setColour(Colour(0xff487faf));
            for(int y=plot.getY();y<plot.getBottom();y+=4)for(int x=(y%8?0:2);x<w;x+=4)g.fillRect(x,y,2,1);
            g.restoreState();g.setColour(Colour(0xff20558f));g.strokePath(env,PathStrokeType(1.f));
            auto marker=[&](double t,Colour c){auto x=roundToInt((t-from)/span*w);if(x<0||x>=w)return;g.setColour(c);g.drawVerticalLine(x,(float)plot.getY(),(float)plot.getBottom());Path f;f.addTriangle((float)x,(float)plot.getY(),x+7.f,(float)plot.getY(),(float)x,plot.getY()+7.f);g.fillPath(f);};
            marker(s.offset,gold);if(p.playing)marker(p.playSeconds.load(),ice);
        }else{
            auto linebox=plot.reduced(16,0).withSizeKeepingCentre(jmin(326,w-32),43);g.setColour(paper);g.fillRect(linebox);g.setColour(line);g.drawRect(linebox);
            words(g,linebox.reduced(8,0),s.busy?s.status:String::fromUTF8("Перетащи аудиофайл сюда"),16,ink,true,Justification::centred);
            if(s.busy&&s.progress>=0){g.setColour(mint);g.fillRect(0,h-4,(int)(s.progress*w),3);}}
        auto bar=r.removeFromTop(21);g.setColour(Colour(0xffe9f2f6));g.fillRect(bar);words(g,bar.reduced(8,0),valid?String::fromUTF8("ПЕРВАЯ ДОЛЯ   ")+String(s.offset,3)+" s":String::fromUTF8("НЕТ СИГНАЛА"),11,Colour(0xff456984));
        if(s.ref.image.isValid())g.drawImageWithin(s.ref.image,w-110,25,100,54,RectanglePlacement::centred);
        words(g,bar.reduced(8,0),String(zoom,1)+String::fromUTF8("×"),11,mint,true,Justification::centredRight);g.setColour(line);g.drawRect(getLocalBounds());}
};
class Editor::DragHandle final:public Component{
    Editor& e;bool sent=false;
public: explicit DragHandle(Editor& a):e(a){setMouseCursor(MouseCursor::DraggingHandCursor);setTitle(String::fromUTF8("Перетащи WAV в Playlist"));}
    void paint(Graphics& g)override{
        bool ok=(bool)e.p.snapshot().media;auto r=getLocalBounds();auto c=ok?Colour(0xff255b9c):Colour(0xffd4e2ec);
        g.setColour(c);g.fillRect(r);g.setColour(ok?ink:line);g.drawRect(r);g.setColour(ok?Colour(0xffb2daf7):quiet);
        for(int i=0;i<3;i++)for(int j=0;j<4;j++)if((i+j)%3!=0)g.fillRect(11+3*i,r.getCentreY()-5+3*j,2,2);
        words(g,r.reduced(26,1),String::fromUTF8("WAV  →  Playlist"),15,ok?paper:ink);
        if(r.getWidth()>235)words(g,r.reduced(11,1),String::fromUTF8("ПЕРЕТАЩИТЬ"),11,ok?Colour(0xffddedf7):quiet,true,Justification::centredRight);}
    void mouseDown(const MouseEvent&)override{sent=false;}
    void mouseDrag(const MouseEvent& event)override{
        if(sent||event.getDistanceFromDragStart()<5)return;auto s=e.p.snapshot();if(!s.media)return;
        if(!s.media->wav.existsAsFile()){e.say(String::fromUTF8("WAV отсутствует. Открой файл заново."));return;}
        sent=true;e.p.stopPreview();if(!DragAndDropContainer::performExternalDragDropOfFiles({s.media->wav.getFullPathName()},false,this))
            e.say(String::fromUTF8("Не началось перетаскивание. Нажми «Показать WAV»."));}
};
Editor::Editor(Processor& proc):AudioProcessorEditor(proc),p(proc),skin(std::make_unique<Skin>()),wave(std::make_unique<Landscape>(p)),drag(std::make_unique<DragHandle>(*this)){
    setLookAndFeel(skin.get());setResizable(true,true);setResizeLimits(896,518,1640,1000);

    for(Component* c:std::initializer_list<Component*>{wave.get(),drag.get(),&url,&settings,&downloadPath,&chooseDownload,&openDownload,&authorFiles,&originalFile,&loadURL,&file,&cancel,&play,&metro,&tap,&half,&twice,&copyB,&copyK,&sync,&folder,&cfg,&connect,&undo,&motion,&autoTempo,&keys,&outPort,&inPort,&tempoDial,&keyDial,&bpm,&status,&bridgeStatus,&help})addAndMakeVisible(c);
    for(auto* s:{&tempoDial,&keyDial}){s->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);s->setTextBoxStyle(Slider::NoTextBox,false,0,0);s->setScrollWheelEnabled(false);}
    tempoDial.setRange(20,400,.1);tempoDial.setSkewFactorFromMidPoint(120);tempoDial.setTitle(String::fromUTF8("Темп, удары в минуту"));tempoDial.setColour(Slider::rotarySliderFillColourId,mint);
    tempoDial.onValueChange=[this]{p.correctBPM(tempoDial.getValue());};
    keyDial.setRange(-1,23,1);keyDial.setTitle(String::fromUTF8("Выбрать тональность"));keyDial.setColour(Slider::rotarySliderFillColourId,ice);
    keyDial.onValueChange=[this]{p.correctKey(roundToInt(keyDial.getValue()));};
    originalFile.onClick=[this]{const auto m=p.snapshot().media;if(!m)return;
        if(m->sourceFile.existsAsFile())m->sourceFile.revealToUser();else say(String::fromUTF8("Скачанный оригинал больше не найден в папке."));};
    authorFiles.setTitle(String::fromUTF8("Выбрать файл по прямой ссылке из описания видео"));
    authorFiles.onClick=[this]{pickAuthorSource();};
    settings.setTitle(String::fromUTF8("Настройки загрузок"));settings.setTooltip(String::fromUTF8("Выбрать папку для новых аудиофайлов"));
    downloadPath.setReadOnly(true);downloadPath.setMultiLine(false);downloadPath.setFont(font(14));downloadPath.setIndents(8,4);
    downloadPath.setTitle(String::fromUTF8("Папка загрузок"));downloadPath.setSelectAllWhenFocused(true);
    settings.onClick=[this]{settingsOpen=!settingsOpen;if(settingsOpen)updateFolderPath();settings.setButtonText(settingsOpen?String::fromUTF8("Готово"):String::fromUTF8("Настройки"));resized();repaint();};
    chooseDownload.onClick=[this]{chooseDownloadFolder();};
    openDownload.onClick=[this]{auto dir=p.downloadFolder();auto result=dir.createDirectory();if(result.failed()||!dir.isDirectory()){say(String::fromUTF8("Папка недоступна: ")+dir.getFullPathName());return;}
        if(!dir.startAsProcess())say(String::fromUTF8("Не удалось открыть: ")+dir.getFullPathName());};
    url.onTextChange=[this]{const auto u=url.getText().trim();loadURL.setButtonText(directURL(u)?String::fromUTF8("Скачать аудио"):youtubeID(u).isNotEmpty()?String::fromUTF8("Найти аудио"):String::fromUTF8("Открыть ссылку"));};
    url.setFont(font(14));url.setIndents(8,5);
    url.setTextToShowWhenEmpty(String::fromUTF8("YouTube или прямая ссылка автора на аудио"),quiet);
    url.onReturnKey=[this]{submitURL();};loadURL.onClick=[this]{submitURL();}; file.onClick=[this]{browse();};cancel.onClick=[this]{p.cancel();};
    play.onClick=[this]{if(p.playing)p.stopPreview();else if(p.transportRunning)say(String::fromUTF8("Останови транспорт FL для предпрослушивания."));else p.preview();};
    metro.onClick=[this]{p.click=metro.getToggleState();};metro.setToggleState(p.click,dontSendNotification);
    bpm.setEditable(true,true,false);bpm.setJustificationType(Justification::centred);bpm.setColour(Label::backgroundColourId,Colour(0xffdeebf3));bpm.setColour(Label::textColourId,mint);bpm.setFont(mono(25));bpm.setBorderSize(BorderSize<int>(0));
    bpm.onTextChange=[this]{auto str=bpm.getText().replaceCharacter(',','.'); if(str.containsOnly("0123456789."))p.correctBPM(str.getDoubleValue());};
    tap.onClick=[this]{double now=Time::getMillisecondCounterHiRes();double dt=now-lastTap;lastTap=now;if(dt>3000||dt<150){taps.clear();say(String::fromUTF8("Нажми Tap ещё раз в ритм."));return;}
        if(taps.size()==7)taps.erase(taps.begin());taps.push_back(dt);auto sorted=taps;std::sort(sorted.begin(),sorted.end());p.correctBPM(60000./sorted[sorted.size()/2]);};
    half.onClick=[this]{p.correctBPM(p.snapshot().bpm*.5);};twice.onClick=[this]{p.correctBPM(p.snapshot().bpm*2);};
    keys.addItem(note(-1),1);for(int i=0;i<24;i++)keys.addItem(note(i),i+2);
    keys.onChange=[this]{p.correctKey(keys.getSelectedId()-2);};
    copyB.onClick=[this]{auto n=p.snapshot().bpm;if(n>0){SystemClipboard::copyTextToClipboard(String(n,1));say(String::fromUTF8("BPM скопирован"));}};
    copyK.onClick=[this]{auto k=p.snapshot().key;if(k>=0){SystemClipboard::copyTextToClipboard(note(k));say(String::fromUTF8("Тональность скопирована"));}};
    sync.setColour(TextButton::buttonColourId,Colour(0xffd1e4f2));sync.onClick=[this]{makeSync();};
    folder.onClick=[this]{auto m=p.snapshot().media;if(m&&m->wav.existsAsFile())m->wav.revealToUser();};
    cfg.onClick=[this]{ panel=!panel;if(panel)setupPorts();resized();repaint();};
    connect.onClick=[this]{int o=outPort.getSelectedId()-1,i=inPort.getSelectedId()-1;
        armed=false;autoTempo.setToggleState(false,dontSendNotification);
        if(!isPositiveAndBelow(o,outs.size())||!isPositiveAndBelow(i,ins.size())){say(String::fromUTF8("Выбери выход запросов и вход ответов."));return;}
        bridge.connect(outs[o].identifier,ins[i].identifier);};
    undo.onClick=[this]{if(bridge.canRestore())ask(String::fromUTF8("Восстановить прежний темп?"),String::fromUTF8("Останови FL и проверь отсутствие активной автоматизации темпа."),[this]{if(!p.transportRunning)bridge.restore();});};
    autoTempo.onClick=[this]{autoTempo.setToggleState(false,dontSendNotification);
        if(armed){armed=false;return;}if(!bridge.ready())return;
        ask(String::fromUTF8("Включить автотемп для этой сессии?"),String::fromUTF8("Только для проекта без автоматизации темпа. При высокой уверенности BPM изменится автоматически, когда FL остановлена. Перед добавлением автоматизации отключи режим."),[this]{if(bridge.ready()){armed=true;autoTempo.setToggleState(true,dontSendNotification);}});};
    motion.onClick=[this]{p.setReducedMotion(motion.getToggleState());};
    help.setFont(font(13));help.setColour(Label::textColourId,quiet);status.setFont(font(13));bridgeStatus.setFont(font(13));bridgeStatus.setColour(Label::textColourId,ice);
    seen=p.snapshot().revision;setSize(1136,552);startTimerHz(15);timerCallback();
}
Editor::~Editor(){stopTimer();p.stopPreview();setLookAndFeel(nullptr);}
void Editor::say(String m){hint=std::move(m);hintUntil=Time::getMillisecondCounterHiRes()+4300;}
void Editor::ask(String title,String message,std::function<void()> yes){
    Component::SafePointer<Editor> self(this);
    AlertWindow::showOkCancelBox(MessageBoxIconType::QuestionIcon,title,message,String::fromUTF8("Подтвердить"),String::fromUTF8("Отмена"),this,
        ModalCallbackFunction::create([self,yes=std::move(yes)](int answer){if(self&&answer==1)yes();}));
}
void Editor::pickAuthorSource(bool syncAfter){
    const auto view=p.snapshot();const auto links=view.ref.audioLinks;const auto video=view.ref.videoId;
    if(view.busy||video.isEmpty()||links.isEmpty()||youtubeID(url.getText().trim())!=video)return;
    PopupMenu menu;menu.addSectionHeader(String::fromUTF8("Аудиофайлы из описания видео"));
    int id=0;for(const auto& u:links){const auto name=URL::removeEscapeChars(u.upToFirstOccurrenceOf("?",false,false).fromLastOccurrenceOf("/",false,false));
        menu.addItem(++id,URL(u).getDomain()+"  /  "+name);}
    const auto anchor=&authorFiles;Component::SafePointer<Editor> self(this);
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(anchor).withDeletionCheck(*this).withMinimumWidth(270),[self,links,video,syncAfter](int selected){
        if(!self||!isPositiveAndBelow(selected-1,links.size()))return;
        const auto clicked=links[selected-1];const auto current=self->p.snapshot();
        if(current.busy||current.ref.videoId!=video||youtubeID(self->url.getText().trim())!=video||!current.ref.audioLinks.contains(clicked))return;
        self->ask(String::fromUTF8("Скачать файл по этой ссылке?"),
            clicked+String::fromUTF8("\n\nСсылка опубликована в описании видео. Подтверди, что правообладатель разрешает скачать этот файл."),
            [self,video,clicked,syncAfter]{if(!self)return;const auto live=self->p.snapshot();
                if(live.busy||live.ref.videoId!=video||youtubeID(self->url.getText().trim())!=video||!live.ref.audioLinks.contains(clicked))return;
                self->url.setText(clicked);self->p.openURL(clicked);self->pendingSync=syncAfter?self->p.snapshot().request:-1;});});
}
void Editor::updateFolderPath(){
    const auto path=p.downloadFolder().getFullPathName();downloadPath.setText(path,false);downloadPath.setTooltip(path);downloadPath.setCaretPosition(0);
}
void Editor::chooseDownloadFolder(){
    folderChooser=std::make_unique<FileChooser>(String::fromUTF8("Папка для новых аудиофайлов"),p.downloadFolder());
    Component::SafePointer<Editor> self(this);
    folderChooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,[self](const FileChooser& ch){
        if(!self)return;const auto dir=ch.getResult();if(dir==File{})return;
        const auto result=self->p.setDownloadFolder(dir);
        if(result.failed()){self->say(String::fromUTF8("Папка не сохранена: ")+result.getErrorMessage());return;}
        self->updateFolderPath();self->say(String::fromUTF8("Папка для новых файлов сохранена."));});
}
void Editor::submitURL(bool syncAfter){auto u=url.getText().trim();if(u.isEmpty()){say(String::fromUTF8("Вставь ссылку или выбери файл."));return;}
    if(directURL(u))ask(String::fromUTF8("Скачать аудио автора?"),u+String::fromUTF8("\n\nПодтверди, что правообладатель разрешает скачать этот файл."),[this,u,syncAfter]{p.openURL(u);pendingSync=syncAfter?p.snapshot().request:-1;});else {p.openURL(u);pendingSync=-1;}}
void Editor::browse(bool syncAfter){
    bool missing=p.snapshot().missing;chooser=std::make_unique<FileChooser>(String::fromUTF8("Открыть аудиофайл"),File{},"*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a;*.mp4");
    Component::SafePointer<Editor> self(this);chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[self,missing,syncAfter](const FileChooser& ch){auto f=ch.getResult();if(self&&f.existsAsFile()){self->p.openFile(f,missing);self->pendingSync=syncAfter?self->p.snapshot().request:-1;}});
}
bool Editor::isInterestedInFileDrag(const StringArray& f){return f.size()==1&&File(f[0]).hasFileExtension("wav;mp3;flac;aif;aiff;m4a;mp4");}
void Editor::filesDropped(const StringArray& f,int,int){if(isInterestedInFileDrag(f))p.openFile(File(f[0]),p.snapshot().missing);}
void Editor::makeSync(){
    auto s=p.snapshot();if(!s.media){if(!s.busy&&!s.ref.audioLinks.isEmpty()&&youtubeID(url.getText().trim())==s.ref.videoId)pickAuthorSource(true);else if(url.getText().trim().isNotEmpty())submitURL(true);else browse(true);return;}
    p.stopPreview();
    if(!bridge.ready()||s.bpm<=0){say(String::fromUTF8("WAV готов. Перетащи в Playlist; темп можно скопировать."));return;}
    if(p.transportRunning){say(String::fromUTF8("Сначала останови FL Studio."));return;}
    ask(String::fromUTF8("Выставить ")+String(s.bpm,1)+" BPM?",String::fromUTF8("Проверь, что в проекте нет активной автоматизации темпа. WAV нужно отдельно перетащить в Playlist."),
        [this,rev=s.revision,n=s.bpm]{auto cur=p.snapshot();if(cur.media&&cur.revision==rev&&cur.bpm==n&&!p.transportRunning)bridge.set(n);});
}
void Editor::setupPorts(){outs=MidiOutput::getAvailableDevices();ins=MidiInput::getAvailableDevices();outPort.clear(dontSendNotification);inPort.clear(dontSendNotification);
    int id=1;for(auto& x:outs)outPort.addItem(x.name,id++);id=1;for(auto& x:ins)inPort.addItem(x.name,id++);
    outPort.setTextWhenNothingSelected(String::fromUTF8("Выход: запрос → FL"));inPort.setTextWhenNothingSelected(String::fromUTF8("Вход: ответ ← FL"));}
void Editor::timerCallback(){
    bridge.poll();auto s=p.snapshot();if(!bridge.connected){armed=false;autoTempo.setToggleState(false,dontSendNotification);}
    const int available=(!s.busy&&!s.media&&!s.ref.videoId.isEmpty()&&youtubeID(url.getText().trim())==s.ref.videoId)?s.ref.audioLinks.size():0;
    const bool hasOriginal=s.media&&s.media->sourceFile!=File{}&&s.media->sourceFile!=s.media->wav;
    if(hasOriginal!=originalVisible){originalVisible=hasOriginal;resized();repaint();}
    if(hasOriginal){originalFile.setButtonText(String::fromUTF8("Показать ")+s.media->sourceFile.getFileExtension().substring(1).toUpperCase());originalFile.setTooltip(s.media->sourceFile.getFullPathName());}
    if(available!=offeredSources){offeredSources=available;authorFiles.setButtonText(String::fromUTF8("Файлы автора (")+String(available)+")");resized();repaint();}
    const bool changed=s.revision!=seen;
    if(changed){seen=s.revision;const bool automatic=s.fresh&&s.media&&armed&&bridge.ready()&&!p.transportRunning&&s.media->analysis.bpmConfidence>=.8&&!s.media->analysis.variableTempo&&s.bpm>=20;
        if(automatic)bridge.set(s.bpm);else if(s.request==pendingSync && s.media)makeSync();}
    if(!s.busy||s.request!=pendingSync)pendingSync=-1;
    if(!bpm.isBeingEdited())bpm.setText(s.bpm>0?String(s.bpm,1):"--",dontSendNotification);
    tempoDial.setValue(jmax(20.,s.bpm),dontSendNotification);keyDial.setValue(s.key,dontSendNotification);
    keys.setSelectedId(s.key+2,dontSendNotification);file.setButtonText(s.missing?String::fromUTF8("Найти файл"):String::fromUTF8("Открыть файл"));
    if(p.playing)play.setButtonText(String::fromUTF8("Стоп"));else play.setButtonText(String::fromUTF8("Слушать"));
    const bool ready=(bool)s.media; for(Component* c:std::initializer_list<Component*>{&play,&metro,&folder,&half,&twice,&tap,&keys,&bpm,&tempoDial,&keyDial})c->setEnabled(ready);
    copyB.setEnabled(ready&&s.bpm>0);copyK.setEnabled(ready&&s.key>=0);cancel.setEnabled(s.busy);sync.setEnabled(!s.busy);
    motion.setToggleState(s.reducedMotion,dontSendNotification);autoTempo.setEnabled(bridge.ready()||armed);undo.setEnabled(bridge.canRestore());
    String msg=Time::getMillisecondCounterHiRes()<hintUntil?hint:s.status;
    if(s.progress>=0&&s.busy)msg+="  "+String(roundToInt(s.progress*100))+"%";
    status.setText(msg,dontSendNotification);bridgeStatus.setText(bridge.text,dontSendNotification);
    String info=String::fromUTF8("Щелчок по волне: первая доля • колесо: масштаб");
    if(ready){auto& a=s.media->analysis;info=String::fromUTF8("Ритм ")+String(roundToInt(a.bpmConfidence*100))+"%";
        if(a.bpm>0)info+="  "+String(a.halfBpm,1)+" / "+String(a.bpm,1)+" / "+String(a.doubleBpm,1);
        if(a.variableTempo)info+=String::fromUTF8(" • переменный темп");
        info+=String::fromUTF8("     Тональность ")+String(roundToInt(a.keyConfidence*100))+"%";
        if(a.alternateKey>=0)info+=String::fromUTF8(" • ещё: ")+note(a.alternateKey);}
    if(!ready&&!s.busy&&s.ref.videoId.isNotEmpty())
        info=available?String::fromUTF8("Нажми «Файлы автора», выбери ссылку из описания и подтверди загрузку."):s.ref.discovery;
    help.setText(info,dontSendNotification);help.setTooltip(info);
    const bool active=p.playing.load();auto title=s.media?s.media->title:s.ref.title;
    if(isShowing() && (changed||active||wasPlaying||s.key!=paintedKey||paintedBridge!=bridge.connected||s.bpm!=paintedBpm||s.offset!=paintedOffset||msg!=paintedStatus||title!=paintedTitle||(s.busy&&!s.reducedMotion))){
        wave->repaint();drag->repaint();if((!active&&!wasPlaying) || changed || s.key!=paintedKey || s.bpm!=paintedBpm || msg!=paintedStatus || paintedBridge!=bridge.connected)repaint();
    }
    paintedKey=s.key;paintedBridge=bridge.connected;wasPlaying=active;paintedBpm=s.bpm;paintedOffset=s.offset;paintedStatus=msg;paintedTitle=title;
}
void Editor::paint(Graphics& g){
    const auto z=zones(getLocalBounds(),panel);auto s=p.snapshot();const bool loaded=(bool)s.media;g.fillAll(Colour(0xfff2f5ef));
    g.setColour(paper);g.fillRect(z.top);g.setColour(line);g.drawHorizontalLine(z.top.getBottom()-1,0,(float)getWidth());
    registration(g,9,8);registration(g,getWidth()-10,8);
    auto h=z.top.reduced(10,4);
    auto now=h.withRight(settings.getX()-7);
    if(settingsOpen){
        words(g,now.reduced(7,0).withTrimmedBottom(36),String::fromUTF8("ПАПКА ЗАГРУЗОК"),13,ink);
    }else{
    auto name=now.reduced(14,5);auto sub=name.removeFromBottom(17);
    words(g,name,loaded?s.media->title:(s.ref.title.isNotEmpty()?s.ref.title:String::fromUTF8("Источник не выбран")),17,ink);
    String meta=loaded?duration(s.media->duration())+"     /     "+String(s.media->rate/1000.,1)+" kHz     /     "+(s.media->pcm.getNumChannels()==1?String("MONO"):String("STEREO")):String::fromUTF8("WAV  /  MP3  /  FLAC  /  AIFF");
    words(g,sub,meta,11,quiet,false);}
    plate(g,z.source);auto source=z.source.reduced(12,5);lamp(g,{source.getX(),source.getCentreY()-4,8,8},loaded?mint:metal);
    words(g,source.withTrimmedLeft(16).withWidth(80),String::fromUTF8("ИСТОЧНИК"),13,ink);
    module(g,z.scope,String::fromUTF8("ОСЦИЛЛОГРАММА"),"WAVE",mint);
    module(g,z.tempo,String::fromUTF8("ТЕМП"),"BPM",mint);module(g,z.key,String::fromUTF8("ТОНАЛЬНОСТЬ"),"KEY",ice);
    auto guide=Rectangle<int>(metro.getRight()+6,play.getY(),z.scope.getRight()-metro.getRight()-15,play.getHeight());
    words(g,guide,String::fromUTF8("Маркер: щелчок   /   Масштаб: колесо"),12,Colour(0xff496a80),false,Justification::centredRight);
    auto hints=help.getBounds();g.setColour(Colour(0xffe2edf3));g.fillRect(hints.expanded(1,1));
    auto tempoArea=z.tempo.withTrimmedTop(24).reduced(8,3);
    auto info=tempoArea.withLeft(bpm.getRight()+10).withRight(tempoArea.getRight()-4).withBottom(bpm.getBottom());
    words(g,info.withBottom(info.getCentreY()),String::fromUTF8("УВЕРЕННОСТЬ"),11,Colour(0xff476881));
    auto meter=Rectangle<int>(info.getX(),info.getCentreY()+4,info.getWidth()-42,9);
    const auto confidence=loaded?jlimit(0.,1.,s.media->analysis.bpmConfidence):0.;
    const int segs=jlimit(4,18,meter.getWidth()/7);
    if(meter.getWidth()>30){g.setColour(Colour(0xffbecfdc));g.fillRect(meter);
        for(int i=0;i<segs;i++){int x=meter.getX()+i*meter.getWidth()/segs;
            g.setColour(loaded&&i<roundToInt(confidence*segs)?mint:Colour(0xffcfdee8));g.fillRect(x+1,meter.getY()+1,jmax(1,meter.getWidth()/segs-2),7);}
        words(g,{meter.getRight()+5,meter.getY()-4,35,16},loaded?String(roundToInt(confidence*100))+"%":String("--"),12,ink);}
    auto keysArea=z.key.withTrimmedTop(24).reduced(8,3);auto piano=keysArea.withLeft(keys.getRight()+9).withRight(keysArea.getRight()-4).withBottom(keys.getBottom());
    bool enough=piano.getWidth()>64;if(enough){words(g,piano.withBottom(piano.getCentreY()-1),String::fromUTF8("ТОНИКА"),11,Colour(0xff476881));keyStrip(g,piano.withTop(piano.getCentreY()+2).withHeight(17),s.key);}
    auto kfoot=keysArea.withTop(copyK.getY()).withBottom(copyK.getBottom()).withRight(copyK.getX()-5);
    words(g,kfoot,String::fromUTF8("Уверенность: ")+(loaded?String(roundToInt(s.media->analysis.keyConfidence*100))+"%":String("--")),12,ink);
    plate(g,z.send);auto exportLeft=z.send.reduced(13,5).withRight(drag->getX()-5);
    words(g,exportLeft.withHeight(24),String::fromUTF8("ЭКСПОРТ WAV"),14,ink);
    words(g,exportLeft.withTrimmedTop(23),loaded?String::fromUTF8("Готов к переносу"):String::fromUTF8("Ожидание файла"),12,loaded?mint:quiet,false);
    plate(g,z.midi);
    if(panel)words(g,z.midi.withTrimmedTop(35).reduced(9,0).withHeight(17),String::fromUTF8("Назначь скрипт BIT HOP двум MIDI-портам FL Studio и выбери их ниже."),12,ink,false);
    g.setColour(Colour(0xffe0ebf3));g.fillRect(z.foot);g.setColour(line);g.fillRect(z.foot.getX(),z.foot.getY(),z.foot.getWidth(),1);
    lamp(g,{13,z.foot.getCentreY()-4,8,8},s.busy?gold:loaded?mint:metal);
    words(g,z.foot.reduced(14,0),String("VST3"),11,quiet,true,Justification::centredRight);
}
void Editor::resized(){
    const auto z=zones(getLocalBounds(),panel);
    motion.setBounds(z.top.withTrimmedLeft(z.top.getWidth()-153).reduced(7,8));
    settings.setBounds(motion.getX()-108,z.top.getCentreY()-14,96,28);
    for(Component* c:std::initializer_list<Component*>{&downloadPath,&chooseDownload,&openDownload})c->setVisible(settingsOpen);
    if(settingsOpen){auto prefs=z.top.reduced(17,0).withRight(settings.getX()-10).withTop(z.top.getY()+30).withHeight(29);
        openDownload.setBounds(prefs.removeFromRight(121).reduced(2,0));chooseDownload.setBounds(prefs.removeFromRight(91).reduced(2,0));downloadPath.setBounds(prefs.reduced(1,0));}
    auto src=z.source.reduced(7,6).withTrimmedLeft(99);
    authorFiles.setVisible(offeredSources>0);cancel.setVisible(offeredSources==0);
    if(offeredSources>0)authorFiles.setBounds(src.removeFromRight(140).reduced(2,0));else cancel.setBounds(src.removeFromRight(76).reduced(2,0));file.setBounds(src.removeFromRight(117).reduced(2,0));loadURL.setBounds(src.removeFromRight(122).reduced(2,0));url.setBounds(src.reduced(1,0));
    auto scope=z.scope.withTrimmedTop(24).reduced(4);
    auto trans=scope.removeFromBottom(33);scope.removeFromBottom(3);help.setBounds(scope.removeFromBottom(22));scope.removeFromBottom(2);wave->setBounds(scope);
    play.setBounds(trans.removeFromLeft(100).reduced(1,1));auto click=trans.removeFromLeft(82);metro.setColour(ToggleButton::textColourId,ink);
    // This switch sits on a pale faceplate, unlike the switches in the dark rails.
    metro.setBounds(click.reduced(4,0));
    auto tempo=z.tempo.withTrimmedTop(23).reduced(6,4);auto trow=tempo.removeFromBottom(25);
    half.setBounds(trow.removeFromLeft(40).reduced(1,0));twice.setBounds(trow.removeFromLeft(40).reduced(1,0));tap.setBounds(trow.removeFromLeft(48).reduced(2,0));copyB.setBounds(trow.removeFromRight(jmin(134,trow.getWidth())).reduced(1,0));
    auto dialRect=[&](Rectangle<int>& a,Slider& dial){int width=jmin(59,a.getHeight()+4);auto r=a.removeFromLeft(width);dial.setBounds(r.withSizeKeepingCentre(jmin(width,59),jmin(r.getHeight(),59)));};
    dialRect(tempo,tempoDial);bpm.setBounds(tempo.removeFromLeft(99).withSizeKeepingCentre(95,jmin(39,tempo.getHeight()-2)));
    auto k=z.key.withTrimmedTop(23).reduced(6,4);auto kr=k.removeFromBottom(25);copyK.setBounds(kr.removeFromRight(jmin(134,kr.getWidth())).reduced(1,0));
    dialRect(k,keyDial);{int kw=jlimit(126,154,k.getWidth()/2);auto value=k.removeFromLeft(kw);keys.setBounds(value.withSizeKeepingCentre(kw-3,jmin(35,value.getHeight()-2)));}
    auto send=z.send.reduced(9,10);send.removeFromLeft(134);sync.setBounds(send.removeFromRight(jmin(223,send.getWidth()/3)).reduced(2,0));
    folder.setBounds(send.removeFromRight(124).reduced(2,0));originalFile.setVisible(originalVisible);if(originalVisible)originalFile.setBounds(send.removeFromRight(123).reduced(2,0));drag->setBounds(send.reduced(3,0));
    auto m=z.midi.reduced(7,5);auto mr=m.removeFromTop(29);cfg.setBounds(mr.removeFromLeft(115).reduced(1,0));undo.setBounds(mr.removeFromRight(124).reduced(1,0));
    autoTempo.setBounds(mr.removeFromRight(103).reduced(2,0));bridgeStatus.setBounds(mr.reduced(4,0));
    for(Component* c:std::initializer_list<Component*>{&outPort,&inPort,&connect})c->setVisible(panel);
    if(panel){m.removeFromTop(19);auto row=m.removeFromTop(30);connect.setBounds(row.removeFromRight(117).reduced(1,0));outPort.setBounds(row.removeFromLeft(row.getWidth()/2).reduced(1,0));inPort.setBounds(row.reduced(1,0));}
    status.setBounds(z.foot.reduced(26,2).withTrimmedRight(112));
}
}
