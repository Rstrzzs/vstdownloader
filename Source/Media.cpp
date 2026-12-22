#include "Media.h"
#include "Mp3Reader.h"
#include <cmath>
#include <filesystem>
namespace bh {
namespace {
constexpr int64 maxFile = 192LL * 1024 * 1024;
void check(const Cancel& stop) { if (stop()) throw Failure{juce::String::fromUTF8("Отменено")}; }
bool safeHTTPS(const String& raw) {
    return raw.length() <= 4096 && raw.startsWithIgnoreCase("https://")
        && !raw.containsAnyOf(" \r\n\t\\") && !raw.substring(8).upToFirstOccurrenceOf("/", false, false).contains("@")
        && URL(raw).getDomain().isNotEmpty();
}
void readNet(URL url, OutputStream& dest, int64 cap, const Cancel& stop, const Update& report, Network& io, String extraHeaders={}) {
    auto web = std::make_shared<WebInputStream>(url, false);
    web->withConnectionTimeout(6000).withNumRedirectsToFollow(0);
    if(extraHeaders.isNotEmpty())web->withExtraHeaders(extraHeaders);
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
std::filesystem::path nativePath(const File& f){return std::filesystem::u8path(f.getFullPathName().toStdString());}
File publishNoReplace(const File& staged,const File& dir,const String& stem,const String& ext,const Cancel& stop){
    // Identical outputs can be shared. Never replace a different, preexisting or concurrently published file.
    // Atomic hardlink from closed, private staging when supported; create-only copy otherwise.
    String stagedHash;
    for(int k=0;k<256;++k){
        check(stop); File dest=dir.getChildFile(stem+(k==0?String{}:"-"+String(k+1))+"."+ext);
        if(dest.exists() || dest.isSymbolicLink()){
            if(!dest.isSymbolicLink()&&dest.existsAsFile()&&dest.getSize()==staged.getSize()){
                if(stagedHash.isEmpty())stagedHash=SHA256(staged).toHexString();
                if(SHA256(dest).toHexString()==stagedHash)return dest;
            }
            continue;
        }
        std::error_code e;std::filesystem::create_hard_link(nativePath(staged),nativePath(dest),e);
        if(!e)return dest;
        if(std::filesystem::copy_file(nativePath(staged),nativePath(dest),std::filesystem::copy_options::none,e))return dest;
        if(e==std::errc::file_exists)continue;
        throw Failure{String::fromUTF8("Не удалось сохранить файл. Проверь папку загрузок и свободное место.")};
    }
    throw Failure{String::fromUTF8("Имя файла занято. Выбери другую папку загрузок.")};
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
    URL u(url); auto host=u.getDomain().toLowerCase().trimCharactersAtEnd(".");
    if(host=="youtu.be"||host=="youtube.com"||host.endsWith(".youtube.com")||host=="youtube-nocookie.com"||host.endsWith(".youtube-nocookie.com")||host=="googlevideo.com"||host.endsWith(".googlevideo.com")) return false;
    auto path=u.getSubPath(false).toLowerCase();
    return path.endsWith(".wav")||path.endsWith(".mp3")||path.endsWith(".flac");
}
File cacheRoot() { return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("BIT HOP").getChildFile("Audio"); }
StringArray creatorAudioLinks(const String& description){
    // Description is untrusted text, never commands, headers or URLs to fetch automatically.
    StringArray suggestions;auto text=description.substring(0,32000);int p=0;
    while(p<text.length() && suggestions.size()<8){
        int at=text.indexOfIgnoreCase(p,"https://");if(at<0)break;
        int end=at+8;
        while(end<text.length() && !CharacterFunctions::isWhitespace(text[end])
              && text[end]!='<' && text[end]!='>' && text[end]!='"' && text[end]!=39 && text[end]!=0x200b)++end;
        p=end; auto link=text.substring(at,end).trimCharactersAtEnd(".,;:!?)]}");
        if(!directURL(link))continue;
        auto rawHost=link.substring(8).upToFirstOccurrenceOf("/",false,false).toLowerCase();
        if(rawHost.endsWith(":443"))rawHost=rawHost.dropLastCharacters(4);
        auto host=rawHost.trimCharactersAtEnd(".");
        if(!host.containsChar('.')||!host.containsOnly("abcdefghijklmnopqrstuvwxyz0123456789.-")||host.startsWithChar('.')||host.contains("..")
           ||host.containsOnly("0123456789.")||!CharacterFunctions::isLetter(host.fromLastOccurrenceOf(".",false,false)[0])
           ||host.endsWith(".local")||host.endsWith(".localhost")||host.endsWith(".internal")||host.endsWith(".lan")||host.endsWith(".arpa")
           ||host.endsWith(".onion")||host.endsWith(".home")||host.endsWith(".invalid"))continue;
        if(!suggestions.contains(link))suggestions.add(link);
    }
    return suggestions;
}
bool applyVideoSnippet(const var& data,Reference& ref){
    ref.audioLinks.clear();auto list=data.getProperty("items",{});auto* items=list.getArray();
    if(!items||items->isEmpty())return false;
    const auto item=items->getReference(0); const auto snippet=item.getProperty("snippet",{});
    const auto expected=ref.videoId;const auto returned=item.getProperty("id",{}).toString();
    if(!snippet.isObject()||(expected.isNotEmpty()&&returned!=expected))return false;
    const auto title=snippet.getProperty("title",{}).toString().substring(0,200);
    if(title.isNotEmpty())ref.title=title;
    ref.audioLinks=creatorAudioLinks(snippet.getProperty("description",{}).toString());
    return true;
}
Reference fetchReference(const String& id,const Cancel& stop,Network& io) {
    Reference ref;ref.videoId=id;
    const auto url=URL("https://www.youtube.com/oembed").withParameter("url","https://www.youtube.com/watch?v="+id).withParameter("format","json");
    try{
        MemoryOutputStream data; readNet(url,data,128*1024,stop,{},io);
        const auto meta=JSON::parse(data.toString());ref.title=meta.getProperty("title",{}).toString().substring(0,200);
        const auto img=meta.getProperty("thumbnail_url",{}).toString(); const auto host=URL(img).getDomain();
        if(safeHTTPS(img) && (host=="i.ytimg.com"||host=="img.youtube.com")){
            MemoryOutputStream pic;readNet(URL(img),pic,1024*1024,stop,{},io);ref.image=ImageFileFormat::loadFrom(pic.getData(),pic.getDataSize());
        }
    }catch(const Failure&){check(stop);}
    const auto key=SystemStats::getEnvironmentVariable("BITHOP_YOUTUBE_API_KEY",{}).trim();
    ref.discovery=String::fromUTF8("Нет ключа YouTube Data API. Вставь прямую ссылку автора на аудио или открой свой экспорт.");
    if(key.isNotEmpty()){
        ref.discovery=String::fromUTF8("Не удалось прочитать описание видео. Вставь прямую ссылку автора или открой файл.");
        if(key.length()<=256 && key.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")){
            const auto api=URL("https://youtube.googleapis.com/youtube/v3/videos").withParameter("id",id)
                .withParameter("part","snippet").withParameter("fields","items(id,snippet(title,description))");
            try{
                MemoryOutputStream json;readNet(api,json,384*1024,stop,{},io,"X-Goog-Api-Key: "+key+"\r\n");
                if(applyVideoSnippet(JSON::parse(json.toString()),ref))
                    ref.discovery=ref.audioLinks.isEmpty()?String::fromUTF8("В описании нет прямого аудиофайла. Вставь ссылку автора или открой файл."):
                        String::fromUTF8("В описании есть аудиофайл. Выбери ссылку автора и подтверди загрузку.");
            }catch(const Failure&){check(stop);}
        }
    }
    if(ref.title.isEmpty()&&ref.audioLinks.isEmpty()) ref.discovery=String::fromUTF8("Карточка недоступна. Вставь прямую ссылку автора на аудио или открой свой файл.");
    return ref;
}
void download(const String& url,const File& temp,const Cancel& stop,const Update& report,Network& io){
    if(!directURL(url)) throw Failure{juce::String::fromUTF8("Нужна прямая HTTPS-ссылка автора на WAV, MP3 или FLAC.")};
    auto out=temp.createOutputStream(); if(!out) throw Failure{juce::String::fromUTF8("Не удалось открыть временный файл.")};
    readNet(URL(url),*out,maxFile,stop,report,io); out->flush(); if(out->getStatus().failed()) throw Failure{juce::String::fromUTF8("Ошибка записи на диск.")};
}
std::shared_ptr<Media> prepare(const File& src,const String& title,const Cancel& stop,const Update& report,File outputFolder,bool existingPreparedWav,String storeOriginalAs){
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
    if(storeOriginalAs.isNotEmpty()){
        const bool valid=storeOriginalAs=="mp3"?mp3:(storeOriginalAs=="wav"?rd->getFormatName().containsIgnoreCase("WAV"):
            storeOriginalAs=="flac"&&rd->getFormatName().containsIgnoreCase("FLAC"));
        if(!valid)throw Failure{String::fromUTF8("Содержимое файла не соответствует расширению ссылки.")};
    }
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
    rd.reset();check(stop);
    auto dir=outputFolder==File{}?cacheRoot():outputFolder;
    const bool managed=(existingPreparedWav||src.getParentDirectory()==dir)&&src.hasFileExtension("wav")&&pcmWave(src);
    const bool keep=storeOriginalAs.isNotEmpty(); String stem;
    if(!managed||keep){
        if(dir==cacheRoot()&&!dir.isDirectory())dir.createDirectory();
        if(!dir.isDirectory())throw Failure{String::fromUTF8("Папка загрузок недоступна. Выбери существующую папку в настройках.")};
        auto hashStream=src.createInputStream();if(!hashStream)throw Failure{String::fromUTF8("Файл исчез во время обработки.")};
        auto hash=SHA256(*hashStream).toHexString();hashStream.reset();check(stop);
        auto slug=File::createLegalFileName(media->title).substring(0,50).trim();if(slug.isEmpty())slug="Beat";
        stem=slug+"-"+hash.substring(0,20);
        if(keep && (storeOriginalAs!="wav"||!pcmWave(src))){
            // Here src is a complete private download, not a local user's editable original.
            // Copy to destination-local private staging, so cross-volume downloads can also be published atomically.
            TemporaryFile saved(dir.getChildFile("bit-hop-source."+storeOriginalAs));
            report(String::fromUTF8("Сохранение исходного аудио"),-1);
            if(!src.copyFileTo(saved.getFile()))throw Failure{String::fromUTF8("Не удалось сохранить исходное аудио в выбранную папку.")};
            check(stop);media->sourceFile=publishNoReplace(saved.getFile(),dir,stem+(storeOriginalAs=="wav"?"-source":""),storeOriginalAs,stop);
        }
    }
    report(String::fromUTF8("Анализ ритма и тональности…"),-1);
    media->analysis=bithop::analyzeBeat(mono,media->rate,stop);check(stop);
    if(managed){media->wav=src;if(keep)media->sourceFile=src;return media;}
    {
        TemporaryFile tmp(dir.getChildFile(stem+".wav"));auto temp=tmp.getFile();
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
        check(stop);media->wav=publishNoReplace(temp,dir,stem,"wav",stop);
    }
    if(keep&&media->sourceFile==File{})media->sourceFile=media->wav;
    return media;
}
}
