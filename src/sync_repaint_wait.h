#pragma once

#include <cstddef>
#include <cstdint>

namespace sync_repaint_wait {

struct Suffix {
    int state_cp=0, current_cp=0, previous_cp=0, limit_cp=0, clock_cp=0, yield_cp=0;
    int exempt_state=0, delta_local=-1, anchor_local=-1;
};

namespace detail {

struct Reader {
    const uint8_t* code;
    size_t size, pos;

    bool byte(int& value) {
        if(pos>=size)return false;
        value=code[pos++];
        return true;
    }

    bool opcode(int expected) {
        int value;
        return byte(value) && value==expected;
    }

    bool u16(int& value) {
        int hi,lo;
        if(!byte(hi)||!byte(lo))return false;
        value=(hi<<8)|lo;
        return true;
    }

    bool reference(int op,int& index) {
        return opcode(op) && u16(index) && index!=0;
    }

    bool integer(int& value) {
        int op;
        if(!byte(op))return false;
        if(op>=0x02 && op<=0x08){value=op-0x03;return true;}
        if(op==0x10 && byte(value)) {
            if(value>=0x80)value-=0x100;
            return true;
        }
        if(op==0x11 && u16(value)) {
            if(value>=0x8000)value-=0x10000;
            return true;
        }
        return false;
    }

    bool long_local(int wide,int compact,int& local) {
        int op;
        if(!byte(op))return false;
        if(op==wide)return byte(local);
        if(op<compact || op>compact+3)return false;
        local=op-compact;
        return true;
    }

    bool branch(int op,size_t& target) {
        const size_t pc=pos;
        int offset;
        if(!opcode(op)||!u16(offset))return false;
        if(offset>=0x8000) {
            const size_t distance=0x10000-offset;
            if(distance>pc)return false;
            target=pc-distance;
        } else {
            if(size_t(offset)>=size-pc)return false;
            target=pc+size_t(offset);
        }
        return true;
    }
};

} // namespace detail

// Verify only the instructions from a synchronous repaint's return to the
// first potential Java yield. Class and value checks belong to the caller.
inline bool scan(const uint8_t* code,size_t size,size_t start,Suffix& result) {
    if(!code || start>=size)return false;
    detail::Reader in{code,size,start};
    Suffix out;
    size_t state_exit,large_exit,negative_exit;
    int first_delta,second_delta;
    if(!in.reference(0xb2,out.state_cp) || !in.integer(out.exempt_state) ||
       !in.branch(0x9f,state_exit) || !in.reference(0xb2,out.current_cp) ||
       !in.reference(0xb2,out.previous_cp) || !in.opcode(0x65) ||
       !in.long_local(0x37,0x3f,out.delta_local) ||
       !in.long_local(0x16,0x1e,first_delta) || !in.reference(0x14,out.limit_cp) ||
       !in.opcode(0x94) || !in.branch(0x9c,large_exit) ||
       !in.long_local(0x16,0x1e,second_delta) || !in.opcode(0x09) ||
       !in.opcode(0x94) || !in.branch(0x9b,negative_exit) ||
       !in.reference(0xb8,out.clock_cp) || !in.long_local(0x37,0x3f,out.anchor_local) ||
       !in.reference(0xb8,out.yield_cp))return false;
    if(state_exit>=start || large_exit!=negative_exit || large_exit<in.pos ||
       out.delta_local!=first_delta || out.delta_local!=second_delta ||
       (out.anchor_local>=out.delta_local-1 && out.anchor_local<=out.delta_local+1))return false;
    result=out;
    return true;
}

inline bool will_yield(const Suffix& suffix,int state,int64_t current,int64_t previous,int64_t limit) {
    return state!=suffix.exempt_state && limit>0 && previous>=0 && current>=previous &&
        current-previous<limit;
}

} // namespace sync_repaint_wait
