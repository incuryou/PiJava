#ifndef J2ME_INTERPRETER_GC_STATE_H
#define J2ME_INTERPRETER_GC_STATE_H
#include <cstddef>
#include <cstdint>
#include <vector>

// Host-only allocation provenance, never serialized. It is separate from Obj
// so cloning Java objects cannot copy an allocation's identity or grow hot Obj.
struct InterpreterGcState {
    uint64_t epoch=0,serial=0,fence=0,fence_epoch=0;
    bool run_active=false,collecting_inside=false,outer_due=false;
    std::vector<uint64_t> birth;
    void sync(uint64_t current,size_t slots) {
        if(epoch!=current){epoch=current;serial=0;birth.assign(slots,0);}
        else if(birth.size()<slots)birth.resize(slots,0);
    }
    void allocated(size_t ref,uint64_t current,size_t slots) {
        sync(current,slots);
        if(serial!=UINT64_MAX)++serial; // saturation is conservative, never wraps
        birth[ref]=serial;
    }
    void enter(uint64_t current,size_t slots) {
        sync(current,slots);fence=serial;fence_epoch=current;run_active=true;
    }
    void leave(){run_active=false;collecting_inside=false;}
    bool predates(size_t ref) const {return ref>=birth.size()||birth[ref]<=fence;}
};
#endif
