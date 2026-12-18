// Synthetic tests for the host and supervisor.
#define WIN32_LEAN_AND_MEAN
#include "arguments.hpp"
#include "commerce-flow.hpp"
#include "pair-flow.hpp"
#include "duo-flow.hpp"
#include "solo-seat.hpp"
#include "scene-input.hpp"
#include <xinput.h>
#include <shellapi.h>
#include <cassert>
#include <cstdio>
#include <limits>
#pragma comment(lib, "shell32.lib")

// Substitute the device, clock and foreground window only while including the
// supervisor's pad adapter. These tests never read a real controller or window.
namespace PadFixture {
    static XINPUT_GAMEPAD pad{};
    static DWORD index=XUSER_MAX_COUNT, polls=0;
    static ULONGLONG now=0;
    static const wchar_t *foreground=L"Reunion2012View";
    static DWORD read(DWORD slot,XINPUT_STATE *state) {
        assert(slot<XUSER_MAX_COUNT);
        ++polls;
        if (slot!=index) return ERROR_DEVICE_NOT_CONNECTED;
        state->Gamepad=pad;
        return ERROR_SUCCESS;
    }
    static int windowClass(HWND,wchar_t *name,int size) {
        return swprintf_s(name,size,L"%ls",foreground);
    }
}
#define XInputGetState PadFixture::read
#define GetTickCount64() PadFixture::now
#define GetForegroundWindow() reinterpret_cast<HWND>(1)
#define GetClassNameW PadFixture::windowClass
#include "duo-pad.hpp"
#undef GetClassNameW
#undef GetForegroundWindow
#undef GetTickCount64
#undef XInputGetState

namespace Game2012 {
#include "game-sweep.hpp"
}

static void checkPairFlow() {
    PairFlow flow;
    BYTE data[]={1,1,0,0,0,2,0,0,0};
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Invalid && !flow.done());
    assert(flow.observe("Pair: iden") && flow.observe("tities\n"));
    for (size_t i=0;i<sizeof(data);++i) assert(flow.inspect(data,i)==LobbyFrame::Incomplete);
    data[5]=1;
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Invalid);
    data[5]=2;
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Ready && flow.owner==1 && flow.guest==2);
    data[0]=2;
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Invalid);
    assert(flow.observe("Pair: departure requested\n"));
    data[1]=3;
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Invalid);
    data[1]=1;
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Ready && !flow.done());
    assert(flow.observe("Pair: owner removed\n") && flow.done());
    assert(flow.inspect(data,sizeof(data))==LobbyFrame::Invalid);
}

static void checkDuoModes() {
    assert(!DuoMode::parse(static_cast<const char *>(nullptr)));
    assert(!DuoMode::parse(static_cast<const wchar_t *>(nullptr)));
    for (unsigned seat:{0u,1u,2u}) for (unsigned variant:{0u,1u,2u}) for (unsigned kitMask:{0u,1u,2u,3u}) {
        const bool check=variant>0, both=variant==2;
        std::string name=seat ? "game-duo-seat"+std::to_string(seat) : "game-duo-world";
        if (check) name+="-check";
        if (both) name+="-both";
        if (kitMask) name+="-kit"+std::to_string(kitMask);
        const std::wstring wide(name.begin(),name.end());
        for (const auto mode:{DuoMode::parse(name.c_str()),DuoMode::parse(wide.c_str())}) {
            assert(mode && mode.world==(seat==0) && mode.seat==seat && mode.check==check && mode.both==both);
            assert(!mode.network && !mode.probe && mode.kitMask==kitMask);
        }
    }
    for (const std::string name:{"","game-duo-","game-pair-room","game-duo-WORLD","game-duo-seat",
        "game-duo-seat0","game-duo-seat3","game-duo-seat01","game-duo-seat12","game-duo-seat-1",
        "game-duo-world-check-both-both","game-duo-seat1-both","game-duo-world-check-check","game-duo-world-live","game-duo-check-seat1","game-duo-seat2-check ",
        "game-duo-seat2\n","game-duo-world +command"," game-duo-world","game-duo-world-seat1",
        "game-duo-world-kit0","game-duo-world-kit4","game-duo-world-kit","game-duo-world-kit01",
        "game-duo-seat1-kit2-check","game-duo-world-check-kit2-both","game-duo-seat2-check-kit3-kit1",
        "game-duo-seat2-kit+1","game-duo-seat2-kit1 "}) {
        assert(!DuoMode::parse(name.c_str()) && !DuoMode::parse(std::wstring(name.begin(),name.end()).c_str()));
    }
    assert(!DuoMode::parse(L"game-duo-seat１") && !DuoMode::parse(L"game-duo-world-kit１"));
}

static void checkNetworkSeats() {
    using namespace Scene2012;
    for (const std::string bad:{"game-net-","game-net-world","game-net-world-probe","game-net-seat0",
        "game-net-seat3","game-net-seat01","game-net-seat2-check","game-net-seat1-check-both",
        "game-net-seat1-probe-check","game-net-seat2-probe-probe","game-net-seat1-probe ",
        "game-net-seat1 +command","game-duo-seat1-probe","game-duo-world-probe",
        "game-net-seat1-kit1-probe","game-net-seat2-probe-kit0","game-net-world-kit1","game-net-seat2-probe-kit12"}) {
        assert(!DuoMode::parse(bad.c_str()) && !DuoMode::parse(std::wstring(bad.begin(),bad.end()).c_str()));
    }
    for (unsigned seat:{1u,2u}) for (bool probe:{false,true}) {
        const auto name="game-net-seat"+std::to_string(seat)+(probe?"-probe":"");
        for (unsigned mask:{1u,2u,3u}) {
            const auto equipped=name+"-kit"+std::to_string(mask);
            const auto mode=DuoMode::parse(equipped.c_str());
            const auto wideMode=DuoMode::parse(std::wstring(equipped.begin(),equipped.end()).c_str());
            assert(mode && mode.kitMask==mask && wideMode && wideMode.kitMask==mask);
            assert(mode.network && mode.seat==seat && mode.probe==probe && !mode.world && !mode.check && !mode.both);
        }
        const std::wstring wide(name.begin(),name.end());
        for (const auto mode:{DuoMode::parse(name.c_str()),DuoMode::parse(wide.c_str())}) {
            assert(mode && mode.network && mode.seat==seat && mode.probe==probe);
            assert(!mode.world && !mode.both && !mode.check && !mode.kitMask);
            DuoFlow flow(mode);
            unsigned state[]{0x32564c44,3-seat,1};
            const auto *bytes=reinterpret_cast<const BYTE *>(state);
            assert(!flow.accept(bytes,sizeof(state)) && !flow.serial);
            state[1]=seat;
            assert(flow.accept(bytes,sizeof(state)) && !flow.accept(bytes,sizeof(state)));
            const ViewMode view{mode.check,true,mode.seat,mode.both,mode.network,mode.probe};
            assert(!view.split() && !view.usePad() && view.hidden()==probe);
            assert(view.supervisorSeconds()==(probe?70u:1845u) && view.playSeconds()==1830);
            FrameHeader header{0x57454956,360,FrameHeader::infected,2};
            assert(view.accepts(header,359,1));
            ++header.serial;
            assert(view.accepts(header,360,2)==!probe);
            unsigned attacks=0,reloads=0,turns=0,lateMotion=0;
            for (unsigned frame=1;frame<=360;++frame) {
                const auto input=view.probeInput(frame);
                assert(input.valid() && !input.dy);
                if (!probe || frame<6 || frame==360) {
                    assert(!input.buttons && !input.dx);
                } else if (frame<=24) {
                    assert(input.buttons==(seat==1?InputFrame::forward:InputFrame::right));
                    assert(input.dx==(seat==1?-40:32));
                    ++turns;
                } else if (input.buttons==InputFrame::attack) {
                    assert(frame==(seat==1?32u:40u));
                    ++attacks;
                } else if (input.buttons==InputFrame::reload) {
                    assert(frame==(seat==1?55u:60u));
                    ++reloads;
                } else if (input.buttons) {
                    assert(frame>=72 && input.buttons==InputFrame::forward && input.dx);
                    if (frame>300) ++lateMotion;
                } else assert(!input.dx);
            }
            if (probe) assert(attacks==1 && reloads==1 && turns==19 && lateMotion && lateMotion<59);
        }
    }
    NetworkAim aim;
    float view[]{4,130,7};
    aim.apply(view,1,true,false);
    assert(view[0]==4 && view[1]==130);
    // Replay the same stale server angle for each local turn. Both the
    // displayed direction and the next delta must reflect the last command.
    const InputFrame turn{0,10,-1};
    for (int i=0;i<5;++i) {
        view[0]=4; view[1]=130;
        aim.apply(view,1,true,false);
        assert(view[0]==4-i && view[1]==130-i*10 && view[2]==7);
        turn.look(view,1.f);
        aim.sent(1,true,view[0],view[1]);
    }
    view[0]=10; view[1]=-90;
    aim.apply(view,2,true,false);
    assert(view[0]==10 && view[1]==-90);
    aim.sent(2,true,2,80);
    aim.apply(view,2,true,true);
    assert(view[0]==10 && view[1]==-90);
    aim.apply(view,2,false,false);
    assert(view[0]==10 && view[1]==-90);
    aim.sent(2,false,2,80);
    aim.apply(view,2,true,false);
    assert(view[0]==10 && view[1]==-90);
    std::puts("Network seats: local aim, spawn sync, exclusive controls and probe bounds passed.");
}

// Rejected packets must not advance the serial, remove a player or end the session.
static void rejectDuo(DuoFlow &flow,const BYTE *body,unsigned size) {
    const auto before=flow;
    assert(!flow.accept(body,size));
    assert(flow.serial==before.serial && flow.mask==before.mask && flow.closed==before.closed);
}

