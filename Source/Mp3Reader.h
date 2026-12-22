#pragma once
// Private implementation included by Media.cpp only. Original upstream header + license
// in third_party/dr_mp3, pinned in README; no executable, network or system codecs.
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_FLOAT_OUTPUT
#define DR_MP3_NO_STDIO
#define DRMP3_API static
#include "third_party/dr_mp3/dr_mp3.h"
namespace bh {
class GaplessMp3Reader final : public AudioFormatReader {
    drmp3 mp3{}; Cancel stop; int64 cursor=0; bool opened=false;
    std::array<float, 4096*2> interleaved{};
    static size_t read(void* ctx,void* out,size_t count) {
        auto& self=*static_cast<GaplessMp3Reader*>(ctx);
        if(self.stop())return 0;
        return (size_t) jmax(0,self.input->read(out,(int)jmin<size_t>(count,0x7fffffffu)));
    }
    static drmp3_bool32 seek(void* ctx,int offset,drmp3_seek_origin whence) {
        auto& self=*static_cast<GaplessMp3Reader*>(ctx);
        if(self.stop())return DRMP3_FALSE;
        int64 base=whence==DRMP3_SEEK_SET?0:whence==DRMP3_SEEK_CUR?self.input->getPosition():self.input->getTotalLength();
        const int64 pos=base+offset;
        return pos>=0&&pos<=self.input->getTotalLength()&&self.input->setPosition(pos)?DRMP3_TRUE:DRMP3_FALSE;
    }
    static drmp3_bool32 tell(void* ctx,drmp3_int64* out) {
        auto& self=*static_cast<GaplessMp3Reader*>(ctx);
        *out=self.input->getPosition();return DRMP3_TRUE;
    }
public:
    GaplessMp3Reader(std::unique_ptr<InputStream> in,const Cancel& cancel)
        :AudioFormatReader(in.release(),"MP3 / dr_mp3"),stop(cancel){
        opened=drmp3_init(&mp3,&read,&seek,&tell,nullptr,this,nullptr)!=0;
        if(!opened||mp3.channels<1||mp3.channels>2)return;
        const auto frames=drmp3_get_pcm_frame_count(&mp3); // Scans actual frames if Xing/Info is absent.
        if(frames==0||frames>(drmp3_uint64)std::numeric_limits<int>::max()||stop())return;
        lengthInSamples=(int64)frames;numChannels=mp3.channels;sampleRate=mp3.sampleRate;
        bitsPerSample=32;usesFloatingPointData=true;
    }
    ~GaplessMp3Reader()override {if(opened)drmp3_uninit(&mp3);}
    bool readSamples(int* const* dest,int channels,int offset,int64 start,int frames)override {
        if(!opened||!dest||start<0||stop())return false;
        if(start!=cursor&&!drmp3_seek_to_pcm_frame(&mp3,(drmp3_uint64)start))return false;
        cursor=start;
        while(frames>0){
            if(stop())return false;
            const int count=jmin(frames,4096);
            const auto got=drmp3_read_pcm_frames_f32(&mp3,(drmp3_uint64)count,interleaved.data());
            if(got!=(drmp3_uint64)count) return false; // Never invent a tail after incomplete input.
            for(int ch=0;ch<channels;++ch)if(dest[ch]){
                auto* out=reinterpret_cast<float*>(dest[ch])+offset;const unsigned int src=jmin((unsigned int)ch,numChannels-1);
                for(int i=0;i<count;++i)out[i]=interleaved[(size_t)i*numChannels+src];
            }
            cursor+=count;offset+=count;frames-=count;
        }return true;
    }
};
}
