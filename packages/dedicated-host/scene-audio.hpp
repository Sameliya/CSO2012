#pragma once
#include "scene-data.hpp"
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#pragma comment(lib,"winmm.lib")

namespace Scene2012 {
// Called on the render thread. No callbacks into the host and no file I/O.
// The driver owns only the submitted PCM blocks, never the voice samples.
class Audio {
    static constexpr unsigned rate=44100, frames=rate/100, blocks=4;
    using Clock=std::chrono::steady_clock;
    using Samples=std::array<std::int16_t,frames*2>;
    struct Block {
        WAVEHDR header{};
        Samples samples{};
        bool queued=false;
    };
    struct Format {
        unsigned offset=0, length=0, hz=0, channels=0, stride=0, bytes=0;
    };
    struct Voice {
        Format format{};
        Bytes pcm;
        unsigned cursor=0,phase=0;
        std::uint64_t order=0;
        float left=0,right=0;
        float sample(unsigned index,unsigned channel) const {
            const auto *p=pcm.data()+index*format.stride+channel*format.bytes;
            if (format.bytes==1) return (int(p[0])-128)/128.f;
            std::int16_t value;
            std::memcpy(&value,p,sizeof(value));
            return value/32768.f;
        }
    };
    std::array<Voice,24> voices{};
    std::unique_ptr<Block[]> buffers;
    HWAVEOUT device=nullptr;
    unsigned next=0;
    Clock::time_point silentUntil{};

    static bool parse(const Bytes &data,Format &f) {
        if (data.size()<44 || data.size()>4*1024*1024 ||
            std::memcmp(data.data(),"RIFF",4) || std::memcmp(data.data()+8,"WAVE",4)) return false;
        const auto word=[&](unsigned p) {
            return unsigned(data[p])|(unsigned(data[p+1])<<8);
        };
        const auto dword=[&](unsigned p) { return word(p)|(word(p+2)<<16); };
        const unsigned size=static_cast<unsigned>(data.size());
        if (dword(4)!=size-8) return false;
        unsigned chunks=0;
        for (unsigned at=12;at<size;) {
            if (size-at<8 || ++chunks>256) return false;
            const unsigned bytes=dword(at+4),start=at+8;
            if (bytes>size-start) return false;
            if (!std::memcmp(data.data()+at,"fmt ",4)) {
                if (f.hz || bytes<16 || word(start)!=WAVE_FORMAT_PCM) return false;
                f.channels=word(start+2);
                f.hz=dword(start+4);
                const unsigned bits=word(start+14);
                if ((f.channels!=1 && f.channels!=2) || (bits!=8 && bits!=16) ||
                    f.hz<4000 || f.hz>96000) return false;
                f.bytes=bits/8;
                f.stride=f.channels*f.bytes;
                if (word(start+12)!=f.stride || dword(start+8)!=f.hz*f.stride) return false;
            } else if (!std::memcmp(data.data()+at,"data",4)) {
                if (f.offset || !bytes || bytes>2*1024*1024) return false;
                f.offset=start;
                f.length=bytes;
            }
            at=start+bytes;
            // A final odd-sized data chunk may omit the alignment byte.
            if (at<size) at+=bytes&1;
        }
        return f.hz && f.length && !(f.length%f.stride) && f.length/f.stride<=f.hz*30;
    }
    void failed(MMRESULT result) {
        ++failures;
        lastError=result;
    }
    void close() {
        if (!device) return;
        // Reset synchronously returns queued blocks before unprepare.
        const auto reset=waveOutReset(device);
        if (reset!=MMSYSERR_NOERROR) failed(reset);
        bool busy=false;
        for (unsigned i=0;i<blocks;++i) {
            auto &header=buffers[i].header;
            if (!(header.dwFlags&WHDR_PREPARED)) continue;
            const auto result=waveOutUnprepareHeader(device,&header,sizeof(header));
            if (result!=MMSYSERR_NOERROR) { failed(result); busy=true; }
        }
        const auto closed=waveOutClose(device);
        if (closed!=MMSYSERR_NOERROR) {
            failed(closed);
            // A failed reset and close can leave the driver holding pointers.
            // In this exceptional case retain its small allocation until exit.
            if (busy) buffers.release();
        }
        device=nullptr;
        buffers.reset();
    }
    std::int16_t output(float x) {
        // Soft knee at 80% of full scale. Keep quiet details linear and
        // approach full scale smoothly when several loud sounds overlap.
        const float amplitude=std::abs(x);
        if (amplitude>.8f) {
            x=std::copysign(1.f-.04f/(amplitude-.6f),x);
            ++limited;
        }
        return static_cast<std::int16_t>(std::lround(x*32767.f));
    }
    void mix(Samples &pcm) {
        std::array<float,frames*2> sum{};
        unsigned used=0;
        for (auto &v:voices) {
            if (!v.order) continue;
            const auto &f=v.format;
            const unsigned count=f.length/f.stride;
            unsigned i=0;
            for (;i<frames && v.cursor<count;++i) {
                const unsigned following=(std::min)(v.cursor+1,count-1);
                const float weight=static_cast<float>(v.phase)/rate;
                const auto value=[&](unsigned channel) {
                    const float a=v.sample(v.cursor,channel);
                    return a+(v.sample(following,channel)-a)*weight;
                };
                const float left=value(0);
                sum[2*i]+=v.left*left;
                sum[2*i+1]+=v.right*(f.channels==1?left:value(1));
                v.phase+=f.hz;
                v.cursor+=v.phase/rate;
                v.phase%=rate;
            }
            used=(std::max)(used,i);
            if (v.cursor>=count) v.order=0;
        }
        mixed+=used;
        for (unsigned i=0;i<frames;++i) {
            pcm[2*i]=output(sum[2*i]);
            pcm[2*i+1]=output(sum[2*i+1]);
            if (pcm[2*i] || pcm[2*i+1]) ++nonzero;
        }
    }
public:
    std::uint64_t played=0,rejected=0,mixed=0,submitted=0,dropped=0,failures=0,nonzero=0,limited=0;
    MMRESULT lastError=MMSYSERR_NOERROR;