static void checkDuoFlow() {
    static_assert(DuoMode::maxBody==49152 && DuoMode::maxSerial==100000);
    for (unsigned seat:{1u,2u}) {
        DuoFlow view(DuoMode::parse(seat==1 ? "game-duo-seat1" : "game-duo-seat2-check"));
        std::vector<BYTE> state(DuoMode::maxBody+1);
        auto packet=[&](unsigned who,unsigned serial) {
            const unsigned header[]{0x32564c44,who,serial};
            std::memcpy(state.data(),header,sizeof(header));
            return state.data();
        };
        rejectDuo(view,nullptr,12);
        rejectDuo(view,packet(3-seat,1),12);
        for (unsigned serial:{0u,2u}) rejectDuo(view,packet(seat,serial),12);
        for (unsigned n:{0u,8u,11u,DuoMode::maxBody+1}) rejectDuo(view,packet(seat,1),n);
        state[0]^=1;
        rejectDuo(view,state.data(),12);
        assert(view.accept(packet(seat,1),12));
        rejectDuo(view,packet(seat,1),12);
        assert(view.accept(packet(seat,2),DuoMode::maxBody));
        view.serial=DuoMode::maxSerial-1;
        assert(view.accept(packet(seat,DuoMode::maxSerial),12));
        rejectDuo(view,packet(seat,DuoMode::maxSerial+1),12);
    }

    DuoFlow world(DuoMode::parse(L"game-duo-world-check")), invalid(DuoMode{});
    unsigned ids[]{1,0x7fffffff,0};
    const BYTE *identities=reinterpret_cast<const BYTE *>(ids);
    rejectDuo(invalid,identities,8);
    rejectDuo(world,nullptr,8);
    for (unsigned n:{0u,4u,7u,9u}) rejectDuo(world,identities,n);
    for (unsigned i:{0u,1u}) {
        const auto saved=ids[i];
        for (unsigned id:{0u,ids[1-i],0x80000000u,0xffffffffu}) {
            ids[i]=id;
            rejectDuo(world,identities,8);
        }
        ids[i]=saved;
    }
    DuoCommand input[2]{{0x32434c44,1,1,0,0x3fff,90,-720,500,-500},
                        {0x32434c44,2,1,0,0,-90,720,-500,500}}, decoded[2]{};
    const BYTE *bytes=reinterpret_cast<const BYTE *>(input);
    rejectDuo(world,bytes,64);
    assert(world.accept(identities,8) && world.serial==1 && world.mask==3 && !world.closed);
    rejectDuo(world,identities,8);
    for (unsigned n:{0u,32u,63u}) rejectDuo(world,bytes,n);
    BYTE extra[65]{};
    std::memcpy(extra,bytes,64);
    rejectDuo(world,extra,sizeof(extra));
    assert(DuoCommand::batch(bytes,1,3,decoded)==3 && !std::memcmp(input,decoded,64));
    const auto rejectBatch=[&] {
        rejectDuo(world,bytes,64);
        try { DuoCommand::batch(bytes,1,3,decoded); }
        catch (const char *) { return; }
        assert(false);
    };
    for (auto &command:input) {
        const auto saved=command;
        command.type=0; rejectBatch(); command=saved;
        command.seat=3-saved.seat; rejectBatch(); command=saved;
        command.serial=2; rejectBatch(); command=saved;
        command.close=3; rejectBatch(); command=saved;
        command.buttons=0x4000; rejectBatch(); command=saved;
        const float inf=std::numeric_limits<float>::infinity();
        for (auto field:{&DuoCommand::pitch,&DuoCommand::yaw,&DuoCommand::forward,&DuoCommand::side}) {
            const float over=std::nextafter(std::abs(saved.*field),inf);
            for (float bad:{over,-over,inf,-inf,std::numeric_limits<float>::quiet_NaN()}) {
                command.*field=bad;
                rejectBatch();
            }
            command=saved;
        }
    }
    // All combinations of continue, leave and final acknowledgement. A remaining
    // player stays in the original slot and the other 32 bytes must be zero.
    for (unsigned short a=0;a<=2;++a) for (unsigned short b=0;b<=2;++b) {
        input[0].close=a;
        input[1].close=b;
        if ((a==2)!=(b==2)) { rejectBatch(); continue; }
        auto session=world;
        const unsigned mask=(a==1?0u:1u)|(b==1?0u:2u);
        assert(DuoCommand::batch(bytes,1,3,decoded)==mask);
        assert(session.accept(bytes,64) && session.serial==2 && session.mask==mask);
        assert(session.closed==(!mask || a==2));
        rejectDuo(session,bytes,64);
        if (session.closed) {
            DuoCommand replay[2]{input[0],input[1]};
            for (auto &cmd:replay) { ++cmd.serial; cmd.close=0; }
            const BYTE blank[64]{};
            rejectDuo(session,mask ? reinterpret_cast<const BYTE *>(replay) : blank,64);
            continue;
        }
        if (mask==3) continue;
        const unsigned active=mask==1?0:1;
        BYTE next[64]{};
        auto survivor=input[active];
        survivor.serial=2;
        std::memcpy(next+32*active,&survivor,32);
        for (unsigned i=32*(1-active);i<32*(2-active);++i) {
            next[i]=1;
            rejectDuo(session,next,64);
            next[i]=0;
        }
        assert(session.accept(next,64) && !session.closed && session.mask==mask);
        survivor.serial=3;
        survivor.close=2;
        std::memcpy(next+32*active,&survivor,32);
        assert(session.accept(next,64) && session.closed && session.mask==mask);
        survivor.serial=4;
        survivor.close=0;
        std::memcpy(next+32*active,&survivor,32);
        rejectDuo(session,next,64);
    }
    world.serial=DuoMode::maxSerial;
    for (auto &command:input) { command.close=0; command.serial=world.serial; }
    assert(world.accept(bytes,64) && !world.closed);
    for (auto &command:input) ++command.serial;
    rejectDuo(world,bytes,64);
    std::puts("Duo pipes: modes, IDs, state bounds, commands, departure and finish checks passed.");
}

