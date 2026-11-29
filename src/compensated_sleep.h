#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>

// A private local error ledger: period - elapsed - previous_error, followed
// by exactly one sleep and error = after - before - requested. Neither the
// request nor the carried error may be read by game logic elsewhere.
struct CompensatedSleepPattern {
    int before_clock=-1,after_clock=-1,anchor_clock=-1,sleep=-1,subtract=-1;
    int now=-1,anchor=-1,elapsed=-1,error=-1,request=-1,period_field=0;
    int feedback_start=0,feedback_after=0,feedback_sleep=0,feedback_elapsed=0,feedback_error=0;
    int service_pc=-1;
    int carried_anchor_slot=-1;
    bool feedback() const {return feedback_sleep!=0;}
    bool earlier_anchor() const {return service_pc>=0;}
    int deadline_canvas=0,deadline_thread=0;
    bool midlet_deadline=false;
    bool valid() const {
        return midlet_deadline||(before_clock>=0&&after_clock>sleep&&subtract>after_clock&&
            (feedback()||earlier_anchor()||anchor_clock>subtract));
    }
};
template<class Length,class Call,class IsPeriod,class Handlers>
CompensatedSleepPattern recognize_compensated_sleep(const std::vector<uint8_t>& c,int sleep,
        Length length,Call call,IsPeriod is_period,const Handlers& handlers) {
    const int n=int(c.size());
    auto op=[&](int p,int b){return p>=0&&p<n&&c[p]==b;};
    auto cp=[&](int p){return p>=0&&p+1<n?(int(c[p])<<8)|c[p+1]:-1;};
    auto jump=[&](int p){return p>=0&&p+2<n?p+int16_t(cp(p+1)):-1;};
    auto local=[&](int& p,int generic,int compact){
        if(p<0||p>=n)return -1;
        const int b=c[p++];if(b>=compact&&b<compact+4)return b-compact;
        return b==generic&&p<n?int(c[p++]):-1;
    };
    auto clock=[&](int pc){
        return op(pc,0xb8)&&call(cp(pc+1),"java/lang/System","currentTimeMillis","()J");
    };
    std::vector<bool> boundaries(size_t(n),false);
    for(int at=0;at<n;){const int len=length(c,at);if(len<=0||at+len>n)return {};boundaries[size_t(at)]=true;at+=len;}
    if(!op(sleep,0xb8)||!call(cp(sleep+1),"java/lang/Thread","sleep","(J)V")||!boundaries[size_t(sleep)])return {};
    for(int before=0;before<sleep;) {
        const int next=before+length(c,before);int p=before;
        if(!clock(p)){before=next;continue;}
        CompensatedSleepPattern r;r.before_clock=before;r.sleep=sleep;p+=3;
        const bool earlier=!op(p,0x5c);
        if(!earlier)++p;
        r.now=local(p,0x37,0x3f);
        if(r.now<0){before=next;continue;}
        if(!earlier) {
            r.anchor=local(p,0x16,0x1e);
            if(r.anchor<0||!op(p++,0x65)){before=next;continue;}
            r.elapsed=local(p,0x37,0x3f);
            if(r.elapsed<0){before=next;continue;}
        }
        if(!op(p,0xb2)||!is_period(cp(p+1),earlier)){before=next;continue;}
        r.period_field=cp(p+1);p+=3;
        if(earlier) {
            if(!op(before-4,0x2a)||!op(before-3,0xb6)||!boundaries[size_t(before-4)]||
               !call(cp(before-2),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
               !op(p++,0x85)||local(p,0x16,0x1e)!=r.now){before=next;continue;}
            r.anchor=local(p,0x16,0x1e);
            if(r.anchor<0||!op(p++,0x65)){before=next;continue;}
            r.service_pc=before-3;
        } else if(local(p,0x16,0x1e)!=r.elapsed){before=next;continue;}
        if(!op(p++,0x65)){before=next;continue;}
        const int error_read=p;r.error=local(p,0x16,0x1e);
        if(r.error<0||!op(p++,0x65)||!op(p++,0x5c)){before=next;continue;}
        const int request_write=p;r.request=local(p,0x37,0x3f);
        if(r.request<0||!op(p++,0x09)||!op(p++,0x94)||!op(p,0x9e)){before=next;continue;}
        const int guard=p,no_sleep=jump(p);p+=3;const int request_read=p;
        if(local(p,0x16,0x1e)!=r.request||p!=sleep){before=next;continue;}
        p=sleep+3;const int after_jump=op(p,0xa7)?p:-1;
        if(after_jump>=0)p=jump(p);
        r.after_clock=p;
        if(!clock(p)){before=next;continue;}p+=3;
        if(local(p,0x16,0x1e)!=r.now||!op(p++,0x65)){before=next;continue;}
        const int compensation_read=p;
        if(local(p,0x16,0x1e)!=r.request||!op(p,0x65)){before=next;continue;}
        r.subtract=p++;const int error_write=p;
        if(local(p,0x37,0x3f)!=r.error||!op(p,0xa7)){before=next;continue;}
        const int done_jump=p,done=jump(p);p+=3;
        if(p!=no_sleep){before=next;continue;}
        if(earlier) {
            if(!op(p,0xb8)||!call(cp(p+1),"java/lang/Thread","yield","()V")){before=next;continue;}
            p+=3;
        }
        if(!op(p++,0x09)){before=next;continue;}
        const int error_zero=p;
        if(local(p,0x37,0x3f)!=r.error||p!=done){before=next;continue;}
        int refresh_start=-1,refresh_store=-1;
        if(earlier) {
            // The previous elapsed value may share the request slot. Every
            // pass overwrites that slot before game logic reads it again.
            for(int start=0;start<before;start+=length(c,start)) {
                if(!clock(start))continue;
                int cursor=start+3;
                if(local(cursor,0x16,0x1e)!=r.anchor||!op(cursor++,0x65))continue;
                const int store=cursor;
                if(local(cursor,0x37,0x3f)!=r.request||!clock(cursor)||cursor>=r.service_pc)continue;
                const int anchor_clock=cursor;
                cursor+=3;
                if(local(cursor,0x37,0x3f)!=r.anchor)continue;
                refresh_start=start;refresh_store=store;r.anchor_clock=anchor_clock;
            }
            if(refresh_start<0||!op(p,0xa7)||jump(p)<0||jump(p)>refresh_start){before=next;continue;}
            p+=3;
        } else {
            if(!clock(p)){before=next;continue;}
            r.anchor_clock=p;p+=3;
            if(local(p,0x37,0x3f)!=r.anchor){before=next;continue;}
        }
        const int end=p;
        bool safe=true;
        for(int x:{r.now,r.anchor,r.elapsed,r.error,r.request})
            for(int y:{r.now,r.anchor,r.elapsed,r.error,r.request})
                if(x>=0&&y>=0&&x+1==y)safe=false;
        if(earlier)for(const auto& h:handlers)
            if(h.pc>refresh_start&&h.pc<end)safe=false;
        if(r.now==r.anchor||r.now==r.elapsed||r.now==r.error||r.now==r.request||
           r.anchor==r.elapsed||r.anchor==r.error||r.anchor==r.request||r.elapsed==r.error||
           r.elapsed==r.request||r.error==r.request)safe=false;
        for(int at=0;safe&&at<n;at+=length(c,at)) {
            const int b=c[at];int slot=-1,width=1;bool read=false,write=false;
            if(b>=0x15&&b<=0x19){slot=at+1<n?c[at+1]:-1;read=true;width=b==0x16||b==0x18?2:1;}
            else if(b>=0x36&&b<=0x3a){slot=at+1<n?c[at+1]:-1;write=true;width=b==0x37||b==0x39?2:1;}
            else if(b>=0x1a&&b<=0x2d){slot=(b-0x1a)%4;read=true;width=(b>=0x1e&&b<=0x21)||(b>=0x26&&b<=0x29)?2:1;}
            else if(b>=0x3b&&b<=0x4e){slot=(b-0x3b)%4;write=true;width=(b>=0x3f&&b<=0x42)||(b>=0x47&&b<=0x4a)?2:1;}
            else if(b==0x84){slot=at+1<n?c[at+1]:-1;read=write=true;}
            else if(b==0xc4||b==0xa8||b==0xa9||b==0xc9){safe=false;break;}
            auto overlaps=[&](int target){return slot>=0&&slot<target+2&&slot+width>target;};
            if(overlaps(r.request)) {
                const bool refreshed=earlier&&slot==r.request&&width==2&&
                    ((write&&at==refresh_store)||(read&&at>refresh_store&&at<before));
                const bool initial=earlier&&write&&at<refresh_start;
                if(!refreshed&&!initial&&!((read&&(at==request_read||at==compensation_read))||(write&&at==request_write)))safe=false;
            }
            if(overlaps(r.error)) {
                bool initial=false;
                if(write&&at<before&&slot==r.error&&width==2) {
                    for(int prev=0;prev<at;prev+=length(c,prev))if(prev+length(c,prev)==at)initial=op(prev,0x09);
                }
                if(!((read&&at==error_read)||(write&&(at==error_write||at==error_zero))||initial))safe=false;
            }
            // No unrelated control-flow entry can reach the compensation.
            if((b>=0x99&&b<=0xa7)||b==0xc6||b==0xc7) {
                const int target=jump(at);
                if(target>before&&target<end&&at!=guard&&at!=after_jump&&at!=done_jump)safe=false;
                if(earlier&&(target<0||target>=n||!boundaries[size_t(target)]||
                   (target>refresh_start&&target<before&&(at<refresh_start||at>=before))))safe=false;
            } else if(b==0xaa||b==0xab||b==0xc8)safe=false;
        }
        for(int at:{r.before_clock,r.after_clock,r.anchor_clock,r.sleep,r.subtract,no_sleep,done})
            if(at<0||at>=n||!boundaries[size_t(at)])safe=false;
        if(safe)return r;
        before=next;
    }
    return {};
}
// Instance fields carry private feedback from the previous frame. The whole
// loop proves that the corrected elapsed value only tunes the next sleep.
template<class Call,class Field,class Constant,class Handlers,class Catch>
CompensatedSleepPattern recognize_adaptive_compensated_sleep(const std::vector<uint8_t>& code,int flags,int sleep,
        Call call,Field field,Constant constant,const Handlers& handlers,Catch caught) {
    if(code.size()!=221||flags!=0x0011||sleep!=28||handlers.size()!=1)return {};
    constexpr int16_t shape[]={
        0xb2,-1,-1,0x99,0x00,0xce,0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0xb6,-1,
        -1,0x2a,0xb6,-1,-1,0xb8,-1,-1,0x2a,0xb4,-1,-1,0xb8,-1,-1,0xa7,
        0x00,0x1e,0x4c,0xb2,-1,-1,0xbb,-1,-1,0x59,0xb7,-1,-1,0x13,-1,-1,
        0xb6,-1,-1,0x2b,0xb6,-1,-1,0xb6,-1,-1,0xb6,-1,-1,0x2a,0xb8,-1,
        -1,0xb5,-1,-1,0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb5,-1,
        -1,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x85,0x94,0x9c,0x00,0x25,0x2a,0x2a,
        0xb4,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0x59,0xb4,-1,
        -1,0x2a,0xb4,-1,-1,0x14,-1,-1,0x6d,0x61,0xb5,-1,-1,0xa7,0x00,0x49,
        0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x85,0x94,0x9e,0x00,0x3c,0x2a,0x2a,0xb4,
        -1,-1,0x2a,0xb4,-1,-1,0x85,0x65,0xb5,-1,-1,0x2a,0xb4,-1,-1,0x2a,
        0xb4,-1,-1,0x14,-1,-1,0x6d,0x65,0x09,0x94,0x9e,0x00,0x17,0x2a,0x59,0xb4,
        -1,-1,0x2a,0xb4,-1,-1,0x14,-1,-1,0x6d,0x65,0xb5,-1,-1,0xa7,0x00,
        0x08,0x2a,0x09,0xb5,-1,-1,0xb2,-1,-1,0x0a,0x61,0xb3,-1,-1,0xa7,0xff,
        0x32,0xb2,-1,-1,0x04,0xb6,-1,-1,0x01,0xb3,-1,-1,0xb1,
    };
    for(size_t i=0;i<code.size();++i)if(shape[i]>=0&&shape[i]!=code[i])return {};
    auto cp=[&](int pc){return (int(code[pc+1])<<8)|code[pc+2];};
    const auto& h=handlers.front();
    if(h.start!=24||h.end!=31||h.pc!=34||!caught(h.catch_cp)||
       !call(cp(7),"java/lang/System","currentTimeMillis","()J")||cp(62)!=cp(7)||
       !call(cp(14),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !call(cp(18),"javax/microedition/lcdui/Canvas","serviceRepaints","()V")||
       !call(cp(21),"java/lang/Thread","yield","()V")||
       !call(cp(28),"java/lang/Thread","sleep","(J)V"))return {};
    const int first=cp(10),last=cp(65),request=cp(25),elapsed=cp(78),error=cp(105),period=cp(86);
    const int stamps[]={first,last,request,elapsed,error};
    for(int i=0;i<5;++i) {
        if(!field(stamps[i],"J",true))return {};
        for(int j=0;j<i;++j)if(stamps[i]==stamps[j])return {};
    }
    if(!field(period,"I",false)||cp(70)!=last||cp(74)!=first||cp(198)!=cp(203))return {};
    for(int pc:{82,101,129,143})if(cp(pc)!=elapsed)return {};
    for(int pc:{110,122,156,175,187,195})if(cp(pc)!=request)return {};
    for(int pc:{114,152,160,179})if(cp(pc)!=error)return {};
    for(int pc:{96,133,147})if(cp(pc)!=period)return {};
    for(int pc:{117,163,182})if(constant(cp(pc))!=2)return {};
    CompensatedSleepPattern p;
    p.anchor_clock=p.before_clock=7;p.after_clock=62;p.sleep=28;p.subtract=77;
    p.feedback_start=first;p.feedback_after=last;p.feedback_sleep=request;
    p.feedback_elapsed=elapsed;p.feedback_error=error;p.period_field=period;
    return p;
}

// A MIDlet requests a frame, reads the clock, and sleeps for period minus
// elapsed time. Only the active branch advances the private anchor by the
// original timeout; the two independent scene sleeps jump over that advance.
template<class Member,class Field,class Constant,class Handlers,class Catch>
CompensatedSleepPattern recognize_midlet_deadline_feedback(const std::vector<uint8_t>& c,int flags,int sleep,
        Member member,Field field,Constant constant,const Handlers& handlers,Catch caught) {
    if(c.size()!=140||flags!=0x0001||sleep!=105||handlers.size()!=1)return {};
    constexpr int16_t shape[]={
        0xb2,-1,-1,0x04,0x60,0xb3,-1,-1,0x2a,0xb4,-1,-1,0xb6,-1,-1,
        0x2a,0xb8,-1,-1,0xb5,-1,-1,0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,
        0x65,0xb5,-1,-1,0x2a,0x2a,0xb4,-1,-1,0xb5,-1,-1,
        0xb2,-1,-1,0x10,70,0xa0,0,12,0x14,-1,-1,0xb8,-1,-1,0xa7,0,69,
        0xb2,-1,-1,0x05,0xa0,0,20,0xb2,-1,-1,0x10,17,0xa2,0,12,0x14,-1,-1,
        0xb8,-1,-1,0xa7,0,45,0x2a,0xb4,-1,-1,0xb2,-1,-1,0x85,0x94,0x9c,0,33,
        0xb2,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0xb8,-1,-1,0x2a,0x59,0xb4,-1,-1,
        0xb2,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0x61,0xb5,-1,-1,0x2a,0xb4,-1,-1,
        0xb3,-1,-1,0xa7,0xff,0x7b,0x57,0xa7,0xff,0x77,
    };
    static_assert(sizeof(shape)/sizeof(shape[0])==140);
    for(size_t i=0;i<c.size();++i)if(shape[i]>=0&&shape[i]!=c[i])return {};
    auto cp=[&](int pc){return (int(c[pc+1])<<8)|c[pc+2];};
    const auto& h=handlers.front();
    if(h.start!=0||h.end!=133||h.pc!=136||!caught(h.catch_cp)||
       !member(cp(12),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !member(cp(16),"java/lang/System","currentTimeMillis","()J")||
       !member(cp(105),"java/lang/Thread","sleep","(J)V")||
       cp(54)!=cp(105)||cp(78)!=cp(105)||constant(cp(51))!=150||constant(cp(75))!=250||
       cp(0)!=cp(5)||cp(43)!=cp(60))return {};
    const int stamp=cp(19),anchor=cp(28),elapsed=cp(32),publish=cp(130),period=cp(88);
    if(!field(stamp,"J",false,true)||!field(anchor,"J",false,true)||!field(elapsed,"J",false,true)||
       !field(publish,"J",true,true)||!field(period,"S",true,false)||
       stamp==anchor||stamp==elapsed||anchor==elapsed||
       cp(24)!=stamp||cp(37)!=stamp||cp(40)!=anchor||cp(110)!=anchor||cp(123)!=anchor||cp(127)!=anchor||
       cp(85)!=elapsed||cp(101)!=elapsed||cp(118)!=elapsed||cp(96)!=period||cp(113)!=period)return {};
    CompensatedSleepPattern p;
    p.sleep=sleep;p.subtract=121;p.period_field=period;p.midlet_deadline=true;
    p.feedback_start=stamp;p.feedback_after=anchor;p.feedback_elapsed=elapsed;p.feedback_error=publish;
    return p;
}

// An unconditional repaint loop advances a scheduling anchor and copies it
// into a pair of published timestamps. Keep those Java copies and their
// ordering; the anchor itself requires separate archive-wide confinement.
template<class Member,class Field,class Handlers,class Catch>
CompensatedSleepPattern recognize_midlet_published_deadline(const std::vector<uint8_t>& c,int flags,int sleep,
        Member member,Field field,const Handlers& handlers,Catch caught) {
    if(c.size()!=116||flags!=0x0001||sleep!=72||handlers.size()!=1)return {};
    constexpr int16_t shape[]={
        0xa7,0x0,0x3,0xb2,-1,-1,0x4,0x60,0xb3,-1,-1,0x2a,0xb4,-1,-1,0xb6,-1,-1,0x2a,0xb8,
        -1,-1,0xb5,-1,-1,0x2a,0x2a,0xb4,-1,-1,0x2a,0xb4,-1,-1,0x65,0xb5,-1,-1,0x2a,0x2a,
        0xb4,-1,-1,0xb5,-1,-1,0x2a,0xb4,-1,-1,0xb2,-1,-1,0x85,0x94,0x9c,0x0,0x26,0x2a,0xb4,
        -1,-1,0x57,0xb2,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0xb8,-1,-1,0x2a,0x59,0xb4,-1,-1,
        0xb2,-1,-1,0x85,0x2a,0xb4,-1,-1,0x65,0x61,0xb5,-1,-1,0xb2,-1,-1,0xb3,-1,-1,0x2a,
        0xb4,-1,-1,0xb3,-1,-1,0xa7,0x0,0x7,0x4c,0xa7,0x0,0x3,0xa7,0xff,0x92,
    };
    static_assert(sizeof(shape)/sizeof(shape[0])==116);
    for(size_t i=0;i<c.size();++i)if(shape[i]>=0&&shape[i]!=c[i])return {};
    const auto& h=handlers.front();
    auto cp=[&](int pc){return (int(c[pc+1])<<8)|c[pc+2];};
    if(h.start!=3||h.end!=106||h.pc!=109||!caught(h.catch_cp)||
       !member(cp(15),"javax/microedition/lcdui/Canvas","repaint","()V")||
       !member(cp(19),"java/lang/System","currentTimeMillis","()J")||
       !member(cp(72),"java/lang/Thread","sleep","(J)V")||
       cp(3)!=cp(8)||!field(cp(3),"I",true,false)||!field(cp(59),"Ljava/lang/Thread;",false,false))return {};
    const int stamp=cp(22),anchor=cp(31),elapsed=cp(35),period=cp(50),published=cp(93),previous=cp(96);
    const auto* stamp_field=field(stamp,"J",false,false);
    const auto* anchor_field=field(anchor,"J",false,false);
    const auto* elapsed_field=field(elapsed,"J",false,false);
    const auto* published_field=field(published,"J",true,false);
    const auto* previous_field=field(previous,"J",true,false);
    if(!stamp_field||!anchor_field||!elapsed_field||!field(period,"S",true,false)||!published_field||!previous_field||
       published_field==previous_field||stamp_field==anchor_field||stamp_field==elapsed_field||anchor_field==elapsed_field||
       cp(27)!=stamp||cp(40)!=stamp||cp(43)!=anchor||cp(77)!=anchor||cp(90)!=anchor||cp(100)!=anchor||
       cp(47)!=elapsed||cp(68)!=elapsed||cp(85)!=elapsed||cp(63)!=period||cp(80)!=period||cp(103)!=published)return {};
    CompensatedSleepPattern p;
    p.sleep=sleep;p.subtract=88;p.period_field=period;p.midlet_deadline=true;
    p.feedback_start=stamp;p.feedback_after=anchor;p.feedback_elapsed=elapsed;
    p.deadline_canvas=cp(12);p.deadline_thread=cp(59);
    return p;
}

struct CompensatedSleepState {
    const void* method=nullptr;
    CompensatedSleepPattern pattern;
    int canvas=0,cap=0;
    size_t depth=0;
    uint64_t draws=0,feedback_epoch=0,feedback_disruptions=0,feedback_request=0;
    uint32_t feedback_canvas_generation=0;
    int64_t feedback_clock_epoch=0;
    int feedback_period_ms=0;
    int64_t anchor_ms=0,before_ms=0,after_ms=0,requested_ms=0,cut_ms=0,started_us=0;
    bool anchor_seen=false,pending=false,after_seen=false;
    void cancel(){anchor_seen=pending=after_seen=false;cut_ms=0;feedback_request=0;}
    void reset(){*this={};}
};
