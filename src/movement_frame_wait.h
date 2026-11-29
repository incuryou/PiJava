#pragma once
#include <array>
#include <cstdint>
#include <initializer_list>
#include <vector>

struct MovementFrameWaitProof {
    int start_cp=0,elapsed_cp=0,update_pc=-1,draw_pc=-1,flush_pc=-1,wait_pc=-1;
    int64_t period_ms=0;
    int update_work_cp=0,draw_work_cp=0,screen_cp=0,transition_cp=0;
    int queue_cp=0,overlay_cp=0,flag_cp=0,alternate_cp=0;
    bool valid() const {return wait_pc>=0;}
};

template<class Call,class Field,class Constant,class Handlers,class Catch,class Length>
MovementFrameWaitProof recognize_movement_frame_wait(const std::vector<uint8_t>& code,int clock_pc,Call call,
    Field field,Constant constant,const Handlers& handlers,Catch caught,Length length) {
    constexpr int size=912,walk_begin=324,walk_end=465,join=854;
    if((clock_pc!=135&&clock_pc!=855)||code.size()!=size||handlers.size()!=5)return {};
    constexpr int cp_byte=-1;
    static constexpr int16_t entry[]={
        // Splash phase and its original exit or return.
        0xb2,cp_byte,cp_byte,0x04,0xa2,0,0x75,0xa7,0,0x56,0x2a,0xb6,cp_byte,cp_byte,0x99,0,0x4f,
        0xb8,cp_byte,cp_byte,0x40,0x2a,0xb7,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,
        0xb8,cp_byte,cp_byte,0x1f,0x65,0x88,0x3e,0x1d,0x2a,0xb4,cp_byte,cp_byte,0xa2,0,0x24,
        0x2a,0xb4,cp_byte,cp_byte,0x1d,0x64,0x85,0xb8,cp_byte,cp_byte,0xa7,0,8,0x3a,4,0xa7,0,3,
        0xb2,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x85,0x61,0xb3,cp_byte,cp_byte,0xa7,0,0x0f,
        0xb2,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x85,0x61,0xb3,cp_byte,cp_byte,
        0xb2,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x94,0x9b,0xff,0xa5,
        0x2a,0xb7,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,0xa7,0,8,0x3a,5,0xa7,0,3,0xb1,0,0,0,
        // Worker identity, start sample, game tick, and screen transition.
        0x2a,0xb4,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0xa6,3,0x0a,0x2a,0xb8,cp_byte,cp_byte,0xb5,cp_byte,cp_byte,
        0xb2,cp_byte,cp_byte,0x0a,0x61,0xb3,cp_byte,cp_byte,0x2a,0xb7,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x99,0,0x1b,
        0xb2,cp_byte,cp_byte,0x99,2,0xb4,0x2a,0xb4,cp_byte,cp_byte,0xb8,cp_byte,cp_byte,0x03,0xb3,cp_byte,cp_byte,
        0x2a,0xb6,cp_byte,cp_byte,0xa7,2,0xa2,0xb2,cp_byte,cp_byte,
    };
    static constexpr int16_t dispatch[]={
        0xab,0,0,0,2,0x9c,0,0,0,6,
        0,0,0,1,0,0,1,0xbf,0,0,0,2,0,0,1,0xde,0,0,0,4,0,0,0,0x8a,
        0,0,0,8,0,0,0,0x52,0,0,0,0x20,0,0,2,0x4b,0,0,0,0x40,0,0,0,0x3a,
    };
    static constexpr int16_t movement[]={
        // Screen 4's counter, queued effect and alternate-render arms.
        0x2a,0xb4,cp_byte,cp_byte,0x99,0,0x25,0xb2,cp_byte,cp_byte,0x14,cp_byte,cp_byte,0x7f,0x09,0x94,
        0x9a,0,0x19,0x2a,0x59,0xb4,cp_byte,cp_byte,0x04,0x64,0x91,0xb5,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,
        0x9a,0,7,0x04,0xb3,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0xb6,cp_byte,cp_byte,0x9a,0,0x0e,
        0x2a,0xb7,cp_byte,cp_byte,0x2a,0xb6,cp_byte,cp_byte,0xa7,1,0xd8,
        0xb2,cp_byte,cp_byte,0x99,0,0x12,0x2a,0xb7,cp_byte,cp_byte,0x2a,0xb7,cp_byte,cp_byte,
        0x2a,0xb6,cp_byte,cp_byte,0xa7,1,0xc3,
        // Original update, dirty/overlay branch, draw, flag recheck and flush.
        0xb2,cp_byte,cp_byte,0x11,0,0xbf,0x7e,0x9a,0,0x34,0x2a,0xb7,cp_byte,cp_byte,
        0xb2,cp_byte,cp_byte,0x10,8,0x9f,0,9,0xb2,cp_byte,cp_byte,0x9a,0,9,0xb2,cp_byte,cp_byte,0x99,1,0xa1,
        0x2a,0xb7,cp_byte,cp_byte,0xb2,cp_byte,cp_byte,0x11,0,0xbf,0x7e,0x9a,1,0x93,
        0x2a,0xb6,cp_byte,cp_byte,0x03,0xb3,cp_byte,cp_byte,0xa7,1,0x88,
    };
    static constexpr int16_t wait_tail[]={
        // Shared elapsed calculation, synchronized wait, and cleanup.
        0x2a,0xb8,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x65,0xb5,cp_byte,cp_byte,
        0x2a,0xb4,cp_byte,cp_byte,0x14,cp_byte,cp_byte,0x94,0x9c,0,0x1d,
        0x2a,0x59,0x4c,0xc2,0x2a,0x14,cp_byte,cp_byte,0x2a,0xb4,cp_byte,cp_byte,0x65,0xb6,cp_byte,cp_byte,
        0x2b,0xc3,0xa7,0xfc,0xfd,0x4d,0x2b,0xc3,0x2c,0xbf,0xb8,cp_byte,cp_byte,0xa7,0xfc,0xf2,0xb1,0x57,0xb1,
    };
    static_assert(sizeof(entry)/sizeof(*entry)==186&&sizeof(dispatch)/sizeof(*dispatch)==58&&
                  sizeof(movement)/sizeof(*movement)==walk_end-walk_begin&&
                  sizeof(wait_tail)/sizeof(*wait_tail)==size-join);
    auto matches=[&](int at,const auto& shape){
        for(const int byte:shape){
            if(byte!=cp_byte&&code[at]!=byte)return false;
            ++at;
        }
        return true;
    };
    if(!matches(0,entry)||!matches(186,dispatch)||!matches(walk_begin,movement)||!matches(join,wait_tail))return {};

    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    auto branch=[](int op){return (op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7;};
    std::array<bool,size> boundary{};
    for(int pc=0;pc<size;){
        const int len=length(code,pc),op=code[pc];
        if(len<=0||len>size-pc||(branch(op)&&len!=3)||
           (op>=0xa8&&op<=0xab&&pc!=186)||op==0xc4||op==0xc8||op==0xc9)return {};
        if(pc>=244&&pc<walk_begin&&pc+len>=walk_begin&&
           (pc!=321||op!=0xa7||pc+int16_t(cp(pc))!=join))return {};
        boundary[pc]=true;
        pc+=len;
    }
    for(const int target:{186,244,268,walk_begin,walk_end,633,664,773,join})if(!boundary[target])return {};
    for(int pc=0;pc<size;++pc){
        if(!boundary[pc]||!branch(code[pc]))continue;
        const int target=pc+int16_t(cp(pc));
        if(target<0||target>=size||!boundary[target])return {};
        // Alternate screen work can join at the elapsed calculation, but only
        // the certified switch entry may enter the screen-4 update arm.
        const auto opaque=[](int at){return (at>=244&&at<walk_begin)||(at>=walk_end&&at<join);};
        if(opaque(pc)&&!opaque(target)&&target!=join)return {};
    }

    auto handler=[&](int index,int start,int end,int target,const char* type){
        const auto& h=handlers[index];
        return h.start==start&&h.end==end&&h.pc==target&&
               (type?h.catch_cp>0&&caught(h.catch_cp,type):h.catch_cp==0);
    };
    if(!handler(0,48,58,61,"java/lang/Exception")||!handler(1,108,112,115,"java/lang/Exception")||
       !handler(2,881,895,898,nullptr)||!handler(3,898,901,898,nullptr)||
       !handler(4,124,909,910,"java/lang/InterruptedException"))return {};

    const char* game_canvas="javax/microedition/lcdui/game/GameCanvas";
    const char* canvas="javax/microedition/lcdui/Canvas";
    const char* thread="java/lang/Thread";
    for(const int pc:{17,33,135,855})
        if(!call(cp(pc),"java/lang/System","currentTimeMillis","()J"))return {};
    for(const int pc:{177,379,400,455})
        if(!call(cp(pc),game_canvas,"flushGraphics","()V"))return {};
    if(!call(cp(11),"javax/microedition/lcdui/Displayable","isShown","()Z")||
       !call(cp(26),canvas,"repaint","()V")||!call(cp(30),canvas,"serviceRepaints","()V")||
       !call(cp(55),thread,"sleep","(J)V")||!call(cp(128),thread,"currentThread","()Ljava/lang/Thread;")||
       !call(cp(368),"java/util/Vector","isEmpty","()Z")||!call(cp(890),"java/lang/Object","wait","(J)V")||
       !call(cp(903),thread,"yield","()V"))return {};

    auto bind=[&](const char* desc,bool is_static,std::initializer_list<int> sites){
        const int key=field(cp(*sites.begin()),desc,is_static);
        if(!key)return 0;
        for(auto site=sites.begin()+1;site!=sites.end();++site)
            if(field(cp(*site),desc,is_static)!=key)return 0;
        return key;
    };
    const int splash_stage=bind("I",true,{0}),transition=bind("I",true,{153});
    const int counter=bind("J",true,{66,75,81,90,93}),tick=bind("J",true,{141,146,331});
    const int limit=bind("J",false,{97}),start=bind("J",false,{138,859}),elapsed=bind("J",false,{863,867,886});
    const int screen=bind("S",true,{183,420}),flag=bind("B",true,{406,444});
    const int dirty=bind("Z",true,{159,173,362,428,459}),overlay=bind("Z",true,{434});
    const int alternate=bind("Z",true,{385}),queue=bind("Ljava/util/Vector;",true,{365});
    if(!splash_stage||!transition||splash_stage==transition||!counter||!tick||counter==tick||
       !limit||!start||!elapsed||start==elapsed||limit==start||limit==elapsed||
       !screen||!flag||!dirty||!overlay||!alternate||dirty==overlay||dirty==alternate||overlay==alternate||!queue||
       !bind("B",false,{325,345,351,355})||
       !bind("I",false,{42,49,70,85})||!bind("Ljava/lang/Thread;",false,{125})||
       !bind("Ljavax/microedition/lcdui/Graphics;",false,{166}))return {};
    const int64_t period=constant(cp(870));
    const int update=cp(417),draw=cp(441);
    if(period!=32||constant(cp(882))!=period||constant(cp(334))!=7||
       !update||!draw||update==draw||cp(375)!=draw||cp(392)!=draw)return {};
    return {cp(138),cp(863),417,441,455,890,period,update,draw,cp(183),cp(153),cp(365),cp(434),cp(406),cp(385)};
}