static void checkCommerce() {
    CommerceFlow shop(13), stock(14);
    BYTE snapshot[2+CommercePacket::fixed+3]{};
    const unsigned length=sizeof(snapshot)-2;
    snapshot[0]=static_cast<BYTE>(length); snapshot[1]=static_cast<BYTE>(length>>8);
    BYTE *progress=snapshot+3, *loadout=progress+28, *offers=loadout+31, *basic=offers+143;
    progress[0]=0x9d; progress[1]=9; progress[5]=0xa8; progress[7]=1; progress[9]=1;
    loadout[0]=0x4d; loadout[1]=2; loadout[6]=4; offers[0]=0x48; offers[2]=5;
    basic[0]=0x98; basic[1]=5; basic[CommercePacket::basicSize]=0x9a;
    const BYTE leave[]={6,0,13,2,0,0,0,0};
    const BYTE select[]={6,0,13,0,0xcb,2,114,1};
    const BYTE buy[]={6,0,13,0,115,2,19,2};
    const BYTE ok[]={6,0,13,0,123,2,210,1};
    for (auto *flow:{&shop,&stock}) {
        assert(flow->inspect(snapshot,sizeof(snapshot))==LobbyFrame::Invalid);
        assert(flow->observe("Commerce: pro") && flow->observe("file\n"));
        for (size_t n=0;n<sizeof(snapshot);++n)
            assert(flow->inspect(snapshot,n)==LobbyFrame::Incomplete);
        snapshot[2]=1;
        assert(flow->inspect(snapshot,sizeof(snapshot))==LobbyFrame::Invalid);
        snapshot[2]=0;
        assert(flow->inspect(snapshot,sizeof(snapshot))==LobbyFrame::Ready);
        assert(!flow->observe("Commerce: buy 21 123456\n"));
    }
    assert(!stock.observe("Commerce: page=14 state=2\n"));
    assert(stock.observe("Commerce: page=14 state=0\n"));
    assert(stock.inspect(leave,sizeof(leave))==LobbyFrame::Invalid);
    const BYTE closeStock[]={6,0,14,2,0,0,0,0};
    assert(stock.inspect(closeStock,sizeof(closeStock))==LobbyFrame::Ready);
    assert(stock.observe("Commerce: closed\n") && stock.done());
    assert(shop.observe("Commerce: page=13 state=0\n"));
    assert(shop.inspect(select,sizeof(select))==LobbyFrame::Ready);
    assert(!shop.observe("Commerce: page=13 state=2\n"));
    assert(shop.observe("Commerce: page=13 state=1\n"));
    assert(shop.inspect(buy,sizeof(buy))==LobbyFrame::Ready);
    assert(!shop.observe("Commerce: buy 21 123456\n"));
    assert(shop.observe("Commerce: page=13 state=2\n"));
    assert(shop.inspect(ok,sizeof(ok))==LobbyFrame::Ready);
    assert(shop.observe("Commerce: buy 21 123456\n"));
    assert(!shop.observe("Commerce: buy 21 123456\n"));
    assert(shop.inspect(snapshot,sizeof(snapshot))==LobbyFrame::Invalid);
    snapshot[2]=1;
    ++progress[1];
    assert(shop.inspect(snapshot,sizeof(snapshot))==LobbyFrame::Invalid);
    --progress[1];
    assert(shop.inspect(snapshot,sizeof(snapshot))==LobbyFrame::Ready);
    assert(shop.observe("Commerce: page=13 state=3\n"));
    assert(shop.inspect(leave,sizeof(leave))==LobbyFrame::Ready);
    assert(!shop.done() && shop.observe("Commerce: closed\n") && shop.done());
    assert(shop.inspect(leave,sizeof(leave))==LobbyFrame::Invalid);

    constexpr unsigned decoder=0x4567;
    const BYTE open[]={6,0,14,0,0xbb,3,0xf2,2}; // LuckyItem at (955,754)
    const BYTE draw[]={6,0,14,0,0xfa,1,0x30,2}; // BoxButton at (506,560)
    const BYTE doubleDraw[]={6,0,14,1,0xfa,1,0x30,2};
    const BYTE cancel[]={6,0,14,0,0x04,3,0x5b,2};
    const BYTE closeResult[]={6,0,14,0,0xdf,2,0x03,2};
    const char *boxMain="Commerce: page=14 state=0\n";
    const char *boxView="Commerce: page=14 state=4\n";
    const char *boxResult="Commerce: page=14 state=5\n";
    const char *drawRequest="Commerce: draw 17767\n";
    auto profile=[&](BYTE code,BYTE boxes,unsigned slot,BYTE chips,bool prize=true) {
        std::vector<BYTE> bytes(std::begin(snapshot),std::end(snapshot));
        bytes[2]=code;
        bytes[3+26]=boxes;
        auto row=[&](unsigned key,unsigned id,BYTE count,BYTE active) {
            BYTE item[21]{static_cast<BYTE>(key),static_cast<BYTE>(key>>8),1,
                          static_cast<BYTE>(id),static_cast<BYTE>(id>>8),count,0,active};
            ++bytes[2+CommercePacket::fixed+1];
            bytes.insert(bytes.end(),std::begin(item),std::end(item));
        };
        if (chips) row(slot,165,chips,0);
        if (code==CommercePacket::boxSuccess) {
            if (prize) row(309,309,1,1);
            const BYTE receipt[]={0x4e,4,1,0x49,0x75,0,0,0xff,0xff,0,0,4,0x35,1};
            bytes.insert(bytes.end(),std::begin(receipt),std::end(receipt));
        } else if (code==CommercePacket::boxFailure) {
            const char receipt[]="\x4e\x04\0LOTTERY_FAIL_USEITEM";
            bytes.insert(bytes.end(),std::begin(receipt),std::end(receipt));
        }
        const auto size=bytes.size()-2;
        bytes[0]=static_cast<BYTE>(size);
        bytes[1]=static_cast<BYTE>(size>>8);
        return bytes;
    };
    auto feed=[](CommerceFlow &flow,const std::vector<BYTE> &frame,std::time_t now=std::time(nullptr)) {
        return flow.inspect(frame.data(),frame.size(),now);
    };
    CommerceFlow box(14);
    assert(box.observe("Commerce: profile\n"));
    assert(feed(box,profile(6,1,decoder,1))==LobbyFrame::Invalid);
    assert(feed(box,profile(0,2,decoder,2))==LobbyFrame::Ready);
    assert(!box.observe(boxView) && box.observe(boxMain));
    assert(box.inspect(draw,sizeof(draw))==LobbyFrame::Ready);
    assert(!box.observe(drawRequest) && !box.observe(boxView) && box.observe(boxMain));
    assert(box.inspect(open,sizeof(open))==LobbyFrame::Ready);
    assert(!box.observe(drawRequest) && box.observe(boxView));
    assert(box.inspect(doubleDraw,sizeof(doubleDraw))==LobbyFrame::Ready);
    assert(!box.observe(drawRequest) && box.observe(boxView));
    assert(box.inspect(cancel,sizeof(cancel))==LobbyFrame::Ready);
    assert(!box.observe(drawRequest) && box.observe(boxMain));
    assert(box.inspect(open,sizeof(open))==LobbyFrame::Ready && box.observe(boxView));
    assert(box.inspect(draw,sizeof(draw))==LobbyFrame::Ready);
    assert(!box.observe("Commerce: draw 165\n") && !box.observe("Commerce: draw 17768\n"));
    assert(box.observe(drawRequest) && !box.observe(drawRequest));
    assert(feed(box,profile(6,1,decoder,1))==LobbyFrame::Invalid); // slot must rotate
    assert(feed(box,profile(6,1,decoder+1,1,false))==LobbyFrame::Invalid); // mapped prize must be held
    assert(feed(box,profile(6,2,decoder+1,1))==LobbyFrame::Invalid); // both materials are consumed
    auto invalid=profile(6,1,decoder+1,1);
    invalid[invalid.size()-3]=0;
    assert(feed(box,invalid)==LobbyFrame::Invalid); // unknown effect grade
    invalid=profile(7,2,decoder,2);
    invalid.back()='!';
    assert(feed(box,invalid)==LobbyFrame::Invalid); // failure string must be terminated
    assert(feed(box,profile(7,1,decoder,1))==LobbyFrame::Invalid); // failure cannot spend
    auto failed=box;
    assert(feed(failed,profile(7,2,decoder,2))==LobbyFrame::Ready && failed.observe(boxResult));
    assert(failed.inspect(closeStock,sizeof(closeStock))==LobbyFrame::Ready && failed.observe("Commerce: closed\n"));
    assert(feed(box,profile(6,1,decoder+1,1))==LobbyFrame::Ready);
    assert(!box.observe(boxMain) && box.observe(boxResult));
    assert(box.inspect(draw,sizeof(draw))==LobbyFrame::Ready && !box.observe(drawRequest) && box.observe(boxResult));
    assert(box.inspect(closeResult,sizeof(closeResult))==LobbyFrame::Ready && box.observe(boxView));
    assert(box.inspect(draw,sizeof(draw))==LobbyFrame::Ready && !box.observe(drawRequest));
    assert(box.observe("Commerce: draw 17768\n") && feed(box,profile(6,0,0,0))==LobbyFrame::Ready && box.observe(boxResult));
    assert(box.inspect(closeResult,sizeof(closeResult))==LobbyFrame::Ready && box.observe(boxView));
    assert(box.inspect(draw,sizeof(draw))==LobbyFrame::Ready && !box.observe("Commerce: draw 17768\n") && box.observe(boxView));
    assert(box.inspect(closeStock,sizeof(closeStock))==LobbyFrame::Ready && box.observe("Commerce: closed\n") && box.done());
    std::puts("Commerce: native box gestures, receipt formats, cancellation, slot rotation and result gates passed.");

    constexpr unsigned equipSuccess=CommercePacket::equipSuccess, equipFailure=CommercePacket::equipFailure;
    constexpr size_t groupField=3+28+4, groupBSecondary=3+28+17;
    auto pistols=[&](unsigned code,BYTE secondary,unsigned expires=0x7fffffff) {
        auto bytes=profile(static_cast<BYTE>(code),2,decoder,2);
        bytes[groupField]=1;
        bytes[groupBSecondary]=secondary;
        BYTE usp[21]{3,0,1,6,0,1,0,1};
        std::memcpy(bytes.data()+3+28+31+143+3+2*21,usp,sizeof(usp));
        if (expires) {
            BYTE deagle[21]{4,0,1,4,0,1,0,1};
            std::memcpy(deagle+13,&expires,sizeof(expires));
            ++bytes[2+CommercePacket::fixed+1];
            bytes.insert(bytes.end(),std::begin(deagle),std::end(deagle));
            const auto size=bytes.size()-2;
            bytes[0]=static_cast<BYTE>(size);
            bytes[1]=static_cast<BYTE>(size>>8);
        }
        return bytes;
    };
    constexpr auto desertTarget="Commerce: equip-target 4 686 221 745 244\n";
    constexpr auto uspTarget="Commerce: equip-target 6 926 221 985 244\n";
    constexpr auto equipDeagle="Commerce: equip 4\n", equipUsp="Commerce: equip 6\n";
    const BYTE deagleClick[]={6,0,14,0,0xcb,2,232,0};
    const BYTE uspClick[]={6,0,14,0,0xbc,3,232,0};
    const BYTE doubleEquip[]={6,0,14,1,0xcb,2,232,0};
    const BYTE wrongClick[]={6,0,14,0,0xe9,2,232,0}; // x=745, clipped right edge
    CommerceFlow equipment(14);
    assert(equipment.observe("Commerce: profile\n"));
    assert(feed(equipment,pistols(equipSuccess,4))==LobbyFrame::Invalid);
    auto missing=equipment;
    assert(feed(missing,pistols(0,6,0))==LobbyFrame::Ready && !missing.observe(desertTarget));
    auto expired=equipment;
    assert(feed(expired,pistols(0,6,1))==LobbyFrame::Ready && expired.observe(desertTarget) && expired.observe(boxMain));
    assert(expired.inspect(deagleClick,sizeof(deagleClick))==LobbyFrame::Ready && !expired.observe(equipDeagle));
    assert(feed(equipment,pistols(0,6))==LobbyFrame::Ready);
    assert(!equipment.observe(uspTarget) && !equipment.observe("Commerce: equip-target 4 686 221 746 244\n"));
    assert(equipment.observe("Commerce: equip-target 4 686 221 ") && equipment.observe("745 244\n"));
    assert(!equipment.observe(desertTarget) && !equipment.observe(boxView) && equipment.observe(boxMain));
    for (const auto *gesture : {doubleEquip,wrongClick,uspClick}) {
        auto invalidClick=equipment;
        assert(invalidClick.inspect(gesture,sizeof(deagleClick))==LobbyFrame::Ready && !invalidClick.observe(equipDeagle));
    }
    assert(equipment.inspect(deagleClick,sizeof(deagleClick))==LobbyFrame::Ready && !equipment.observe(equipUsp));
    assert(equipment.observe(equipDeagle) && !equipment.observe(equipDeagle));
    assert(feed(equipment,pistols(6,4))==LobbyFrame::Invalid && feed(equipment,pistols(equipSuccess,6))==LobbyFrame::Invalid);
    auto wrongGroup=pistols(equipSuccess,4);
    wrongGroup[groupField]=2;
    assert(feed(equipment,wrongGroup)==LobbyFrame::Invalid);
    auto otherSlot=pistols(equipSuccess,4);
    otherSlot[groupBSecondary-2]=15;
    assert(feed(equipment,otherSlot)==LobbyFrame::Invalid);
    auto changedCoins=pistols(equipSuccess,4);
    ++changedCoins[3+18];
    assert(feed(equipment,changedCoins)==LobbyFrame::Invalid);
    assert(feed(equipment,pistols(equipSuccess,4,0))==LobbyFrame::Invalid);
    auto equipDenied=equipment;
    assert(feed(equipDenied,pistols(equipFailure,4))==LobbyFrame::Invalid);
    assert(feed(equipDenied,pistols(equipFailure,6))==LobbyFrame::Ready && equipDenied.observe(desertTarget));
    assert(equipDenied.observe(boxMain) && equipDenied.inspect(closeStock,sizeof(closeStock))==LobbyFrame::Ready);
    assert(equipDenied.observe("Commerce: closed\n") && equipDenied.done());
    assert(feed(equipment,pistols(equipSuccess,4))==LobbyFrame::Ready);
    assert(equipment.observe(uspTarget) && equipment.observe(boxMain));
    assert(equipment.inspect(uspClick,sizeof(uspClick))==LobbyFrame::Ready && equipment.observe(equipUsp));
    assert(feed(equipment,pistols(equipSuccess,6))==LobbyFrame::Ready && equipment.observe(desertTarget));
    assert(equipment.observe(boxMain) && equipment.inspect(closeStock,sizeof(closeStock))==LobbyFrame::Ready);
    assert(equipment.observe("Commerce: closed\n") && equipment.done());
    std::puts("Commerce: native equipment gesture, rental eligibility and active-slot receipt checks passed.");

    constexpr unsigned rentalEnd=100;
    auto initial=pistols(0,6,rentalEnd);
    auto saved=pistols(equipSuccess,4,rentalEnd);
    initial[groupBSecondary-8]=saved[groupBSecondary-8]=4; // The same rental was also in group A.
    CommerceFlow delayed(14);
    assert(delayed.observe("Commerce: profile\n") && feed(delayed,initial,rentalEnd-1)==LobbyFrame::Ready);
    assert(delayed.observe(desertTarget) && delayed.observe(boxMain));
    auto lateClick=delayed;
    assert(lateClick.inspect(deagleClick,sizeof(deagleClick),rentalEnd)==LobbyFrame::Ready && !lateClick.observe(equipDeagle));
    assert(delayed.inspect(deagleClick,sizeof(deagleClick),rentalEnd-1)==LobbyFrame::Ready && delayed.observe(equipDeagle));
    auto changedRental=saved;
    --changedRental[changedRental.size()-8];
    assert(feed(delayed,changedRental,rentalEnd)==LobbyFrame::Invalid);
    auto differentRental=saved;
    ++differentRental[differentRental.size()-16];
    assert(feed(delayed,differentRental,rentalEnd)==LobbyFrame::Invalid);
    auto shiftedExpiry=saved;
    ++shiftedExpiry[shiftedExpiry.size()-8];
    assert(feed(delayed,shiftedExpiry,rentalEnd+1)==LobbyFrame::Invalid);
    assert(feed(delayed,pistols(equipSuccess,4,0),rentalEnd)==LobbyFrame::Invalid);

    auto refreshed=delayed;
    auto freshProfile=pistols(equipFailure,6,0);
    freshProfile[groupBSecondary-8]=6;
    assert(feed(refreshed,freshProfile,rentalEnd-1)==LobbyFrame::Invalid);
    assert(feed(refreshed,freshProfile,rentalEnd)==LobbyFrame::Ready && !refreshed.observe(desertTarget));
    assert(feed(delayed,saved,rentalEnd)==LobbyFrame::Ready && feed(delayed,saved,rentalEnd)==LobbyFrame::Invalid);
    assert(!delayed.observe(uspTarget) && !delayed.observe(desertTarget) && delayed.observe(boxMain));
    assert(delayed.inspect(closeStock,sizeof(closeStock),rentalEnd)==LobbyFrame::Ready);
    assert(delayed.observe("Commerce: closed\n") && delayed.done());

    std::vector<BYTE> local(saved.begin()+2,saved.end());
    CommercePacket reply;
    const auto owner=CommercePacket::number(local.data()+2);
    assert(reply.decode(local.data(),local.size(),owner,14));
    assert(!reply.dropExpiredDeagle(local,rentalEnd-1) && reply.dropExpiredDeagle(local,rentalEnd));
    assert(reply.decode(local.data(),local.size(),owner,14) && reply.result==equipSuccess && !reply.bagItem(4));
    assert(reply.word(reply.loadout+9)==6 && reply.word(reply.loadout+reply.secondaryOffset())==6);
    CommercePacket::Materials boxMaterials;
    assert(reply.materials(boxMaterials) && boxMaterials.boxes==2 && boxMaterials.chips==2 && boxMaterials.slot==decoder);

    CommerceFlow returnedUsp(14);
    assert(returnedUsp.observe("Commerce: profile\n") && feed(returnedUsp,pistols(0,4,rentalEnd),rentalEnd-1)==LobbyFrame::Ready);
    assert(returnedUsp.observe(uspTarget) && returnedUsp.observe(boxMain));
    assert(returnedUsp.inspect(uspClick,sizeof(uspClick),rentalEnd-1)==LobbyFrame::Ready && returnedUsp.observe(equipUsp));
    assert(feed(returnedUsp,pistols(equipSuccess,6,rentalEnd),rentalEnd)==LobbyFrame::Ready);
    assert(!returnedUsp.observe(desertTarget) && returnedUsp.observe(boxMain));
    assert(returnedUsp.inspect(closeStock,sizeof(closeStock),rentalEnd)==LobbyFrame::Ready);
    assert(returnedUsp.observe("Commerce: closed\n") && returnedUsp.done());
    std::puts("Commerce: saved rental receipt across expiration, USP fallback and replay rejection passed.");
}

