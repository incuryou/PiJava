#pragma once
// Java float bytecodes round each operation. Preserve those boundaries on
// AArch64 and other FMA targets without changing whole-program compiler flags
// or forcing stack store/reload spills via volatile.
namespace m3g_float {
inline float strict_f32(float v) {
#if defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
    asm("" : "+w"(v));
    return v;
#elif (defined(__x86_64__) || defined(__SSE2__)) && (defined(__GNUC__) || defined(__clang__))
    asm("" : "+x"(v));
    return v;
#else
    volatile float value = v;
    return value;
#endif
}
inline float add(float a,float b){return strict_f32(a+b);}
inline float sub(float a,float b){return strict_f32(a-b);}
inline float mul(float a,float b){return strict_f32(a*b);}
inline float div(float a,float b){return strict_f32(a/b);}
inline float dot4(float a,float x,float b,float y,float c,float z,float d,float w){
    return add(add(add(mul(a,x),mul(b,y)),mul(c,z)),mul(d,w));
}
}
