#include "../src/native_gesture.h"
#include "../src/input_window_rate.h"
#include <cassert>
#include <iostream>

using namespace native_gesture;

static void physical_windows(){
    for(int cap:{30,60}){
        (void)cap; // Neither deadline depends on the selected visual cap.
        Windows w;
        assert(!w.window_known && !w.window_live(0));
        w.arm(1000000);
        assert(w.window_live(1249000) && w.window_live(1250000) && !w.window_live(1251000));
        w.clear_window();assert(w.window_known && !w.window_live(1100000));
        w.begin_hold(2000000);
        assert(!w.long_hold(2349000) && !w.take_long(2349000));
        w.end_hold(2349000);
        assert(!w.long_hold(2351000) && !w.take_long(6000000));
        w.begin_hold(3000000);
        assert(w.long_hold(3350000) && w.take_long(3351000));
        assert(!w.take_long(5500000));
        w.end_hold(5600000);
        assert(w.long_hold(7000000));
        w.begin_hold(7100000);w.end_hold(7451000);
        assert(w.long_hold(8100000) && w.take_long(8100000) && !w.take_long(9000000));
    }
}

static Code code(std::initializer_list<int> bytes){
    Code out;
    for(int op:bytes){Op n;n.pc=int(out.size());n.op=op;if(op>=2 && op<=8)n.constant=op-3;out.push_back(n);}
    return out;
}
static void bytecode_contract(){
    Binding b;
    auto press=code({42,180,61,42,42,27,183,181,42,180,154,42,6,181,167,42,7,181,42,180,2,159,42,3,181,42,3,181,177});
    auto release=code({42,180,42,27,183,159,177,42,4,181,42,180,158,177});
    press[1].field=press[7].field=press[19].field=release[1].field=1;
    press[6].cp=release[4].cp=51;release[5].target=7;
    press[9].field=press[13].field=press[17].field=2;
    press[10].target=15;press[14].target=18;
    press[24].field=release[9].field=3;press[27].field=release[11].field=4;
    press[21].target=28;
    assert(callbacks(press,release,b) && b.count==3 && b.window==2 && b.age==4);
    auto wrong=release;wrong[4].cp=52;Binding other;
    assert(!callbacks(press,wrong,other));
    auto terminal=code({180,7,160,42,180,2,181,177});
    terminal[0].field=b.age;terminal[2].target=terminal[6].pc+3;terminal[6].field=b.key;
    assert(long_once(terminal,0,b));
    terminal[6].field=b.age;assert(!long_once(terminal,0,b));
    auto move=code({180,4,161,42,180,5,164,177});move[0].field=b.age;
    assert(!short_or_long(move,0,b) && !long_once(move,0,b));
}

static void measured_rate(){
    input_window::EffectiveSpeedup rate;
    rate.observe_sleep(30,32000);
    assert(rate.value(30,1.0,100000)==1);
    for(int frame=1;frame<=4;++frame){
        rate.observe_dispatch(30,frame,32000,15000,frame*40000);
        if(frame<4)assert(rate.measured_period_us(frame*40000)==0);
    }
    assert(rate.value(30,1.0,170000)>1.50 && rate.value(0,3.0,170000)==1);
    rate.observe_dispatch(30,5,32000,31500,200000);
    assert(rate.value(30,1.0,200000)==1 && rate.value(60,2.0,200000)==2);
}
int main(){
    native_gesture::TimestampBinding stamp;assert(!native_gesture::timestamp_callbacks({}, {},stamp));
    physical_windows();bytecode_contract();measured_rate();
    std::cout<<"PASS: 250/350ms physical deadlines, release freeze, one-shot action and bytecode exclusions\n";
}
