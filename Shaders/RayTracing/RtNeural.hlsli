// Experimental RTX Neural Shading (RTXNS 1.5.0 "Simple Inferencing"): the learned Disney BRDF
// (30 -> 32 -> 32 -> 32 -> 4 FP16 MLP, ReLU, exp output) replaces the analytic BRDF of local-light
// direct lighting in the PureRtNeural variant only (preview DXC, cs_6_10, Agility 1.721.3-preview).
// Inputs NdotL, NdotV, NdotH, LdotH, roughness are frequency encoded as in rtxns::EncodeFrequency;
// the four outputs combine as in the SDK sample: diffuse, specular, Fresnel blend, clear coat.
// Weights: row-major FP16 in a ByteAddressBuffer (root SRV t0, space9), layout checked on the CPU
// against NeuralBrdfAsset (weights 0/1984/4096/6208, biases 1920/4032/6144/6464 bytes).
#include "dx/linalg.h"
ByteAddressBuffer neuralWeights : register(t0, space9);

template<uint M, uint K>
vector<half, M> NeuralLayer(uint weightOffset, uint biasOffset, vector<half, K> input)
{
    using Layer = dx::linalg::Matrix<dx::linalg::ComponentType::F16, M, K, dx::linalg::MatrixUse::A, dx::linalg::MatrixScope::Thread>;
    Layer weights = Layer::template Load<dx::linalg::MatrixLayoutEnum::RowMajor>(neuralWeights, weightOffset, K * 2);
    const vector<half, M> bias = neuralWeights.Load<vector<half, M> >(biasOffset);
    return dx::linalg::MultiplyAdd<half>(weights, dx::linalg::MakeInterpretedVector<dx::linalg::ComponentType::F16>(input), bias);
}

vector<half, 30> NeuralEncode(float parameters[5])
{
    vector<half, 30> result = (vector<half, 30>)1;
    [unroll] for (uint i = 0; i < 5; ++i)
    {
        float s, c;
        sincos(parameters[i] * 3.14159274, s, c);
        const half s1 = half(s), c1 = half(c), s2 = half(2) * s1 * c1, c2 = half(2) * c1 * c1 - half(1);
        result[i * 6 + 0] = s1;
        result[i * 6 + 1] = c1;
        result[i * 6 + 2] = s2;
        result[i * 6 + 3] = c2;
        result[i * 6 + 4] = half(2) * s2 * c2;
        result[i * 6 + 5] = half(2) * c2 * c2 - half(1);
    }
    return result;
}

float4 NeuralLobes(float ndl, float ndv, float ndh, float ldh, float roughness)
{
    float parameters[5] = { ndl, ndv, ndh, ldh, roughness };
    const vector<half, 32> a = max(NeuralLayer<32, 30>(0, 1920, NeuralEncode(parameters)), (vector<half, 32>)0);
    const vector<half, 32> b = max(NeuralLayer<32, 32>(1984, 4032, a), (vector<half, 32>)0);
    const vector<half, 32> c = max(NeuralLayer<32, 32>(4096, 6144, b), (vector<half, 32>)0);
    const vector<half, 4> d = exp(NeuralLayer<4, 32>(6208, 6464, c));
    return float4(d[0], d[1], d[2], d[3]);
}

// BRDF (without the cosine) for linear base colour, as the SDK sample's main_ps (specular 0.5).
float3 NeuralBrdf(float3 n, float3 v, float3 l, float3 color, float roughness, float metallic)
{
    const float3 h = normalize(l + v);
    const float4 o = NeuralLobes(saturate(dot(n, l)), saturate(dot(n, v)), saturate(dot(n, h)), saturate(dot(l, h)), saturate(roughness));
    const float3 specular0 = lerp(.5 * .08 * float3(1, 1, 1), color, metallic);
    return o.x * color * (1 - metallic) + o.y * lerp(specular0, float3(1, 1, 1), o.z) + o.w;
}
