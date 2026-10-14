#include "Shaders/RayTracing/PtMotionKey.hlsli"
#include <iostream>
#include <stdexcept>
using e999::ptmotion::uint;
// Reference equations from the pinned RTXDI Utils/Math.hlsli.
static uint Hash(uint a){a=a*4097u+0x7ed55d16u;a=(a^0xc761c23cu)^(a>>19);a=a*33u+0x165667b1u;a=(a+0xd3a2646cu)^(a<<9);a=a*9u+0xfd7046c5u;return(a^0xb55a4f09u)^(a>>16);}
int main(){try{uint value=0x9e3779b9u;for(uint i=0;i<1000000;++i){value=value*1664525u+1013904223u;uint frame=i%16777216u,seed=Hash(value)+frame+22u*31u;if(e999::ptmotion::PtOriginalMorton(seed,frame,22)!=value)throw std::runtime_error("PT seed-to-pixel inverse failed");}for(uint value:{0u,1u,0xffffffffu,0x80000000u,0x7fffffffu}){if(e999::ptmotion::PtInverseJenkins(Hash(value))!=value)throw std::runtime_error("PT key boundary failed");for(uint frame:{0u,1u,0xffffffu}){uint seed=Hash(value)+frame+22u*31u;if(e999::ptmotion::PtOriginalMorton(seed,frame,22)!=value)throw std::runtime_error("PT replay key failed at frame wrap boundary");}}std::cout<<"PT canonical replay key: one million pass-22 round trips and integer/frame boundaries passed.\n";return 0;}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