static void checkPlayerSweep() {
    using Game2012::BodySweep;
    struct Bounds {
        float origin[3]{}, mins[3]{-16,-16,-36}, maxs[3]{16,16,36};
    };
    struct Trace {
        float fraction=1, normal[3]{}, end[3]{128,0,0}, distance=0;
        int entity=-1, startSolid=0, allSolid=0, inOpen=1;
    };
    const float start[]{0.f,0.f,0.f}, end[]{128.f,0.f,0.f};
    Bounds players[3]{};
    auto sweep=[&](int skip=-1,Trace trace={}) {
        Game2012::sweepPlayerBounds(start,end,0,skip,3,[&](int index) -> const Bounds & {
            assert(index>=1 && index<=2 && index!=skip);
            return players[index];
        },trace);
        return trace;
    };
    // Disjoint targets on opposite sides of the moving hull. Their leading
    // faces are closer than the 1/32 unit clearance used for the stop point.
    players[1].origin[0]=64.f+1.f/64;
    players[1].origin[1]=20;
    players[2].origin[0]=64;
    players[2].origin[1]=-20;
    const auto first=sweep();
    std::swap(players[1],players[2]);
    const auto second=sweep();
    assert(first.entity==2 && second.entity==1 && first.end[0]==second.end[0]);
    assert(first.end[0]==32.f-1.f/32 && first.normal[0]==-1 && first.distance==-first.end[0]);
    assert(!first.startSolid && !first.allSolid && first.inOpen);
    const auto skipped=sweep(1);
    assert(skipped.entity==2 && skipped.end[0]==32.f-1.f/64);
    players[2].origin[0]=96;
    assert(sweep(1).end[0]==64.f-1.f/32 && sweep(2).entity==1);

    // Preserve the BSP result for objects behind or exactly on the wall.
    Trace wall;
    wall.entity=0;
    wall.normal[0]=-1;
    for (const float x:{0.f,24.f,32.f}) {
        wall.end[0]=x;
        wall.distance=-x;
        wall.fraction=x/128;
        const auto blocked=sweep(-1,wall);
        assert(blocked.entity==0 && blocked.end[0]==x && blocked.distance==-x && blocked.fraction==wall.fraction);
    }
    wall.fraction=.5f;
    assert(sweep(-1,wall).entity==1);

    const Bounds standing{};
    Bounds ducked{};
    ducked.mins[2]=-18;
    ducked.maxs[2]=18;
    const float above[]{0,0,128};
    const float heights[]{36,18,0,32};
    for (const auto &target:{standing,ducked}) {
        for (int hull=0;hull<4;++hull) {
            BodySweep down;
            assert(down.test(above,start,target,hull));
            const float top=target.maxs[2]+heights[hull];
            assert(128*(1-down.entry)==top && 128*(1-down.fraction)==top+1.f/32);
            assert(down.normal[2]==1 && !down.normal[0] && !down.normal[1]);
        }
    }
    const float edge[]{32,0,0}, tangent[]{32,90,0}, left[]{-64,0,0}, rightAngle[]{0,64,0};
    BodySweep slide;
    assert(!slide.test(edge,tangent,standing,0) && !slide.test(left,rightAngle,standing,0));
    assert(!slide.test(edge,edge,standing,0) && !slide.test(edge,end,standing,0));
    assert(!slide.test(end,edge,standing,0)); // touches only the endpoint
    assert(slide.test(edge,start,standing,0) && !slide.inside && !slide.fraction && slide.normal[0]==1);
    for (const auto *to:{start,edge,end}) {
        BodySweep overlap;
        assert(overlap.test(start,to,standing,0) && overlap.inside && overlap.all==(to==start));
        assert(overlap.fraction==0 && !overlap.normal[0] && !overlap.normal[1] && !overlap.normal[2]);
    }
    // Enter one slab, then find a nearer face on a different axis.
    const float diagonal[]{128,128,0};
    Bounds next{{96,64,0}};
    BodySweep nearest;
    assert(nearest.test(start,diagonal,next,0) && nearest.normal[0]==-1);
    next.origin[0]=48;
    assert(nearest.test(start,diagonal,next,0) && nearest.normal[1]==-1 && !nearest.normal[0]);
    assert(!nearest.test(start,diagonal,next,0) && nearest.entry==.25f); // tie
    assert(nearest.test(start,diagonal,standing,0) && nearest.inside && !nearest.normal[1]);

    // Coarse checks only reject distant point traces before the rig test.
    const float wide[]{0,90,0}, wideEnd[]{128,90,0};
    assert(!BodySweep{}.test(wide,wideEnd,standing,2));
    assert(BodySweep{}.test(wide,wideEnd,standing,2,true));
    assert(!BodySweep{0}.test(start,start,standing,0));
    const auto rejects=[](auto run) {
        try { run(); } catch (const char *) { return true; }
        return false;
    };
    const auto infinity=std::numeric_limits<float>::infinity();
    const auto nan=std::numeric_limits<float>::quiet_NaN();
    for (const float limit:{-1.f,1.01f,infinity,nan})
        assert(rejects([&]{ (void)BodySweep{limit}; }));
    for (const int hull:{-1,4})
        assert(rejects([&]{ BodySweep{}.test(start,end,standing,hull); }));
    assert(rejects([&]{ BodySweep{}.test(nullptr,end,standing,0); }));
    assert(rejects([&]{ BodySweep{}.test(start,nullptr,standing,0); }));
    const float broken[]{0,0,nan};
    assert(rejects([&]{ BodySweep{}.test(start,broken,standing,0); }));
    Bounds bad{};
    bad.origin[2]=infinity;
    assert(rejects([&]{ BodySweep{}.test(start,end,bad,0); }));
    bad=standing;
    bad.mins[2]=40;
    assert(rejects([&]{ BodySweep{}.test(start,end,bad,0); }));
    bad.maxs[2]=nan;
    assert(rejects([&]{ BodySweep{}.test(start,end,bad,0); }));
    std::puts("Player sweeps: nearest, skip, wall, all hulls, tangent, overlap and validation passed.");
}

static void checkViewHeaders() {
    using Scene2012::FrameHeader;
    using Scene2012::ViewMode;
    constexpr ViewMode roundView{false,false}, roundCheck{true,false}, match{false,true}, matchCheck{true,true};
    static_assert(roundView.playSeconds()==140 && roundView.supervisorSeconds()==155);
    static_assert(match.playSeconds()==1830 && match.supervisorSeconds()==1845);
    static_assert(roundCheck.supervisorSeconds()==35 && matchCheck.supervisorSeconds()==90);
    FrameHeader frame{0x57454956,1,FrameHeader::human};
    assert(frame.round==1 && match.accepts(frame,0,0) && roundView.accepts(frame,0,0));
    frame.state=FrameHeader::finished;
    assert(!match.accepts(frame,0,0) && roundView.accepts(frame,0,0));
    frame.state=FrameHeader::human;
    frame.round=2;
    assert(!match.accepts(frame,0,0));
    frame.serial=2;
    assert(!roundView.accepts(frame,1,1) && match.accepts(frame,1,1) && match.accepts(frame,1,2));
    assert(!match.accepts(frame,1,3) && !match.accepts(frame,0,0));
    frame.round=3;
    assert(!match.accepts(frame,1,1));
    frame.round=13;
    frame.serial=2000;
    assert(match.accepts(frame,1999,12));
    frame.state=FrameHeader::finished;
    assert(match.accepts(frame,1999,13));
    for (const auto invalid:{0u,14u,0xffffffffu}) {
        frame.round=invalid;
        assert(!match.accepts(frame,1999,13));
    }
    frame.round=13;
    frame.state=static_cast<FrameHeader::State>(5);
    assert(!match.accepts(frame,1999,13));
    frame.state=FrameHeader::human;
    frame.type=0;
    assert(!match.accepts(frame,1999,13));
    for (const auto &mode:{roundView,roundCheck,match,matchCheck}) {
        const unsigned last=mode.checked ? 200u : mode.playSeconds()*64u;
        FrameHeader finalFrame{0x57454956,last,FrameHeader::human,1};
        assert(mode.accepts(finalFrame,last-1,1));
        ++finalFrame.serial;
        assert(!mode.accepts(finalFrame,last,1));
        finalFrame.serial=23;
        finalFrame.state=FrameHeader::infected;
        assert(mode.accepts(finalFrame,22,1)==!mode.checked);
        finalFrame.state=FrameHeader::human;
        finalFrame.round=2;
        assert(mode.accepts(finalFrame,22,1)==(mode.match && !mode.checked));
    }
    std::puts("View headers: serial, state, match rounds, capture limits and supervisor timeouts passed.");
}

static void checkDuoWindows() {
    using namespace Scene2012;
    for (unsigned seat:{1u,2u}) for (bool checked:{false,true}) {
        const ViewMode mode{checked,true,seat};
        const ViewMode together{true,true,seat,true};
        assert(mode.split() && mode.hidden()==checked && mode.usePad()==(!checked && seat==2));
        assert(mode.checkedRound()==(seat==1?2u:13u) && together.checkedRound()==13u);
        assert(mode.playSeconds()==1830 && mode.supervisorSeconds()==(checked?130u:1845u));
        FrameHeader frame{0x57454956,1,FrameHeader::human,1};
        assert(mode.accepts(frame,0,0));
        frame.round=2;
        assert(!mode.accepts(frame,0,0));
        frame.serial=201;
        for (auto state:{FrameHeader::human,FrameHeader::infected,FrameHeader::humansWin,FrameHeader::zombiesWin}) {
            frame.state=state;
            assert(mode.accepts(frame,200,1) && mode.accepts(frame,200,2));
            assert(!mode.accepts(frame,200,3) && !mode.accepts(frame,201,2));
        }
        frame.round=4;
        assert(!mode.accepts(frame,200,2));
        frame.state=FrameHeader::finished;
        frame.round=12;
        assert(!mode.accepts(frame,200,12));
        frame.round=13;
        const unsigned last=checked ? 6000u : DuoMode::maxSerial;
        frame.serial=last;
        assert(mode.accepts(frame,last-1,12) && mode.accepts(frame,last-1,13));
        ++frame.serial;
        assert(!mode.accepts(frame,last,13));
    }
    // Independent key queues, including taps between frames and held movement.
    ViewKeys first,second;
    first.key('W',true);
    first.key(VK_LBUTTON,true);
    first.key(VK_LBUTTON,false);
    first.motion(-40,20);
    second.key('D',true);
    second.key('R',true);
    second.key('R',false);
    second.motion(32,-30);
    FrameReply guest{1,second.sample(),0},owner{1,first.sample(),0};
    assert(owner.valid(1) && owner.input.buttons==(InputFrame::forward|InputFrame::attack));
    assert(guest.valid(1) && guest.input.buttons==(InputFrame::right|InputFrame::reload));
    assert(owner.input.dx==-40 && owner.input.dy==20 && guest.input.dx==32 && guest.input.dy==-30);
    float look[3]{88,170,7};
    owner.input.look(look,1.f);
    assert(look[0]==89 && look[1]==-150 && look[2]==7);
    owner={2,first.sample(),1};
    guest={2,second.sample(),0};
    assert(owner.valid(2) && owner.input.buttons==InputFrame::forward && !owner.input.dx && !owner.input.dy);
    assert(guest.valid(2) && guest.input.buttons==InputFrame::right && !guest.input.dx && !guest.input.dy);
    second.key('D',false);
    second.motion(40000,-40000);
    guest={3,second.sample(),0};
    assert(guest.valid(3) && !guest.input.buttons && guest.input.dx==32767 && guest.input.dy==-32767);
    assert(!guest.valid(2));
    guest.close=2; // Final acknowledgement belongs to the client-to-world command only.
    assert(!guest.valid(3));
    guest.close=0;
    guest.input.buttons=0x100;
    assert(!guest.valid(3));
    std::puts("Duo windows: check and live frame limits, distinct input, angles and departure passed.");
}

