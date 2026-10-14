#ifndef E999_PT_MOTION_KEY
#define E999_PT_MOTION_KEY
#ifdef __cplusplus
#include <cstdint>
namespace e999::ptmotion {
using uint=std::uint32_t;
#endif
// Inverse of the pinned RTXDI integer hash. This identifies a path's original
// pixel from its replay seed without copying metadata during reservoir merges.
inline uint PtUndoRightXor(uint value,uint shift){uint result=value;for(uint bit=shift;bit<32;bit+=shift)result^=value>>bit;return result;}
inline uint PtInverseJenkins(uint value){
 value=PtUndoRightXor(value^0xb55a4f09u,16);
 value=(value-0xfd7046c5u)*0x38e38e39u;
 uint encoded=value;value=encoded-0xd3a2646cu;
 for(uint i=0;i<4;++i)value=(encoded^(value<<9))-0xd3a2646cu;
 value=(value-0x165667b1u)*0x3e0f83e1u;
 value=PtUndoRightXor(value^0xc761c23cu,19);
 return (value-0x7ed55d16u)*0x00fff001u;
}
inline uint PtOriginalMorton(uint seed,uint frame,uint pass){return PtInverseJenkins(seed-frame-pass*31u);}
#ifdef __cplusplus
}
#endif
#endif
