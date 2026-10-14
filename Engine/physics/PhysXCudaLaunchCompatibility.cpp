// PhysX registers fatbins itself and launches through the CUDA driver API.
// CUDA 13.2 adds runtime host-stub references that PhysX does not use.
// Reject an unexpected host-stub launch instead of silently doing no work.
#include <cuda_runtime.h>
#include <foundation/PxFoundation.h>
#include <foundation/PxErrorCallback.h>
#if CUDART_VERSION >= 13020
static cudaError_t UnsupportedLaunch(){
 PxGetFoundation().getErrorCallback().reportError(physx::PxErrorCode::eINVALID_OPERATION,"Unexpected CUDA runtime host-stub launch in PhysX; the driver kernel path is required.",__FILE__,__LINE__);
 return cudaErrorNotSupported;
}
extern "C" cudaError_t CUDARTAPI __cudaGetKernel(cudaKernel_t* kernel,const void*){if(kernel)*kernel=nullptr;return UnsupportedLaunch();}
extern "C" cudaError_t CUDARTAPI __cudaLaunchKernel(cudaKernel_t,dim3,dim3,void**,size_t,cudaStream_t){return UnsupportedLaunch();}
extern "C" cudaError_t CUDARTAPI __cudaLaunchKernel_ptsz(cudaKernel_t,dim3,dim3,void**,size_t,cudaStream_t){return UnsupportedLaunch();}
#endif