static void checkDuoPad() {
    using namespace PadFixture;
    using Scene2012::InputFrame;
    Scene2012::DuoPad controller;
    InputFrame out{InputFrame::jump,7,-11};
    const auto keyboard=[&] { return out.buttons==InputFrame::jump && out.dx==7 && out.dy==-11; };
    const auto idle=[&] { return !out.buttons && !out.dx && !out.dy; };
    assert(!polls && !controller.sample(out) && keyboard() && polls==XUSER_MAX_COUNT);
    index=2;
    now=499;
    assert(!controller.sample(out) && keyboard() && polls==XUSER_MAX_COUNT);
    now=500;
    pad.sThumbLX=XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    pad.sThumbRY=-XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    pad.bRightTrigger=255;
    assert(controller.sample(out) && idle());
    pad.bRightTrigger=XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    now+=10;
    assert(controller.sample(out) && idle());
    pad.sThumbLX=-32768;
    pad.sThumbLY=32767;
    pad.sThumbRY=0;
    pad.sThumbRX=32767;
    pad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_B|XINPUT_GAMEPAD_START;
    ++pad.bRightTrigger;
    now+=20;
    assert(controller.sample(out) && out.dx==60 && out.dy==0);
    assert(out.buttons==(InputFrame::left|InputFrame::forward|InputFrame::jump|
                         InputFrame::reload|InputFrame::duck|InputFrame::attack));
    foreground=L"Reunion2012ViewOther";
    now+=1500;
    assert(controller.sample(out) && idle() && !controller.exitRequested());
    foreground=L"Reunion2012View";
    now+=10;
    assert(controller.sample(out) && !(out.buttons&InputFrame::attack) && !out.dx);
    now+=1499;
    assert(controller.sample(out) && !controller.exitRequested() && out.dx==300);
    ++now;
    assert(controller.sample(out) && controller.exitRequested());
    index=XUSER_MAX_COUNT;
    out={InputFrame::jump,7,-11};
    assert(!controller.sample(out) && keyboard() && !controller.exitRequested());
    std::puts("Duo pad: synthetic connection, dead zones, focus, trigger, Start and fallback passed.");
}

static void checkLocalSeat() {
    SoloSeat seat;
    const std::string room="-game-room-24-115-12-1-9-7-13-0-30-2";
    const std::string prefix="game-seat-check-";
    const std::string valid=prefix+"2"+room;
    assert(parseSoloSeat(valid.c_str(),seat) && seat.id==2 && seat.check && seat.column==2 && seat.secondary==6);
    assert(parseSoloSeat((prefix+"owner-1"+room).c_str(),seat) && seat.id==1 && seat.check && seat.column==1 && seat.secondary==6);
    assert(parseSoloSeat(L"game-seat-live-owner-2147483647-game-room-24-115-12-1-9-7-13-0-30-2",seat));
    assert(seat.id==2147483647 && !seat.check && seat.column==1 && seat.secondary==6);
    for (int bots=1;bots<=11;++bots) {
        for (int column : {2,1}) {
            const auto settings=std::string(column==1?"owner-":"")+"2-game-room-24-115-12-1-"+
                std::to_string(bots)+"-7-13-0-30-2";
            assert(parseSoloSeat((prefix+settings).c_str(),seat) && seat.check && seat.id==2 && seat.column==column);
            assert(seat.room.bots==bots && seat.room.humans==1 && seat.room.capacity==12 && seat.room.difficulty==7);
            const auto live=L"game-seat-live-"+std::wstring(settings.begin(),settings.end());
            assert(parseSoloSeat(live.c_str(),seat) && !seat.check && seat.id==2 && seat.column==column && seat.room.bots==bots);
        }
        const auto kit="owner-4kit-2147483647-game-room-24-115-12-1-"+std::to_string(bots)+"-7-13-0-30-2";
        for (const std::string mode : {"game-seat-check-","game-seat-live-"}) {
            const auto argument=mode+kit;
            const auto wide=std::wstring(argument.begin(),argument.end());
            auto verify=[&](const auto *text) {
                assert(parseSoloSeat(text,seat) && seat.secondary==4 && seat.column==1 && seat.id==2147483647 &&
                       seat.room.bots==bots && seat.check==(mode==prefix));
            };
            verify(argument.c_str());
            verify(wide.c_str());
        }
    }
    assert(parseSoloSeat(L"game-seat-live-2147483647-game-room-24-115-12-1-9-7-13-0-30-2",seat));
    assert(seat.id==2147483647 && !seat.check && seat.room.bots==9);
    for (const auto *bad:{"","0","02","2147483648","99999999999","+2","1 2","-1","2\n","2/"}) {
        assert(!parseSoloSeat((prefix+bad+room).c_str(),seat));
        assert(!parseSoloSeat((prefix+"owner-"+bad+room).c_str(),seat));
        assert(!parseSoloSeat((prefix+"owner-4kit-"+bad+room).c_str(),seat));
    }
    for (const auto *bad:{"game-seat-2","game-seat-check-1.0","game-seat-run-2","game-seat-live-check-2",
                          "game-seat-owner-check-1","game-seat-live-owner-owner-1","game-seat-check-Owner-1",
                          "game-seat-live-owner1","game-seat-live-owner-1-2","game-seat-check-1-owner",
                          "game-seat-check-4kit-1","game-seat-live-4kit-owner-1","game-seat-live-owner-04kit-1",
                          "game-seat-check-owner-6kit-1","game-seat-check-owner-26kit-1","game-seat-check-owner-1-4kit"})
        assert(!parseSoloSeat((bad+room).c_str(),seat));
    for (const auto *bad:{"24-115-12-1-9-7","24-115-12-2-9-7-13-0-30-2","24-115-12-1-9-7-13-0-30-3",
                          "24-115-11-1-9-7-13-0-30-2","24-115-12-1-9-7-13-0-30-2 ",
                          "24-115-12-1-1-6-13-0-30-2","24-115-12-2-10-7-13-0-30-2",
                          "24-115-13-1-12-7-13-0-30-2","24-115-12-1-11-7-12-0-30-2"})
        for (const auto *identity : {"2","owner-4kit-2"})
            assert(!parseSoloSeat((prefix+identity+"-game-room-"+bad).c_str(),seat));
    for (const char *bad:{"0","-1","12","13","99","001","01","+1","1.5","1 ",""})
        for (const auto *identity : {"2","owner-4kit-2"})
            assert(!parseSoloSeat((prefix+identity+"-game-room-24-115-12-1-"+bad+"-7-13-0-30-2").c_str(),seat));
    assert(seat.id==2147483647 && !seat.check && seat.room.bots==9 && seat.column==2 && seat.secondary==6);
    Scene2012::FrameReply input{17,{1,0,0},0};
    assert(input.valid(17) && !input.valid(16) && !input.valid(18));
    input.input.buttons=0x100;
    assert(!input.valid(17));
    input.input.buttons=0;
    input.close=2;
    assert(!input.valid(17));
}

static void checkMenuDirectory() {
    MenuDirectory menu;
    const std::string local = "game-ui-0501010100b1beb5d8000102c9fabbaf009001";
    assert(parseMenuDirectory(local.c_str(), menu));
    assert(menu.id == 1 && menu.status == 1 && menu.category == 0 && menu.name == L"本地");
    assert(menu.channels.size() == 1 && menu.channels[0].id == 2 &&
           menu.channels[0].name == L"生化" && menu.channels[0].status == 400);
    assert(!menu.live && parseMenuDirectory(L"game-lobby-0501010100b1beb5d8000102c9fabbaf009001", menu));
    assert(menu.live && !menu.manual && !menu.solo && !menu.returnRoom && menu.channels[0].status == 400);
    assert(parseMenuDirectory("game-return-0501010100b1beb5d8000102c9fabbaf009001", menu));
    assert(menu.live && menu.manual && !menu.solo && menu.returnRoom && menu.channels[0].status == 400);
    for (const char *bad : {"game-return-", "game-return-0501010100b1beb5d8000102c9fabbaf00900100",
                            "game-return-0501010100B1beb5d8000102c9fabbaf009001",
                            "game-return-game-solo-0501010100b1beb5d8000102c9fabbaf009001",
                            "game-solo-game-return-0501010100b1beb5d8000102c9fabbaf009001"})
        assert(!parseMenuDirectory(bad, menu));
    assert(parseMenuDirectory("game-solo-0501010100b1beb5d8000102c9fabbaf009001", menu));
    assert(menu.live && menu.manual && menu.solo && !menu.returnRoom && menu.channels[0].status == 400);
    assert(!parseMenuDirectory("game-solo-0501010100b1beb5d8000102c9fabbaf009001 +exit", menu));
    assert(!parseMenuDirectory("game-solo-0501010100B1beb5d8000102c9fabbaf009001", menu));
    assert(!parseMenuDirectory("game-solo-game-manual-0501010100b1beb5d8000102c9fabbaf009001", menu));
    assert(parseMenuDirectory("game-manual-0501010100b1beb5d8000102c9fabbaf009001", menu));
    assert(menu.live && menu.manual && !menu.solo && menu.channels[0].status == 400);
    assert(!parseMenuDirectory("game-manual-0501010100b1beb5d8000102c9fabbaf009001 +exit", menu));
    const wchar_t *server = L"game-ui-0501010100bbb3bec9b7fe0002"
                            L"01d7d4d3c9c6b5b5c0203100000002d7d4d3c9c6b5b5c02032000000";
    assert(parseMenuDirectory(server, menu) && menu.name == L"怀旧服" && menu.channels.size() == 2);
    assert(!menu.live && !menu.manual && !menu.solo);
    assert(menu.channels[0].name == L"自由频道 1" && menu.channels[1].name == L"自由频道 2");
    assert(menu.channels[0].id == 1 && menu.channels[1].id == 2 && !menu.channels[1].status);
    assert(!parseMenuDirectory(static_cast<const char *>(nullptr), menu));
    for (size_t n = 0; n < local.size(); ++n)
        assert(!parseMenuDirectory(local.substr(0, n).c_str(), menu));
    for (auto suffix : {"00", " +command", "0a", " "})
        assert(!parseMenuDirectory((local + suffix).c_str(), menu));
    for (auto hex : {
        "06010101004100010142000000", "05020101004100010142000000", // message, server count
        "05010001004100010142000000", "05010100004100010142000000", // ID, readiness
        "05010101014100010142000000", "050101010000010142000000",   // category, missing name
        "0501010100410000", "05010101004100010042000000",           // channel count, ID
        "050101010041000201420000000143000000",                     // repeated ID
        "050101010041000101000000", "05010101004100010181000000",   // blank, orphan lead byte
        "05010101007f00010142000000", "0501010100410001010a000000", // control characters
        "0501010100B100010142000000", "0501010100410001014200FFFF", // noncanonical hex
        "0501010100410001014200zzzz"
    }) assert(!parseMenuDirectory(("game-ui-" + std::string(hex)).c_str(), menu));
    assert(!parseMenuDirectory(L"game-ui-0501010100410001014200ｆｆ00", menu));
    assert(menu.name == L"怀旧服" && menu.channels.size() == 2 && menu.channels[1].id == 2);

    const std::string name(62, '4'); // 31 one-byte characters
    const std::string prefix = "game-ui-0501ff0100";
    assert(!parseMenuDirectory((prefix + name + "4300010142000000").c_str(), menu));
    assert(!parseMenuDirectory((prefix + "41000101" + name + "42000000").c_str(), menu));
    auto largest = prefix + name + "00ff";
    for (unsigned id = 1; id <= 255; ++id) {
        char hex[3]{};
        sprintf_s(hex, "%02x", id);
        largest += hex + name + "00ffff";
    }
    assert(parseMenuDirectory(largest.c_str(), menu) && menu.id == 255 && menu.name.size() == 31);
    assert(menu.channels.size() == 255 && menu.channels.back().id == 255 &&
           menu.channels.back().name.size() == 31 && menu.channels.back().status == 65535);
    assert(!parseMenuDirectory((largest + "00").c_str(), menu));
    std::puts("Menu directory CP936 names, IDs, statuses and packet boundaries passed.");
}

