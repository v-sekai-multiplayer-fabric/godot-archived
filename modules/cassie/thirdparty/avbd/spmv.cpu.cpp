#include "../slang-prelude/slang-cpp-prelude.h"

#ifdef SLANG_PRELUDE_NAMESPACE
using namespace SLANG_PRELUDE_NAMESPACE;
#endif

namespace cassie_slang_spmv {


#line 1 "../thirdparty/avbd/spmv.cpu.slang"
struct SpmvParams_0
{
    uint32_t rows_0;
};


#line 30
struct GlobalParams_0
{
    SpmvParams_0* params_0;
    StructuredBuffer<int32_t> rowPtr_0;
    StructuredBuffer<int32_t> colIdx_0;
    StructuredBuffer<float> values_0;
    StructuredBuffer<float> x_0;
    RWStructuredBuffer<float> y_0;
};


#line 30
struct KernelContext_0
{
    GlobalParams_0* globalParams_0;
};


#line 19
void _main_0(void* _S1, void* entryPointParams_0, void* globalParams_1)
{

#line 19
    ComputeThreadVaryingInput * _S2 = (slang_bit_cast<ComputeThreadVaryingInput *>(_S1));

#line 19
    KernelContext_0 kernelContext_0;

#line 19
    (&kernelContext_0)->globalParams_0 = (slang_bit_cast<GlobalParams_0*>(globalParams_1));
    uint32_t i_0 = (_S2->groupID * Vector<uint32_t, 3> (256U, 1U, 1U) + _S2->groupThreadID).x;
    if(i_0 >= ((slang_bit_cast<GlobalParams_0*>(globalParams_1))->params_0->rows_0))
    {

#line 22
        return;
    }
    uint32_t rs_0 = uint32_t((&kernelContext_0)->globalParams_0->rowPtr_0.Load(i_0));
    uint32_t _S3 = uint32_t((&kernelContext_0)->globalParams_0->rowPtr_0.Load(i_0 + 1U));

#line 25
    float s_0 = 0.0f;

#line 25
    uint32_t p_0 = rs_0;

    for(;;)
    {

#line 27
        if(p_0 < _S3)
        {
        }
        else
        {

#line 27
            break;
        }

#line 28
        float _S4 = (F32_fma(((&kernelContext_0)->globalParams_0->values_0.Load(p_0)), ((&kernelContext_0)->globalParams_0->x_0.Load(uint32_t((&kernelContext_0)->globalParams_0->colIdx_0.Load(p_0)))), (s_0)));

#line 27
        uint32_t p_1 = p_0 + 1U;

#line 27
        s_0 = _S4;

#line 27
        p_0 = p_1;

#line 27
    }


    *(&((&kernelContext_0)->globalParams_0->y_0)[i_0]) = s_0;
    return;
}

// [numthreads(256, 1, 1)]
SLANG_PRELUDE_EXPORT
void main_0_Thread(ComputeThreadVaryingInput* varyingInput, void* entryPointParams, void* globalParams)
{
    _main_0(varyingInput, entryPointParams, globalParams);
}
// [numthreads(256, 1, 1)]
SLANG_PRELUDE_EXPORT
void main_0_Group(ComputeVaryingInput* varyingInput, void* entryPointParams, void* globalParams)
{
    ComputeThreadVaryingInput threadInput = {};
    threadInput.groupID = varyingInput->startGroupID;
    for (uint32_t x = 0; x < 256; ++x)
    {
        threadInput.groupThreadID.x = x;
        _main_0(&threadInput, entryPointParams, globalParams);
    }
}
// [numthreads(256, 1, 1)]
SLANG_PRELUDE_EXPORT
void main_0(ComputeVaryingInput* varyingInput, void* entryPointParams, void* globalParams)
{
    ComputeVaryingInput vi = *varyingInput;
    ComputeVaryingInput groupVaryingInput = {};
    for (uint32_t z = vi.startGroupID.z; z < vi.endGroupID.z; ++z)
    {
        groupVaryingInput.startGroupID.z = z;
        for (uint32_t y = vi.startGroupID.y; y < vi.endGroupID.y; ++y)
        {
            groupVaryingInput.startGroupID.y = y;
            for (uint32_t x = vi.startGroupID.x; x < vi.endGroupID.x; ++x)
            {
                groupVaryingInput.startGroupID.x = x;
                main_0_Group(&groupVaryingInput, entryPointParams, globalParams);
            }
        }
    }
}
} // namespace cassie_slang_spmv
