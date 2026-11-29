#pragma once
#include <cstddef>
#include <vector>
#include <cstdint>
static inline bool repaint_input_exact(const std::vector<uint8_t>& c,const int* seq,size_t n) {
 if(c.size()!=n)return false;
 for(size_t i=0;i<n;++i)if(seq[i]>=0&&c[i]!=seq[i])return false;
 return true;
}
static inline bool repaint_input_run_shape(const std::vector<uint8_t>& c) {
 static constexpr int a[]={42,180,-1,-1,182,-1,-1,42,182,-1,-1,184,-1,-1,153,0,10,42,184,-1,-1,182,-1,-1,184,-1,-1,153,255,229,42,184,-1,-1,182,-1,-1,167,255,219};
 return repaint_input_exact(c,a,sizeof(a)/sizeof(*a));
}
static inline bool repaint_input_flag_shape(const std::vector<uint8_t>& c) {
 static constexpr int a[]={178,-1,-1,59,178,-1,-1,153,0,5,4,59,3,179,-1,-1,26,172};
 return repaint_input_exact(c,a,sizeof(a)/sizeof(*a))&&c[1]==c[5]&&c[2]==c[6]&&c[1]==c[14]&&c[2]==c[15];
}
static inline bool repaint_input_guard_shape(const std::vector<uint8_t>& c) {
 return c.size()==42&&c[0]==42&&c[1]==180&&c[4]==154&&c[5]==0&&c[6]==37&&c[41]==177;
}