static void checkLobbyReplies() {
    LobbyReplyData result;
    const BYTE empty[]{0x99,0,0,0,0x97,0,0,0};
    const std::vector<BYTE> room{0x99,0,0,0,0x97,0,1,0,0x34,0x12,0xf1,0x80,0,0,
                                 0xbe,0xde,0xca,0xf7,0,24,115,1,12,0};
    assert(parseLobbyReply(room.data(), room.size(), result));
    assert(result.id == 0x1234 && result.mode == 24 && result.map == 115 && result.name == L"巨树");
    assert(result.players == 1 && result.capacity == 12 && result.difficulty == 0);
    assert(!parseLobbyReply(nullptr, 8, result));
    for (size_t i = 0; i < room.size(); ++i) assert(!parseLobbyReply(room.data(), i, result));
    auto reject = [&](std::vector<BYTE> bad) {
        assert(!parseLobbyReply(bad.data(), bad.size(), result));
        assert(result.id == 0x1234 && result.name == L"巨树");
    };
    for (unsigned i : {0u,1u,2u,3u,4u,5u,6u,7u,10u,11u,12u,13u,18u,19u,20u}) {
        auto bad = room;
        bad[i] ^= 2;
        reject(bad);
    }
    auto bad = room;
    bad[8] = bad[9] = 0;
    reject(bad);
    for (int count : {0,13}) { bad = room; bad[21] = static_cast<BYTE>(count); reject(bad); }
    for (int capacity : {1,17}) { bad = room; bad[22] = static_cast<BYTE>(capacity); reject(bad); }
    bad = room; bad[23] = 8; reject(bad);
    bad = room; bad.push_back(0); reject(bad);
    bad = room; bad[6] = 0; reject(bad);
    auto single = room;
    single.erase(single.begin()+14, single.begin()+18);
    reject(single); // missing name
    for (int c : {10,127,129}) {
        bad = single;
        bad.insert(bad.begin()+14, static_cast<BYTE>(c));
        reject(bad);
    }
    single.insert(single.begin()+14, 'A');
    single[8] = single[9] = 255;
    single[18] = single[19] = 2;
    single[20] = 7;
    assert(parseLobbyReply(single.data(), single.size(), result));
    assert(result.id == 65535 && result.name == L"A" && result.players == 2 && result.difficulty == 7);
    single.insert(single.begin()+14, 30, 'B');
    assert(single.size() == maxLobbyReplyBytes && parseLobbyReply(single.data(), single.size(), result));
    single.insert(single.begin()+14, 'B');
    assert(!parseLobbyReply(single.data(), single.size(), result));
    assert(parseLobbyReply(empty, sizeof(empty), result) && !result.id && result.name.empty());
    std::vector<BYTE> frame{static_cast<BYTE>(room.size()),0};
    frame.insert(frame.end(), room.begin(), room.end());
    for (size_t n = 0; n < frame.size(); ++n)
        assert(inspectLobbyFrame(frame.data(), n, result) == LobbyFrame::Incomplete);
    assert(inspectLobbyFrame(frame.data(), frame.size(), result) == LobbyFrame::Ready);
    assert(result.id == 0x1234);
    result = {};
    frame[1] = 1;
    assert(inspectLobbyFrame(frame.data(), 2, result) == LobbyFrame::Invalid);
    frame[1] = 0; frame[0] = 7;
    assert(inspectLobbyFrame(frame.data(), 2, result) == LobbyFrame::Invalid);
    frame[0] = 8;
    assert(inspectLobbyFrame(frame.data(), 10, result) == LobbyFrame::Invalid); // declared room missing
    assert(inspectLobbyFrame(frame.data(), frame.size(), result) == LobbyFrame::Invalid); // surplus data
    frame[8] = 0;
    assert(inspectLobbyFrame(frame.data(), 10, result) == LobbyFrame::Ready && !result.id);
    std::puts("Native 99/97 empty and single-room lists and invalid payloads passed.");
}

static void checkManualLobby(const BYTE *room, size_t roomSize, std::vector<BYTE> members, size_t guestState,
                             bool solo) {
    MenuDirectory menu;
    const auto mode = solo ? L"game-solo-0501010100b1beb5d8000102c9fabbaf009001" :
                             L"game-manual-0501010100b1beb5d8000102c9fabbaf009001";
    assert(parseMenuDirectory(mode,menu) && menu.live && menu.manual && menu.solo == solo);
    ManualLobbyFlow flow(menu);
    assert(!ManualLobbyFlow(menu).observe("GameUI: requesting owner room\n"));
    BYTE click[]{6,0,1,1,255,3,255,2};
    POINT p{};
    assert(parseManualClick(click+2,6,1,p) && p.x == 1023 && p.y == 767);
    assert(!parseManualClick(click+2,5,1,p) && !parseManualClick(click+2,7,1,p));
    assert(!parseManualClick(click+2,6,0,p) && !parseManualClick(click+2,6,6,p));
    auto reject = [&](const BYTE *frame, size_t size) {
        auto copy = flow;
        assert(copy.inspect(frame,size) == LobbyFrame::Invalid);
    };
    auto accept = [&](const BYTE *frame, size_t size) {
        for (size_t i=0; i<size; ++i) assert(flow.inspect(frame,i) == LobbyFrame::Incomplete);
        assert(flow.inspect(frame,size) == LobbyFrame::Ready);
        reject(frame,size); // A duplicate is invalid even when the first frame was legal.
    };
    reject(click,sizeof(click));
    assert(!ManualLobbyFlow(menu).observe("GameUI: manual page=2\n"));
    assert(flow.observe("Menu row 0 " + std::string(5464,'A') + "\r\nGameUI: man"));
    assert(flow.observe("ual page=1\r\n"));
    reject(room,roomSize);
    for (size_t offset : {0,1,2,3,5,7}) {
        ++click[offset];
        reject(click,sizeof(click));
        --click[offset];
    }
    BYTE extra[]{6,0,1,1,0,0,0,0,0};
    reject(extra,sizeof(extra));
    accept(click,sizeof(click));
    for (unsigned i=0; i<maxManualRetries; ++i) {
        assert(flow.observe("GameUI: manual page=1\n"));
        accept(click,sizeof(click));
    }
    auto exhausted = flow;
    assert(!exhausted.observe("GameUI: manual page=1\n"));
    assert(flow.observe("GameUI: selected server=1\nGameUI: manual page=2\n"));
    reject(click,sizeof(click));
    click[2] = 2;
    accept(click,sizeof(click));
    reject(room,roomSize);
    assert(flow.observe("GameUI: directory verified servers=1 channels=1\n"));
    BYTE empty[]{8,0,0x99,0,0,0,0x97,0,0,0};
    reject(empty,sizeof(empty));
    auto crowded = std::vector<BYTE>(room,room+roomSize);
    crowded[roomSize-3] = 2;
    reject(crowded.data(),crowded.size());
    accept(room,roomSize);
    reject(members.data(),members.size());
    assert(flow.observe("GameUI: manual page=3\n"));
    click[2] = 3;
    accept(click,sizeof(click));
    assert(flow.observe("GameUI: selected room=4660\n"));
    reject(members.data(),members.size()); // Visitor is already ready.
    members.at(guestState) = 0;
    accept(members.data(),members.size());
    BYTE ready[]{7,0,0x41,3,0x78,0x56,0x34,0x12,0};
    const BYTE last = solo ? 5 : 6;
    for (BYTE page = 4; page < last; ++page) {
        assert(!flow.inputComplete() && !flow.done());
        assert(flow.observe(page == 4 ? "GameUI: manual page=4\n" : "GameUI: manual page=5\n"));
        click[2] = page;
        constexpr BYTE close[]{6,0,4,2,0,0,0,0};
        reject(close,sizeof(close));
        constexpr BYTE key[]{6,0,4,3,13,0,0,0};
        reject(key,sizeof(key));
        assert(!ManualLobbyFlow(flow).observe("GameUI: owner bots=4\n"));
        click[3] = 1;
        reject(click,sizeof(click));
        click[3] = 0;
        accept(click,sizeof(click));
        assert(!ManualLobbyFlow(flow).observe(page == 4 ? "GameUI: request ready=0\n" : "GameUI: request ready=2\n"));
        assert(flow.observe(page == 4 ? "GameUI: request ready=2\n" : "GameUI: request ready=0\n"));
        reject(ready,sizeof(ready));
        ready[8] ^= 2;
        ++ready[4];
        reject(ready,sizeof(ready)); // Another visitor's reply cannot finish the page.
        --ready[4];
        assert(!flow.inputComplete());
        accept(ready,sizeof(ready));
        assert(flow.inputComplete() == (page + 1 == last) && !flow.done());
        assert(!ManualLobbyFlow(flow).observe(page == 4 ? "GameUI: manual page=5\n" : "GameUI: manual page=6\n"));
        assert(!ManualLobbyFlow(flow).observe(page == 4 ? "GameUI: confirmed ready=0\n" : "GameUI: confirmed ready=2\n"));
        assert(flow.observe(page == 4 ? "GameUI: confirmed ready=2\n" : "GameUI: confirmed ready=0\n"));
    }
    assert(flow.inputComplete() && !flow.done());
    assert(!ManualLobbyFlow(flow).observe(solo ? "GameUI: manual page=6\n" : "GameUI: manual page=5\n"));
    assert(flow.observe(solo ? "GameUI: manual page=5\n" : "GameUI: manual page=6\n"));
    assert(flow.inputComplete() && flow.done());
    click[2] = 5;
    reject(click,sizeof(click));
    ready[8] = 0;
    reject(ready,sizeof(ready));
    for (const char *extraLine : {"GameUI: request ready=0\n", "GameUI: confirmed ready=0\n",
                                 "GameUI: manual page=5\n", "GameUI: manual page=6\n"})
        assert(!ManualLobbyFlow(flow).observe(extraLine));
    assert(flow.observe("GameUI: native base panel initialized and released\nHost: clean exit\n"));
    std::puts(solo ? "Solo lobby ends at page 5 after confirmed ready, without cancellation." :
                     "Manual lobby pages, callbacks, guest, gestures, coordinates and retry bounds passed.");
}

