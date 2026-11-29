// A visible Canvas iteration can measure several phases before waiting for
// the remainder. Only the completed synchronous submission from that same
// iteration earns a shorter host deadline.
static FrameWaitPattern frame_wait_bind_staged_sync(const Method& method,int start,const Method* clock) {
    if(method.native||method.name!="run"||method.desc!="()V"||(method.flags&0x0028)||
       start<0||method.code.size()>1024)return {};
    const int cid=method.class_id;
    const auto& cls=VMS_CL(g_classes)[cid];
    const auto& code=method.code;
    const int size=int(code.size());
    auto byte=[&](int p,int b){return p>=0&&p<size&&code[size_t(p)]==b;};
    auto take=[&](int& p,int b){if(!byte(p,b))return false;++p;return true;};
    auto u2=[&](int p){return p>=0&&p+1<size?(int(code[p])<<8)|code[p+1]:0;};
    auto jump=[&](int p){return p+int16_t(u2(p+1));};
    auto operand=[&](int& p,int op){
        const int value=frame_wait_operand(method,p,op);
        if(value>0)p+=3;
        return value;
    };
    auto local=[&](int& p,int generic,int compact) {
        if(p<0||p>=size)return -1;
        const int op=code[p];
        if(op>=compact&&op<compact+4){++p;return op-compact;}
        if(op==generic&&p+1<size){p+=2;return int(code[p-1]);}
        return -1;
    };
    auto field=[&](int& p,int op,const char* type) {
        const int at=p,cp=operand(p,op);
        if(wrapped_wait_field(cls,cid,cp,type,op==0xb3,true))return cp;
        p=at;return 0;
    };
    auto long_constant=[&](int& p) {
        const int cp=operand(p,0x14);
        return cp>0&&size_t(cp)<cls.cp.size()&&cls.cp[cp].tag==5?cls.cp[cp].l:int64_t(0);
    };
    auto is_clock=[&](int pc) {
        const int cp=frame_wait_operand(method,pc,0xb8);
        return clock?wrapped_wait_method(cls,cp,nullptr,"()J",false)==clock:
            frame_wait_member(cls,cp,"java/lang/System","currentTimeMillis","()J");
    };
    if(!is_clock(start)||!frame_wait_canvas_native(cid,"wait","(J)V","java/lang/Object"))return {};
    FrameWaitPattern pattern;
    pattern.start_pc=start;pattern.staged.clock=clock;
    int work=start+3;
    const bool copy=take(work,0x5c);
    pattern.start.local=local(work,0x37,0x3f);
    if(pattern.start.local>=0) {
        if(pattern.start.local==0||(copy&&!field(work,0xb3,"J")))return {};
    } else if(copy||!byte(start-1,0x2a)||!(pattern.start.field=field(work,0xb5,"J")))return {};

    struct Edge {int from,to;};
    std::vector<Edge> edges;
    std::vector<int> boundaries;
    for(int pc=0;pc<size;) {
        boundaries.push_back(pc);
        const int op=code[pc],length=jvm_op_length(code,size_t(pc));
        if(length<=0||length>size-pc||op==0xa8||op==0xa9||op==0xc8||op==0xc9||op==0xc4)return {};
        if((op>=0x99&&op<=0xa7)||op==0xc6||op==0xc7)edges.push_back({pc,jump(pc)});
        if(op==0xaa||op==0xab) {
            auto word=[&](int at){return int32_t((uint32_t(u2(at))<<16)|uint32_t(u2(at+2)));};
            const int header=(pc+4)&~3;
            const int64_t count=op==0xaa?int64_t(word(header+8))-word(header+4)+1:word(header+4);
            const int base=header+(op==0xaa?12:8),stride=op==0xaa?4:8;
            if(count<0||base+count*stride!=pc+length)return {};
            auto add=[&](int offset){
                const int64_t target=int64_t(pc)+word(offset);
                if(target<0||target>=size)return false;
                edges.push_back({pc,int(target)});return true;
            };
            if(!add(header))return {};
            for(int i=0;i<count;++i)if(!add(base+i*stride+(op==0xaa?0:4)))return {};
        }
        pc+=length;
    }
    for(const auto& e:edges)
        if(!std::binary_search(boundaries.begin(),boundaries.end(),e.to))return {};

    auto load_elapsed=[&](int& p,const FrameWaitValue& elapsed) {
        return elapsed.local>=0?local(p,0x16,0x1e)==elapsed.local:
            take(p,0x2a)&&field(p,0xb4,"J")==elapsed.field;
    };
    auto remainder=[&](FrameWaitPattern& result,int p) {
        const int64_t fixed=long_constant(p);
        int dynamic=0;
        if(!fixed) {
            if(!take(p,0x2a)||(dynamic=field(p,0xb4,"S"))==0||!take(p,0x85))return false;
        } else if(fixed<8||fixed>120)return false;
        if(!take(p,0x94)||!byte(p,0x9c))return false;
        const int overtime=jump(p);p+=3;
        if(!take(p,0x2a)||!take(p,0x59))return false;
        const int lock=local(p,0x3a,0x4b),enter=p;
        if(lock<=0||!take(p,0xc2)||!take(p,0x2a))return false;
        if(fixed?long_constant(p)!=fixed:(!take(p,0x2a)||field(p,0xb4,"S")!=dynamic||!take(p,0x85)))return false;
        if(!load_elapsed(p,result.elapsed)||!take(p,0x65))return false;
        const int wait=p;
        if(!frame_wait_member(cls,operand(p,0xb6),"java/lang/Object","wait","(J)V")||
           local(p,0x19,0x2a)!=lock)return false;
        const int leave=p;
        if(!take(p,0xc3)||!byte(p,0xa7)||overtime<=p||jump(p)<overtime||
           !frame_wait_safe_handlers(method,start,leave+1,enter,leave,lock,true))return false;
        for(const auto& e:edges)
            if((e.from<start||e.from>leave)&&e.to>start&&e.to<=leave)return false;
        result.wait_pc=wait;result.period_ms=fixed;result.period.field=dynamic;
        return true;
    };

    for(int at:boundaries) {
        if(at<work)continue;
        const int op=code[at];
        if(op==0xb6&&byte(at-1,0x2a)) {
            const int cp=frame_wait_operand(method,at,op);
            if(byte(at-5,0x2a)&&wrapped_wait_canvas_call(cls,frame_wait_operand(method,at-4,op),"repaint","()V")&&
               wrapped_wait_canvas_call(cls,cp,"serviceRepaints","()V")) {
                pattern.staged.paint_call=pattern.visible_service_pc=at;
                pattern.staged.helper=nullptr;
            } else if(clock) {
                const auto* helper=wrapped_wait_method(cls,cp,nullptr,"()V",false);
                if(helper&&helper->class_id==cid&&!helper->native&&!(helper->flags&0x0028)&&helper->handlers.empty()&&
                   helper->code.size()==9&&frame_wait_bytes(*helper,0,{0x2a,0xb6,-1,-1,0x2a,0xb6,-1,-1,0xb1})&&
                   wrapped_wait_canvas_call(cls,frame_wait_operand(*helper,1,0xb6),"repaint","()V")&&
                   wrapped_wait_canvas_call(cls,frame_wait_operand(*helper,5,0xb6),"serviceRepaints","()V")) {
                    pattern.staged.paint_call=at;pattern.visible_service_pc=5;pattern.staged.helper=helper;
                }
            }
        }
        if(pattern.staged.valid()&&is_clock(at)) {
            auto result=pattern;
            int p=at+3;
            if(pattern.start.field) {
                // Store the new clock and use both instance values to compute
                // the elapsed value left on the operand stack by dup2_x1.
                const int end=field(p,0xb5,"J");
                if(!byte(at-1,0x2a)||!end||end==pattern.start.field||!take(p,0x2a)||!take(p,0x2a)||
                   field(p,0xb4,"J")!=end||!take(p,0x2a)||field(p,0xb4,"J")!=pattern.start.field||
                   !take(p,0x65)||!take(p,0x5d)||!(result.elapsed.field=field(p,0xb5,"J"))||
                   result.elapsed.field==end||result.elapsed.field==pattern.start.field)continue;
                result.staged.end_receiver=true;
            } else {
                const int first=local(p,0x16,0x1e);
                if(first==pattern.start.local&&take(p,0x65)) {
                    result.elapsed.local=local(p,0x37,0x3f);
                    if(result.elapsed.local>0) {
                        if(!load_elapsed(p,result.elapsed))continue;
                    } else {
                        if(!byte(at-1,0x2a)||!(result.elapsed.field=field(p,0xb5,"J"))||!load_elapsed(p,result.elapsed))continue;
                        result.staged.end_receiver=true;
                    }
                } else {
                    // Some loops clamp elapsed to the frame period before waiting.
                    p=at+3;
                    const int elapsed=local(p,0x37,0x3f);
                    // The sampled elapsed time can precede a separate transition
                    // delay. A taken sleep revokes the frame receipt at runtime.
                    if(frame_wait_bytes(method,p,{0xb2,-1,-1,0x9e,0,13,0x03,0xb3,-1,-1,0x14,-1,-1,0xb8,-1,-1})) {
                        int flag=p+7,delay=p+10;
                        if(field(flag,0xb3,"I")!=u2(p+1)||long_constant(delay)<=0||
                           !frame_wait_member(cls,frame_wait_operand(method,p+13,0xb8),"java/lang/Thread","sleep","(J)V"))continue;
                        p+=16;
                    }
                    if(elapsed<=0||local(p,0x16,0x1e)!=elapsed||local(p,0x16,0x1e)!=pattern.start.local||
                       !take(p,0x65)||!take(p,0x5c)||local(p,0x37,0x3f)!=elapsed||!take(p,0x09)||!take(p,0x94)||
                       !byte(p,0x9c))continue;
                    const int nonnegative=jump(p);p+=3;
                    if(!take(p,0x09)||local(p,0x37,0x3f)!=elapsed||!byte(p,0xa7))continue;
                    const int clamped=jump(p);p+=3;
                    if(p!=nonnegative||local(p,0x16,0x1e)!=elapsed)continue;
                    const int64_t limit=long_constant(p);
                    if(limit<8||limit>120||!take(p,0x94)||!byte(p,0x9e)||jump(p)!=clamped)continue;
                    p+=3;
                    if(long_constant(p)!=limit||local(p,0x37,0x3f)!=elapsed||p!=clamped)continue;
                    result.elapsed.local=elapsed;
                    if(!load_elapsed(p,result.elapsed)||!remainder(result,p)||result.period_ms!=limit)continue;
                }
            }
            if(!result.valid()&&!remainder(result,p))continue;
            const int end_entry=at-int(result.staged.end_receiver);
            for(const auto& e:edges) {
                if(e.from<start||e.from>=end_entry)continue;
                if(e.to<work||e.to>end_entry||(e.to<=e.from&&e.from>=result.staged.paint_call))return {};
            }
            result.end_pc=at;
            result.conditional_sync=true;
            return result;
        }
        if((op>=0xac&&op<=0xb1)||op==0xbf||op==0xc2||op==0xc3||
           frame_wait_member(cls,frame_wait_operand(method,at,0xb6),"java/lang/Object","wait","(J)V"))return {};
    }
    return {};
}
