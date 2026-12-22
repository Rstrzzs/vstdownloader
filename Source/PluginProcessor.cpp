#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>
namespace bh {
Processor::Processor():Processor(cacheRoot().getParentDirectory().getChildFile("download-folder.xml")) {}
Processor::Processor(const File& where):AudioProcessor(BusesProperties().withInput("In", AudioChannelSet::stereo(),true).withOutput("Out",AudioChannelSet::stereo(),true)),prefs(where) {}
File Processor::downloadFolder() const {
    // Read on worker/settings actions only. Changes are shared across live instances; never in processBlock.
    if(prefs.existsAsFile() && prefs.getSize()>0 && prefs.getSize()<64*1024)
        if(auto xml=XmlDocument::parse(prefs); xml && xml->hasTagName("BitHopFolder")){
            const auto path=xml->getStringAttribute("path");
            if(File::isAbsolutePath(path))return File(path);
        }
    return cacheRoot();
}
Result Processor::setDownloadFolder(const File& dir){
    if(!dir.isDirectory())return Result::fail(String::fromUTF8("Выбери существующую папку."));
    TemporaryFile probe(dir.getChildFile("bit-hop-write-probe"));
    {auto out=probe.getFile().createOutputStream();if(!out||!out->writeByte(0))return Result::fail(String::fromUTF8("В эту папку нельзя записывать файлы."));
        out->flush();if(out->getStatus().failed())return Result::fail(String::fromUTF8("Не удалось записать проверочный файл."));}
    if(prefs.getParentDirectory().createDirectory().failed())return Result::fail(String::fromUTF8("Не удалось создать каталог настроек."));
    XmlElement xml("BitHopFolder");xml.setAttribute("path",dir.getFullPathName());TemporaryFile tmp(prefs);
    if(!xml.writeTo(tmp.getFile())||!tmp.overwriteTargetFileWithTemporary())return Result::fail(String::fromUTF8("Не удалось сохранить настройку."));
    return Result::ok();
}
Processor::~Processor(){ ++epoch; net.cancel(); jobs.removeAllJobs(true,-1); }
bool Processor::isBusesLayoutSupported(const BusesLayout& l) const {
    auto o=l.getMainOutputChannelSet(); return (o==AudioChannelSet::mono()||o==AudioChannelSet::stereo())&&o==l.getMainInputChannelSet();
}
void Processor::prepareToPlay(double rate,int){hostRate=rate;stopPreview();cursor=0;playSeconds=0;}
void Processor::processBlock(AudioBuffer<float>& b,MidiBuffer& midi){
    ScopedNoDenormals denorm; midi.clear();
    bool moving=false;
    if(auto* h=getPlayHead()) if(auto pos=h->getPosition()) moving=pos->getIsPlaying()||pos->getIsRecording();
    transportRunning.store(moving);
    if(moving){playing=false;return;}
    if(!playing.load(std::memory_order_relaxed)) return;
    const SpinLock::ScopedTryLockType guard(mediaLock); if(!guard.isLocked() || !onAudio || hostRate<=0) return;
    auto& m=*onAudio; int end=m.pcm.getNumSamples(); if(rewind.exchange(false)) cursor=0;
    double speed=m.rate/hostRate, bpm=liveBpm.load(), off=liveOffset.load();
    bool ticking=click.load()&&bpm>=20;
    for(int i=0;i<b.getNumSamples();++i,cursor+=speed){
        auto a=(int)cursor; if(a>=end){playing=false;break;} auto next=jmin(a+1,end-1);
        auto frac=(float)(cursor-a); float tick=0;
        if(ticking && cursor/m.rate>=off){
            const auto dt=std::fmod(cursor/m.rate-off,60/bpm);
            if(dt<0.022) tick=(float)(0.16*std::exp(-dt*155)*std::sin(dt*2*MathConstants<double>::pi*1450));
        }
        for(int ch=0;ch<b.getNumChannels();++ch){
            const auto* src=m.pcm.getReadPointer(jmin(ch,m.pcm.getNumChannels()-1)); const float dry=b.getSample(ch,i);
            const float p=0.76f*(src[a]+frac*(src[next]-src[a]))+tick;
            if(std::abs(dry)<=1.0f) b.setSample(ch,i,dry+jlimit(-1.0f-dry,1.0f-dry,p));
        }
    }
    playSeconds.store(cursor/m.rate);
}
void Processor::preview(){ const ScopedLock l(cs); if(!view.media||transportRunning.load()) return; rewind=true;playing=true; }
ViewState Processor::snapshot() const {const ScopedLock l(cs);return view;}
void Processor::clearMediaLocked(){playing=false;{const SpinLock::ScopedLockType guard(mediaLock);onAudio=nullptr;} view.media.reset();playSeconds=0;}
void Processor::cancel(){++epoch;net.cancel();const ScopedLock l(cs);view.busy=false;view.status=juce::String::fromUTF8("Отменено");view.progress=-1;view.fresh=false;}
void Processor::openFile(File f,bool relink){ Saved saved; if(relink){auto old=snapshot();saved={old.bpm,old.offset,old.key,true,old.title};} start(f,{},saved); }
void Processor::openURL(String u){start({},u.trim(),{});}
void Processor::start(File f,String u,Saved sv){
    const int serial=++epoch; net.cancel(); String creatorTitle;
    {
        const ScopedLock l(cs);clearMediaLocked();view.request=serial;view.busy=true;view.missing=false;view.fresh=false;view.status=juce::String::fromUTF8("Открываю источник…");view.progress=-1;
        view.path=f.getFullPathName();view.sourcePath=sv.sourcePath;view.title=sv.restore?sv.title:f.getFileNameWithoutExtension();view.bpm=sv.bpm;view.offset=sv.offset;view.key=sv.key;
        if(u.isNotEmpty()&&view.ref.audioLinks.contains(u)) creatorTitle=view.ref.title; else view.ref={};
    }
    jobs.addJob([this,serial,f=std::move(f),u=std::move(u),sv=std::move(sv),creatorTitle=std::move(creatorTitle)]() mutable {
        const auto stop=[this,serial]{return epoch.load()!=serial;}; if(stop()) return;
        const auto report=[this,&stop](String msg,double val){const ScopedLock l(cs);if(!stop()){view.status=std::move(msg);view.progress=val;}};
        try{
            const auto dir=downloadFolder(); String saveExt; std::unique_ptr<TemporaryFile> tmp;
            String name=sv.restore&&sv.title.isNotEmpty()?sv.title:f.getFileNameWithoutExtension();
            if(u.isNotEmpty()){
                if(auto id=youtubeID(u);id.isNotEmpty()){
                    report(juce::String::fromUTF8("Получение карточки YouTube…"),-1);auto ref=fetchReference(id,stop,net);
                    const ScopedLock l(cs); if(stop())return;view.ref=std::move(ref);view.status=view.ref.discovery;view.busy=false;view.progress=-1; return;
                }
                if(!directURL(u)) throw Failure{juce::String::fromUTF8("Нужна ссылка YouTube либо прямая HTTPS-ссылка автора на WAV, MP3 или FLAC.")};
                tmp=std::make_unique<TemporaryFile>(".download"); f=tmp->getFile();
                auto leaf=URL::removeEscapeChars(URL(u).getSubPath(false).fromLastOccurrenceOf("/",false,false));name=creatorTitle.isNotEmpty()?creatorTitle:leaf.upToLastOccurrenceOf(".",false,false);saveExt=leaf.fromLastOccurrenceOf(".",false,false).toLowerCase();
                report(juce::String::fromUTF8("Загрузка…"),-1);download(u,f,stop,report,net);
            }
            auto m=prepare(f,name,stop,report,dir,sv.existingPreparedWav,saveExt);
            // Keep the original-download shortcut on project reopen, but never read its contents or re-download.
            if(sv.existingPreparedWav && sv.sourcePath.isNotEmpty()){
                File original(sv.sourcePath);
                if(original.hasFileExtension("mp3;flac;wav") && original.getParentDirectory()==m->wav.getParentDirectory() && original.existsAsFile())
                    m->sourceFile=original;
            }
            const ScopedLock l(cs); if(stop())return;
            view.media=m;view.path=m->wav.getFullPathName();view.sourcePath=m->sourceFile.getFullPathName();view.title=m->title;
            view.bpm=sv.restore?sv.bpm:m->analysis.bpm;view.key=sv.restore?sv.key:m->analysis.key;
            view.offset=jlimit(0.0,m->duration(),sv.restore?sv.offset:m->analysis.firstBeatSeconds);
            liveBpm=view.bpm; liveOffset=view.offset;
            {const SpinLock::ScopedLockType guard(mediaLock);onAudio=m.get();}
            view.progress=-1;view.busy=false;view.missing=false;view.fresh=!sv.restore;view.revision++;
            view.status=juce::String::fromUTF8("WAV готов. Перетащи его в Playlist.");
        } catch(const Failure& e){const ScopedLock l(cs);if(!stop()){view.status=e.reason;view.progress=-1;view.busy=false;view.missing=sv.restore&&!f.existsAsFile();}}
        catch(...){const ScopedLock l(cs);if(!stop()){view.status=juce::String::fromUTF8("Не удалось обработать источник.");view.progress=-1;view.busy=false;}}
    });
}
void Processor::correctBPM(double n){ if(!std::isfinite(n)||n<20||n>400)return;const ScopedLock l(cs);view.bpm=std::round(n*10)/10;liveBpm=view.bpm; }
void Processor::correctKey(int k){const ScopedLock l(cs); view.key=jlimit(-1,23,k);}
void Processor::correctOffset(double s){const ScopedLock l(cs); if(!view.media||!std::isfinite(s))return;view.offset=jlimit(0.0,view.media->duration(),s);liveOffset=view.offset;}
void Processor::setReducedMotion(bool b){const ScopedLock l(cs);view.reducedMotion=b;}
void Processor::getStateInformation(MemoryBlock& out){
    auto s=snapshot(); XmlElement x("BitHopState");x.setAttribute("version",1);x.setAttribute("wav",s.path);x.setAttribute("title",s.title);
    x.setAttribute("downloadedSource",s.sourcePath);x.setAttribute("bpm",s.bpm);x.setAttribute("key",s.key);x.setAttribute("offset",s.offset);x.setAttribute("reducedMotion",s.reducedMotion);
    copyXmlToBinary(x,out);
}
void Processor::setStateInformation(const void* data,int n){
    if(n<=0||n>256*1024)return;auto x=getXmlFromBinary(data,n);
    if(!x||!x->hasTagName("BitHopState")||x->getIntAttribute("version")!=1)return;
    const auto path=x->getStringAttribute("wav");setReducedMotion(x->getBoolAttribute("reducedMotion"));
    if(path.isEmpty()||!File::isAbsolutePath(path))return;
    auto bpm=x->getDoubleAttribute("bpm");if(!std::isfinite(bpm)||bpm<20||bpm>400)bpm=0;
    auto off=x->getDoubleAttribute("offset");if(!std::isfinite(off))off=0;
    auto original=x->getStringAttribute("downloadedSource");if(!File::isAbsolutePath(original)||original.length()>4096)original.clear();
    start(File(path),{},{bpm,off,jlimit(-1,23,x->getIntAttribute("key",-1)),true,x->getStringAttribute("title").substring(0,160),true,original});
}
AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new bh::Processor();}