static void checkLobbyMembers() {
    // Match encodeMembership with a two-person room and a CP936 display name.
    const BYTE first[]{24,0,0x99,0,0,0,0x97,0,1,0,0x34,0x12,0xf1,0x80,0,0,
                       0xbe,0xde,0xca,0xf7,0,24,115,1,12,0};
    LobbyReplyData room;
    assert(inspectLobbyFrame(first, sizeof(first), room) == LobbyFrame::Ready);
    assert(room.id == 0x1234 && room.players == 1);
    std::vector<BYTE> packet{0x78,0x56,0x34,0x12, 0x41,0,42,0,0,0,0x34,0x12,0,
                             0xc1,0x1f,0,0,4,0,0,0, 0xbe,0xde,0xca,0xf7,0, 24,115,12,
                             3,10,0,5,2, 0,1,1,0,2};
    auto append = [&](unsigned id, bool ready) {
        auto offset = packet.size();
        packet.resize(offset + 27);
        for (int i = 0; i < 4; ++i) packet[offset+i] = static_cast<BYTE>(id >> (8*i));
        packet[offset+4] = id == 42 ? 1 : 2;
        packet[offset+5] = ready ? 2 : 0;
        packet[offset+23] = 2;
        return offset;
    };
    auto owner = append(42, false);
    packet.insert(packet.end(), {'A',0});
    auto guest = append(0x12345678, true);
    packet.insert(packet.end(), {0xb2,0xe2,0xca,0xd4,0});
    LobbyMembers value;
    assert(parseLobbyMembers(packet.data(), packet.size(), room, value));
    assert(value.room == room.id && value.local == 0x12345678 && value.owner == 42);
    assert(value.winLimit == 3 && value.killLimit == 10 && value.timeLimit == 5 && value.roundTime == 2);
    assert(value.players[0].column == 1 && value.players[1].column == 2);
    BYTE ready[] = {0x41,3,0x78,0x56,0x34,0x12,2};
    assert(validReadyReply(ready,sizeof(ready),value.local,2));
    assert(!validReadyReply(ready,sizeof(ready),value.owner,2));
    assert(!validReadyReply(ready,sizeof(ready)-1,value.local,2));
    assert(!validReadyReply(ready,sizeof(ready),value.local,0));
    ready[6] = 1;
    assert(!validReadyReply(ready,sizeof(ready),value.local,1));
    ready[6] = 0;
    assert(validReadyReply(ready,sizeof(ready),value.local,0));
    assert(value.players[0].id == value.owner && !value.players[0].ready && value.players[0].name == L"A");
    assert(value.players[1].id == value.local && value.players[1].ready && value.players[1].name == L"测试");
    assert(!parseLobbyMembers(nullptr, packet.size(), room, value));
    for (size_t n = 0; n < packet.size(); ++n)
        assert(!parseLobbyMembers(packet.data(), n, room, value));
    auto reject = [&](const std::vector<BYTE> &bad) {
        assert(!parseLobbyMembers(bad.data(), bad.size(), room, value));
        assert(value.owner == 42 && value.players[1].name == L"测试");
    };
    const auto limits = owner - 10;
    for (size_t i = 0; i < owner; ++i) {
        if (i >= limits && i < limits+5) continue;
        auto bad = packet;
        bad[i] ^= 1;
        reject(bad); // all other settings must match the listing
    }
    auto changed = packet;
    const BYTE custom[]{9,0x2c,1,15,60};
    std::memcpy(changed.data()+limits,custom,sizeof(custom));
    LobbyMembers alternate;
    assert(parseLobbyMembers(changed.data(),changed.size(),room,alternate));
    assert(alternate.winLimit == 9 && alternate.killLimit == 300 && alternate.timeLimit == 15 &&
           alternate.roundTime == 60 && alternate.players[1].id == value.local);
    changed[limits+4] = 0; reject(changed);
    changed[limits+4] = 61; reject(changed);
    changed = packet;
    changed.erase(changed.begin()+limits,changed.begin()+limits+5);
    reject(changed); // declared fields missing
    changed[14] = 1; reject(changed); // live 41 00 needs room limits
    for (auto offset : {owner,guest}) {
        for (size_t i = 0; i < 27; ++i) {
            auto bad = packet;
            bad[offset+i] ^= 1; // state 1 or 3, addresses, name mask, flags or unknown IDs
            reject(bad);
        }
        auto bad = packet;
        bad[offset+27] = 0; reject(bad);
        bad[offset+27] = 10; reject(bad);
    }
    auto bad = packet;
    std::memcpy(bad.data()+guest,bad.data()+owner,4); reject(bad);
    bad = packet; std::memset(bad.data(),0,4); std::memset(bad.data()+guest,0,4); reject(bad);
    bad = packet; std::memset(bad.data()+6,0,4); std::memset(bad.data()+owner,0,4); reject(bad);
    bad = packet; bad.push_back(0); reject(bad);
    bad = packet; bad.insert(bad.begin()+owner+27,31,'A'); reject(bad);
    bad = packet; bad[owner+27] = 0x81; reject(bad);
    room.players = 2; reject(packet); room.players = 1;
    std::vector<BYTE> frame{static_cast<BYTE>(packet.size()),0};
    frame.insert(frame.end(), packet.begin(), packet.end());
    checkManualLobby(first,sizeof(first),frame,2+guest+5,false);
    checkManualLobby(first,sizeof(first),frame,2+guest+5,true);
    for (size_t n = 0; n < frame.size(); ++n)
        assert(inspectLobbyFrame(frame.data(), n, room) == LobbyFrame::Incomplete);
    assert(inspectLobbyFrame(frame.data(), frame.size(), room) == LobbyFrame::Ready);
    assert(inspectLobbyFrame(first, sizeof(first), room) == LobbyFrame::Invalid);
    LobbyReplyData noRoom;
    assert(inspectLobbyFrame(frame.data(), frame.size(), noRoom) == LobbyFrame::Invalid);
    frame.push_back(0);
    assert(inspectLobbyFrame(frame.data(), frame.size(), room) == LobbyFrame::Invalid);
    frame[0] = static_cast<BYTE>(maxLobbyMembersBytes+1);
    assert(inspectLobbyFrame(frame.data(), 2, room) == LobbyFrame::Invalid);
    std::puts("Native 41 00 two-player membership, room consistency and pipe boundaries passed.");
}