    explicit Audio(bool audible) {
        if (!audible) return;
        WAVEFORMATEX format{WAVE_FORMAT_PCM,2,rate,rate*4,4,16,0};
        buffers=std::make_unique<Block[]>(blocks);
        const auto result=waveOutOpen(&device,WAVE_MAPPER,&format,0,0,CALLBACK_NULL);
        if (result!=MMSYSERR_NOERROR) {
            failed(result);
            device=nullptr;
            buffers.reset();
            return;
        }
        for (unsigned i=0;i<blocks;++i) {
            auto &block=buffers[i];
            block.header.lpData=reinterpret_cast<LPSTR>(block.samples.data());
            block.header.dwBufferLength=sizeof(block.samples);
            const auto prepared=waveOutPrepareHeader(device,&block.header,sizeof(block.header));
            if (prepared!=MMSYSERR_NOERROR) { failed(prepared); close(); return; }
        }
    }
    Audio(const Audio &)=delete;
    Audio &operator=(const Audio &)=delete;
    ~Audio() { close(); }
    bool audible() const { return device!=nullptr; }
    unsigned active() const {
        unsigned count=0;
        for (const auto &voice:voices) if (voice.order) ++count;
        return count;
    }
    void play(const Bytes &wave,float gain,float pan) {
        Format format;
        if (!std::isfinite(gain) || !std::isfinite(pan) || !parse(wave,format)) {
            ++rejected;
            return;
        }
        gain=std::clamp(gain,0.f,1.f);
        pan=std::clamp(pan,-1.f,1.f);
        if (!gain) return;
        // Unused slots have order zero. If all are busy, replace the oldest.
        auto &v=*std::min_element(voices.begin(),voices.end(),
            [](const Voice &a,const Voice &b){return a.order<b.order;});
        if (v.order) ++dropped;
        v.pcm.assign(wave.begin()+format.offset,wave.begin()+format.offset+format.length);
        v.format=format;
        v.cursor=v.phase=0;
        v.left=gain*(1.f-(std::max)(pan,0.f));
        v.right=gain*(1.f+(std::min)(pan,0.f));
        v.order=++played;
    }
    void tick() {
        if (!active()) return;
        if (!device) {
            // Keep the same 40 ms lookahead in silent mode. A render stall
            // must not cause unbounded catch-up work on the following tick.
            const auto now=Clock::now();
            if (silentUntil<now) silentUntil=now;
            Samples discard{};
            for (unsigned i=0;i<blocks && silentUntil<now+std::chrono::milliseconds(40) && active();++i) {
                mix(discard);
                silentUntil+=std::chrono::milliseconds(10);
            }
            return;
        }
        for (unsigned i=0;i<blocks && active();++i) {
            auto &block=buffers[next];
            if (block.queued && !(block.header.dwFlags&WHDR_DONE)) return;
            mix(block.samples);
            const auto result=waveOutWrite(device,&block.header,sizeof(block.header));
            if (result!=MMSYSERR_NOERROR) { failed(result); close(); return; }
            block.queued=true;
            submitted+=frames;
            next=(next+1)%blocks;
        }
    }
};
} // namespace Scene2012
