#include "Media.h"
#include "Mp3Reader.h"
#include <cmath>
namespace bh {
namespace {
constexpr int64 maxFile = 192LL * 1024 * 1024;
void check(const Cancel& stop) { if (stop()) throw Failure{juce::String::fromUTF8("Отменено")}; }
bool safeHTTPS(const String& raw) {
    return raw.length() <= 4096 && raw.startsWithIgnoreCase("https://")
        && !raw.containsAnyOf(" \r\n\t\\") && !raw.substring(8).upToFirstOccurrenceOf("/", false, false).contains("@")
        && URL(raw).getDomain().isNotEmpty();
}
void readNet(URL url, OutputStream& dest, int64 cap, const Cancel& stop, const Update& report, Network& io) {
    auto web = std::make_shared<WebInputStream>(url, false);
    web->withConnectionTimeout(6000).withNumRedirectsToFollow(0);
    io.active.store(web);
    struct Guard { Network& n; ~Guard() { n.active.store(nullptr); } } guard{io};
    check(stop);
    if (!web->connect(nullptr) || web->isError() || web->getStatusCode() < 200 || web->getStatusCode() >= 300)
        throw Failure{juce::String::fromUTF8("Нет доступа к источнику. Проверь интернет или укажи прямую ссылку без перенаправлений.")};
    auto total = web->getTotalLength();
    if (total > cap) throw Failure{juce::String::fromUTF8("Источник превышает лимит размера.")};
    std::array<char, 32768> buf{}; int64 pos = 0;
    while (!web->isExhausted()) {
        check(stop); const int n=web->read(buf.data(), (int)buf.size());
        if (n <= 0) break;
        pos += n;
        if (pos > cap || !dest.write(buf.data(), (size_t)n)) throw Failure{juce::String::fromUTF8("Не удалось сохранить данные: размер или место на диске.")};
        if (report) report(juce::String::fromUTF8("Загрузка: ")+String(pos/1024)+juce::String::fromUTF8(" КиБ"), total>0 ? (double)pos/(double)total : -1.0);
    }
    check(stop);
    if (pos==0 || web->isError() || (total>=0 && pos!=total)) throw Failure{juce::String::fromUTF8("Загрузка прервалась. Попробуй ещё раз.")};
}
bool pcmWave(const File& f) {
    auto s=f.createInputStream(); if(!s || s->readIntBigEndian()!=0x52494646) return false;
    s->readInt(); if(s->readIntBigEndian()!=0x57415645) return false;
    for(int k=0;k<64 && !s->isExhausted();++k) {
        auto id=s->readIntBigEndian(); auto n=(uint32_t)s->readInt(); auto pos=s->getPosition();
        if(id==0x666d7420 && n>=16) { auto tag=(uint16_t)s->readShort(); if(tag==1||tag==3) return true;
            if(tag==0xfffe && n>=40 && s->setPosition(pos+24)){auto sub=s->readInt(); return sub==1||sub==3;} return false; }
        if(!s->setPosition(pos+(int64)n+(n&1u))) break;
    } return false;
}
}
String youtubeID(const String& raw) {
    if(!safeHTTPS(raw)) return {};
    URL u(raw); auto d=u.getDomain().toLowerCase(); auto path=u.getSubPath(false).upToFirstOccurrenceOf("#",false,false).trimCharactersAtStart("/");
    String id;
    if(d=="youtu.be") id=path;
    else if(d=="youtube.com"||d=="www.youtube.com"||d=="m.youtube.com"||d=="music.youtube.com"){
        if(path=="watch"){auto i=u.getParameterNames().indexOf("v"); if(i>=0) id=u.getParameterValues()[i];}
        else if(path.startsWith("shorts/")||path.startsWith("live/")||path.startsWith("embed/")) id=path.fromFirstOccurrenceOf("/",false,false);
    }
    return id.length()==11 && id.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ? id : String{};
}
bool directURL(const String& url) {
    if(!safeHTTPS(url)) return false;
    URL u(url); auto host=u.getDomain().toLowerCase();
    if(host=="youtu.be"||host=="youtube.com"||host.endsWith(".youtube.com")||host=="googlevideo.com"||host.endsWith(".googlevideo.com")) return false;
    auto path=u.getSubPath(false).toLowerCase();
    return path.endsWith(".wav")||path.endsWith(".mp3")||path.endsWith(".flac");
}
File cacheRoot() { return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("BIT HOP").getChildFile("Audio"); }
Reference fetchReference(const String& id,const Cancel& stop,Network& io) {
    const auto url=URL("https://www.youtube.com/oembed").withParameter("url","https://www.youtube.com/watch?v="+id).withParameter("format","json");
    MemoryOutputStream data; readNet(url,data,128*1024,stop,{},io);
    const auto meta=JSON::parse(data.toString()); Reference ref{meta.getProperty("title",{}).toString().substring(0,200),{}};
    if(ref.title.isEmpty()) throw Failure{juce::String::fromUTF8("YouTube не вернул название. Можно открыть аудиофайл.")};
    const auto img=meta.getProperty("thumbnail_url",{}).toString(); const auto host=URL(img).getDomain();
    if(safeHTTPS(img) && (host=="i.ytimg.com"||host=="img.youtube.com")){
        try{MemoryOutputStream pic; readNet(URL(img),pic,1024*1024,stop,{},io); ref.image=ImageFileFormat::loadFrom(pic.getData(),pic.getDataSize());}
        catch(const Failure&){check(stop);}
    } return ref;
}
void download(const String& url,const File& temp,const Cancel& stop,const Update& report,Network& io){
    if(!directURL(url)) throw Failure{juce::String::fromUTF8("Нужна прямая HTTPS-ссылка автора на WAV, MP3 или FLAC.")};
    auto out=temp.createOutputStream(); if(!out) throw Failure{juce::String::fromUTF8("Не удалось открыть временный файл.")};
    readNet(URL(url),*out,maxFile,stop,report,io); out->flush(); if(out->getStatus().failed()) throw Failure{juce::String::fromUTF8("Ошибка записи на диск.")};
}
std::shared_ptr<Media> prepare(const File& src,const String& title,const Cancel& stop,const Update& report){
    check(stop); if(!src.existsAsFile()) throw Failure{juce::String::fromUTF8("Файл не найден. Нажми «Найти файл».")};
    if(src.getSize()>maxFile || src.getSize()<=0) throw Failure{juce::String::fromUTF8("Лимит исходного файла: 192 МиБ.")};
    AudioFormatManager fm; fm.registerBasicFormats();
    auto input=src.createInputStream(); if(!input) throw Failure{juce::String::fromUTF8("Не удалось прочитать файл.")};
    // MPEG input must not use a length estimated from bitrate. This also covers .download temp files.
    std::array<unsigned char,3> head{};const int headerSize=input->read(head.data(),3);input->setPosition(0);
    std::unique_ptr<AudioFormatReader> rd;
    const bool mp3=src.hasFileExtension("mp3")||(headerSize==3&&
        ((head[0]=='I'&&head[1]=='D'&&head[2]=='3')||(head[0]==0xff&&(head[1]&0xe0)==0xe0)));
    if(mp3){
        auto reader=std::make_unique<GaplessMp3Reader>(std::move(input),stop);
        if(reader->lengthInSamples>0)rd=std::move(reader);
    }else rd.reset(fm.createReaderFor(std::move(input)));
    check(stop);
    if(!rd) throw Failure{juce::String::fromUTF8("Не удалось декодировать файл. Выбери WAV, MP3 или FLAC.")};
    auto n=rd->lengthInSamples; const auto c=rd->numChannels;
    if(c<1||c>2||rd->sampleRate<8000||rd->sampleRate>192000||!std::isfinite(rd->sampleRate)||n<=0||n>15*60*rd->sampleRate||n*(int64)(c+1)>64LL*1024*1024)
        throw Failure{juce::String::fromUTF8("Поддерживаются моно/стерео до 15 минут; лимит декодированных рабочих буферов 256 МиБ.")};
    auto media=std::make_shared<Media>(); media->rate=rd->sampleRate; media->title=title.substring(0,160);
    media->pcm.setSize((int)c,(int)n); std::vector<float> mono((size_t)n);
    for(int i=0;i<n;i+=32768){
        check(stop); auto count=(int)jmin<int64>(32768,n-i);
        if(!rd->read(&media->pcm,i,count,i,true,true)) throw Failure{juce::String::fromUTF8("Ошибка декодирования.")};
        for(int j=i;j<i+count;++j){
            float a=media->pcm.getSample(0,j), b=c==1?a:media->pcm.getSample(1,j);
            if(!std::isfinite(a)||!std::isfinite(b)) throw Failure{juce::String::fromUTF8("Аудио содержит некорректные отсчёты.")};
            mono[(size_t)j]=a*0.5f+b*0.5f;
            auto& bin=media->waveform[(size_t)((int64)j*(int64)media->waveform.size()/n)]; bin=jmax(bin,std::abs(a),std::abs(b));
        }
        report(juce::String::fromUTF8("Декодирование"),(double)(i+count)/n);
    }
    rd.reset(); report(juce::String::fromUTF8("Анализ ритма и тональности…"),-1); media->analysis=bithop::analyzeBeat(mono,media->rate,stop); check(stop);
    auto dir=cacheRoot(); if(dir.createDirectory().failed()) throw Failure{juce::String::fromUTF8("Не удалось создать папку WAV.")};
    const bool managed=src.getParentDirectory()==dir && src.hasFileExtension("wav");
    if(managed){media->wav=src; return media;}
    auto hashStream=src.createInputStream(); if(!hashStream) throw Failure{juce::String::fromUTF8("Файл исчез во время обработки.")};
    auto hash=SHA256(*hashStream).toHexString(); hashStream.reset(); check(stop);
    auto slug=File::createLegalFileName(media->title).substring(0,50).trim(); if(slug.isEmpty()) slug="Beat";
    auto dest=dir.getChildFile(slug+"-"+hash.substring(0,20)+".wav");
    if(!dest.existsAsFile()){
        TemporaryFile tmp(dest); auto temp=tmp.getFile();
        if(pcmWave(src)){report(juce::String::fromUTF8("Копирование WAV без изменений"),-1); if(!src.copyFileTo(temp)) throw Failure{juce::String::fromUTF8("Не удалось скопировать WAV.")};}
        else{
            WavAudioFormat wav; std::unique_ptr<OutputStream> out=temp.createOutputStream(); if(!out) throw Failure{juce::String::fromUTF8("Не удалось создать WAV.")};
            auto opts=AudioFormatWriterOptions{}.withBitsPerSample(32).withSampleRate(media->rate).withNumChannels((int)c).withSampleFormat(AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto wr=wav.createWriterFor(out,opts); if(!wr) throw Failure{juce::String::fromUTF8("Не удалось открыть WAV для записи.")};
            for(int i=0;i<n;i+=32768){check(stop); auto cnt=(int)jmin<int64>(32768,n-i);
                if(!wr->writeFromAudioSampleBuffer(media->pcm,i,cnt)) throw Failure{juce::String::fromUTF8("Ошибка записи WAV.")};
                report(juce::String::fromUTF8("Подготовка WAV"),(double)(i+cnt)/n);}
            if(!wr->flush()) throw Failure{juce::String::fromUTF8("Не удалось завершить запись WAV.")}; wr.reset();
        }
        check(stop); if(!tmp.overwriteTargetFileWithTemporary()&&!dest.existsAsFile()) throw Failure{juce::String::fromUTF8("Не удалось сохранить WAV.")};
    }
    media->wav=dest; return media;
}
}