static void checkOwnerRoom() {
    // Local ID plus encodeMembership for the original visitor after ownership transfer.
    std::vector<BYTE> payload{
        0x78,0x56,0x34,0x12, 0x41,0,0x78,0x56,0x34,0x12,0x34,0x12,0,
        0xc1,0x1f,0,0,4,0,0,0, 0xbe,0xde,0xca,0xf7,0,
        24,115,12,13,0,0,30,2,7,1,1,0,1,
        0x78,0x56,0x34,0x12,2,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
        2,0,0,0, 0xb2,0xe2,0xca,0xd4,0
    };
    LobbyMembers room;
    room.players[1] = {1,L"old",true,1};
    assert(parseOwnerRoom(payload.data(),payload.size(),room));
    assert(room.local == 0x12345678 && room.owner == room.local && room.room == 0x1234);
    assert(room.winLimit == 13 && !room.killLimit && room.timeLimit == 30 && room.roundTime == 2);
    assert(room.players[0].id == room.owner && !room.players[0].ready &&
           room.players[0].column == 2 && room.players[0].name == L"测试");
    assert(!room.players[1].id && room.players[1].name.empty() && !room.players[1].ready && !room.players[1].column);
    assert(!parseOwnerRoom(nullptr,payload.size(),room));
    for (size_t n=0; n<payload.size(); ++n) assert(!parseOwnerRoom(payload.data(),n,room));
    auto reject = [&](const std::vector<BYTE> &bad) {
        assert(!parseOwnerRoom(bad.data(),bad.size(),room));
        assert(room.owner == 0x12345678 && room.players[0].name == L"测试");
    };
    for (size_t i=0; i<ownerRoomFixedBytes; ++i) {
        if (i==10 || i==11) continue; // Any nonzero room number is valid.
        auto bad = payload;
        bad[i] ^= 1;
        reject(bad);
    }
    auto creator = payload;
    creator[43] = 1;
    LobbyMembers first;
    assert(parseOwnerRoom(creator.data(),creator.size(),first));
    assert(first.owner==room.owner && first.players[0].id==first.owner &&
           first.players[0].column==1 && !first.players[0].ready && !first.players[1].id);
    for (unsigned column=0; column<256; ++column) {
        if (column==1 || column==2) continue;
        auto wrong = creator;
        wrong[43] = static_cast<BYTE>(column);
        reject(wrong);
    }
    auto bad = payload;
    bad[10] = bad[11] = 0;
    reject(bad);
    bad = payload;
    bad.push_back(0);
    reject(bad);
    for (unsigned id : {0u, 0x80000000u, 0xffffffffu, 1u, 0x7fffffffu}) {
        bad = payload;
        for (int offset : {0,6,39}) std::memcpy(bad.data()+offset,&id,sizeof(id));
        if (!id || id > 0x7fffffffu) reject(bad);
        else {
            LobbyMembers valid;
            assert(parseOwnerRoom(bad.data(),bad.size(),valid) && valid.players[0].id == id);
        }
    }
    bad = payload;
    bad.resize(ownerRoomFixedBytes+2);
    bad.back() = 0;
    for (BYTE invalid : {BYTE(0),BYTE(10),BYTE(0x81)}) {
        bad[ownerRoomFixedBytes] = invalid;
        reject(bad);
    }
    bad[ownerRoomFixedBytes] = 'A';
    LobbyMembers valid;
    assert(bad.size() == minOwnerRoomBytes && parseOwnerRoom(bad.data(),bad.size(),valid));
    bad.insert(bad.end()-1,30,'B');
    assert(bad.size() == maxOwnerRoomBytes && parseOwnerRoom(bad.data(),bad.size(),valid));
    bad.insert(bad.end()-1,'C');
    reject(bad);

    MenuDirectory menu;
    assert(parseMenuDirectory(L"game-return-0501010100b1beb5d8000102c9fabbaf009001",menu));
    ManualLobbyFlow flow(menu);
    constexpr auto request = "GameUI: requesting owner room\n";
    constexpr auto page = "GameUI: manual page=4\n";
    constexpr auto start = "GameUI: owner start\n";
    constexpr auto leave = "GameUI: owner leave\n";
    const std::vector<BYTE> click{6,0,4,0,0xa2,3,0x17,2}, escape{6,0,4,2,0,0,0,0};
    std::vector<BYTE> frame{static_cast<BYTE>(payload.size()),0};
    frame.insert(frame.end(),payload.begin(),payload.end());
    auto accept = [&](const std::vector<BYTE> &data) {
        for (size_t n=0; n<data.size(); ++n) assert(flow.inspect(data.data(),n) == LobbyFrame::Incomplete);
        assert(flow.inspect(data.data(),data.size()) == LobbyFrame::Ready);
        assert(!flow.inputComplete() && !flow.done());
        assert(flow.inspect(data.data(),data.size()) == LobbyFrame::Invalid);
    };
    auto invalid = [&](const std::vector<BYTE> &data) {
        assert(ManualLobbyFlow(flow).inspect(data.data(),data.size()) == LobbyFrame::Invalid);
    };
    invalid(frame);
    assert(!ManualLobbyFlow(flow).observe(page) && !ManualLobbyFlow(flow).observe(start));
    assert(flow.observe("GameUI: requesting owner") && flow.observe(" room\r\n"));
    const auto initial = flow;
    auto creatorFrame = frame;
    creatorFrame[2+43] = 1;
    accept(creatorFrame);
    assert(flow.observe(page));
    accept(click);
    assert(flow.observe(start) && flow.done() && flow.inputComplete());
    flow = initial;
    assert(!ManualLobbyFlow(flow).observe(request));
    invalid(click);
    invalid({static_cast<BYTE>(maxOwnerRoomBytes+1),0});
    bad = frame;
    bad[2+44] = 2; // Ready owner.
    invalid(bad);
    bad = frame;
    bad.push_back(0);
    invalid(bad);
    accept(frame);
    invalid(click);
    assert(!ManualLobbyFlow(flow).observe("GameUI: manual page=1\n"));
    assert(flow.observe(page));
    invalid(frame);
    for (const auto *line : {start,leave,request,page}) assert(!ManualLobbyFlow(flow).observe(line));
    for (int i : {0,1,2,3,4,5,6,7}) {
        bad = escape;
        ++bad[i];
        invalid(bad);
    }
    invalid({6,0,4,1,0,0,0,0});
    invalid({6,0,4,0,0,4,0,0});
    invalid({6,0,4,0,0,0,0,3});
    const auto ready = flow;
    constexpr auto shop = "GameUI: owner shop\n";
    constexpr auto stock = "GameUI: owner stock\n";
    for (const auto *flags : {"", "account-", "account-zero-"}) {
        const std::string mode = std::string("game-return-")+flags+"0501010100b1beb5d8000102c9fabbaf009001";
        MenuDirectory tabs;
        assert(parseMenuDirectory(mode.c_str(),tabs) && tabs.returnRoom && tabs.registeredOwner==(*flags!=0));
        assert(tabs.ownerHasBots == (std::string_view(flags)!="account-zero-"));
        flow = ManualLobbyFlow(tabs);
        assert(flow.observe(request));
        accept(frame);
        assert(flow.observe(page));
        const auto waiting = flow;
        assert(!ManualLobbyFlow(flow).observe(shop) && !ManualLobbyFlow(flow).observe(stock));
        accept(click);
        assert(ManualLobbyFlow(flow).observe(start)==tabs.ownerHasBots);
        for (const int x : {527,528,559,589,590,621,651,652}) for (BYTE y : {BYTE(0),BYTE(32),BYTE(63),BYTE(64)}) {
            flow = waiting;
            accept({6,0,4,0,static_cast<BYTE>(x),static_cast<BYTE>(x>>8),y,0});
            const bool validTab = tabs.registeredOwner && x>=528 && x<652 && y<64;
            assert(ManualLobbyFlow(flow).observe(shop)==(validTab && x<590));
            assert(ManualLobbyFlow(flow).observe(stock)==(validTab && x>=590));
            if (validTab) {
                assert(!ManualLobbyFlow(flow).observe(start));
                assert(flow.observe(x<590?shop:stock) && flow.done() && flow.inputComplete());
                assert(!flow.observe(stock));
            } else assert(flow.observe(page) && !flow.done());
        }
    }
    flow = ready;
    accept(escape);
    assert(!ManualLobbyFlow(flow).observe(start) && !ManualLobbyFlow(flow).observe(page));
    assert(flow.observe(leave) && flow.inputComplete() && flow.done());
    invalid(click);
    flow = ready;
    accept(click);
    assert(!ManualLobbyFlow(flow).observe("GameUI: request ready=2\n"));
    assert(!ManualLobbyFlow(flow).observe(leave));
    assert(!ManualLobbyFlow(flow).observe("GameUI: owner bots=9\n"));
    assert(flow.observe(start) && flow.inputComplete() && flow.done());

    auto key = [](BYTE ch) { return std::vector<BYTE>{6,0,4,3,ch,0,0,0}; };
    assert(!ownerKey(nullptr,6));
    for (unsigned i=0; i<256; ++i) {
        const auto data = key(static_cast<BYTE>(i));
        const bool allowed = std::string_view("/bot 0123456789\b\r").find(static_cast<char>(i)) != std::string_view::npos;
        assert(ownerKey(data.data()+2,6) == allowed);
        assert(!ownerKey(data.data()+2,5) && !ownerKey(data.data()+2,7));
        flow = ready;
        if (!allowed) { invalid(data); continue; }
        accept(data);
        invalid(click);
        invalid(escape);
        invalid({2,0,4,1});
        for (const auto *line : {start,leave,request}) assert(!ManualLobbyFlow(flow).observe(line));
        if (i != 13) assert(!ManualLobbyFlow(flow).observe("GameUI: owner bots=1\n"));
        assert(flow.observe(page));
    }
    flow = ready;
    for (unsigned i : {0u,1u,2u,3u,5u,6u,7u}) {
        bad=key(13);
        ++bad[i];
        invalid(bad);
    }
    for (BYTE count=0; count<=11; ++count) {
        flow = ready;
        accept(key(13));
        for (const auto *invalidCount : {"", "00", "01", "09", "12", "-1", "+1", "11 ", " 4", "4x"})
            assert(!ManualLobbyFlow(flow).observe(std::string("GameUI: owner bots=")+invalidCount+"\n"));
        assert(flow.observe("GameUI: owner bo"));
        assert(!ManualLobbyFlow(flow).observe("ts="+std::string(65,'1')+"\n"));
        assert(flow.observe("ts="+std::to_string(count)+"\r\n"));
        for (const auto *line : {page,start,leave,request}) assert(!ManualLobbyFlow(flow).observe(line));
        assert(!ManualLobbyFlow(flow).observe("GameUI: owner bots=1\n"));
        invalid(click);
        invalid(escape);
        invalid(key(13));
        invalid({2,0,4,static_cast<BYTE>(count+1)});
        invalid({2,0,5,count});
        invalid({2,0,4,count,0});
        invalid({3,0});
        accept({2,0,4,count});
        assert(!ManualLobbyFlow(flow).observe(start) && !ManualLobbyFlow(flow).observe(leave));
        assert(flow.observe("GameUI: owner state bots="+std::to_string(count)+" editing=0 retry=0\n"));
        assert(flow.observe(page));
        accept(escape);
        assert(flow.observe(leave) && flow.inputComplete());
    }
    // Re-enter editing after a confirmed count of zero and submit another
    // command. Neither the old acknowledgement nor a stale Enter can recur.
    flow = ready;
    for (BYTE count : {BYTE{0},BYTE{4}}) {
        accept(click);
        assert(flow.observe("Member row 0 "+std::string(5464,'A')+"\n"+page));
        for (char ch : std::string("/bot ")+std::to_string(count)) {
            accept(key(static_cast<BYTE>(ch)));
            assert(flow.observe(page));
        }
        accept(key(13));
        assert(flow.observe("GameUI: owner bots="+std::to_string(count)+"\n"));
        if (count) invalid({2,0,4,0});
        accept({2,0,4,count});
        assert(!ManualLobbyFlow(flow).observe("GameUI: owner bots=4\n"));
        assert(flow.observe(page));
    }
    accept(click);
    assert(flow.observe(start) && flow.inputComplete() && flow.done());
    // The chat control may repaint after every keystroke. Its 49-page cap
    // is independent of the ordinary lobby's eight missed-click retries.
    flow = ready;
    for (unsigned i=1; i<49; ++i) {
        accept(i%3==0 ? click : key('b'));
        assert(flow.observe(page));
    }
    accept(click);
    assert(!ManualLobbyFlow(flow).observe(page));
    assert(flow.observe("GameUI: owner sta") && !flow.inputComplete() && !flow.done());
    assert(flow.observe("rt\n") && flow.inputComplete() && flow.done());
    invalid(escape);
    invalid(frame);
    for (const auto *line : {start,leave,request,page}) assert(!ManualLobbyFlow(flow).observe(line));
    assert(flow.observe("GameUI: native base panel initialized and released\nHost: clean exit\n"));
    std::puts("Original owner room: single member, replay, leave, keys, BOT replies and 49-page cap passed.");
}

static void checkArguments() {
    GameRoom room;
    assert(parseGameRoom("game-room-24-115-16-1-9-3", room) && room.difficulty == 3 && room.bots == 9);
    assert(parseGameRoom(L"game-room-24-115-10-1-9-7", room) && room.capacity == 10 && room.difficulty == 7);
    assert(parseGameRoom(L"game-room-24-115-12-1-9-7-3-10-5-2", room) && room.rounds == 3 &&
           room.kills == 10 && room.timeLimit == 5 && room.roundTime == 2);
    assert(parseGameRoom("game-room-24-115-12-1-9-7-255-65535-255-60", room) && room.kills == 65535);
    for (auto invalid : {"game-room-24-115-12-1-9-7-256-10-5-2", "game-room-24-115-12-1-9-7-3-65536-5-2",
                         "game-room-24-115-12-1-9-7-3-10-5-0", "game-room-24-115-12-1-9-7-3-10-5-61",
                         "game-room-24-115-12-1-9-7-3-10-5", "game-room-24-115-12-1-9-7-3-10-5-2-",
                         "game-room-24-115-16-1-16-7", "game-room-24-115-16-1-9-8", "game-room-24-115-16-0-9-3",
                         "game-room-24-115-16-1-0-0", "game-room-24-115-16-1-9-0 +command",
                         "game-room-24-115-16-01-9-0", "game-room-24-115-17-1-9-0", "game-room-24-115-16-1-9-",
                         "game-room-3-5-16-1-9-0", "game-room-24-115-16-1-9-0-"}) assert(!parseGameRoom(invalid, room));
    const std::wstring file = L"C:\\Test folder\\Bin\\cso2012-ds.exe";
    for (const auto *mode : {L"game-module", L"game-room-24-115-12-1-9-7"}) {
        const auto line = desktopCommand(file, mode);
        int count = 0;
        auto args = CommandLineToArgvW(line.c_str(), &count);
        assert(args && count == 2);
        assert(file == args[0] && !wcscmp(mode, args[1]));
        LocalFree(args);
    }
    std::puts("Isolated host command round trips passed.");
}

int main() {
    std::puts("Native host tests with synthetic inputs.");
    checkArguments();
    checkLocalSeat();
    checkViewHeaders();
    checkPairFlow();
    checkDuoModes();
    checkNetworkSeats();
    checkDuoFlow();
    checkDuoWindows();
    checkDuoPad();
    checkCommerce();
    checkPlayerSweep();
    checkMenuDirectory();
    checkLobbyReplies();
    checkLobbyMembers();
    checkOwnerRoom();
}
