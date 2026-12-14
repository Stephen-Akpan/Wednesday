#include "ScenePipeline.hpp"

#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/Shader.h"
#include "wednesday/rendering/RenderSceneData.hpp"

#include <array>
#include <cstddef>
#include <iterator>
#include <string>

namespace Wesd::rendering
{
        bool create_scene_pipeline(Diligent::IRenderDevice* p_device,
                                   const Diligent::SwapChainDesc& p_swap_chain_desc,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>&
                                       r_transparent_pipeline,
                                   Diligent::RefCntAutoPtr<Diligent::IPipelineState>&
                                       r_shadow_pipeline,
                                   std::string& r_diagnostic)
        {
            constexpr char vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float2 TexCoord : ATTRIB1;
    float3 Normal : ATTRIB2;
    float4 TransformX : ATTRIB3;
    float4 TransformY : ATTRIB4;
    float4 TransformZ : ATTRIB5;
    float4 TransformW : ATTRIB6;
    float3 NormalTransformX : ATTRIB7;
    float3 NormalTransformY : ATTRIB8;
    float3 NormalTransformZ : ATTRIB9;
    float4 WorldTransformX : ATTRIB10;
    float4 WorldTransformY : ATTRIB11;
    float4 WorldTransformZ : ATTRIB12;
    float4 WorldTransformW : ATTRIB13;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float3 WorldPosition : WORLD_POSITION;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    Output.Position = float4(dot(Position, Input.TransformX),
                             dot(Position, Input.TransformY),
                             dot(Position, Input.TransformZ),
                             dot(Position, Input.TransformW));
    Output.TexCoord = Input.TexCoord;
    Output.Normal = float3(dot(Input.Normal, Input.NormalTransformX),
                           dot(Input.Normal, Input.NormalTransformY),
                           dot(Input.Normal, Input.NormalTransformZ));
    Output.WorldPosition = float3(dot(Position, Input.WorldTransformX),
                                  dot(Position, Input.WorldTransformY),
                                  dot(Position, Input.WorldTransformZ));
}
)";
            constexpr char pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
    float3 Normal : NORMAL;
    float3 WorldPosition : WORLD_POSITION;
};

struct PSOutput
{
    float4 Color : SV_TARGET;
};

Texture2DArray<float> ShadowMap;
SamplerState ShadowSampler;
Texture2D BaseColorTexture;
SamplerState BaseColorSampler;
Texture2D MetallicRoughnessTexture;
SamplerState MetallicRoughnessSampler;
Texture2D NormalTexture;
SamplerState NormalSampler;
Texture2D<float4> EnvironmentMap;
SamplerState EnvironmentSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float MetallicFactor;
    float RoughnessFactor;
    float NormalScale;
    float4 MaterialPadding;
};

struct DirectionalLight
{
    float4 Direction;
    float4 ColorIntensity;
};

cbuffer LightingConstants
{
    float4 ViewDirection;
    float4 CameraPosition;
    float4 CameraForward;
    uint DirectionalLightCount;
    uint ShadowEnabled;
    uint ShadowCascadeCount;
    float ShadowTexelSize;
    float ShadowDepthBias;
    float EnvironmentMaxMip;
    uint EnvironmentEnabled;
    uint LightingPadding;
    float4 CascadeSplitDepths;
    float4 CascadeBlendStarts;
    float4 ShadowTransformX[3];
    float4 ShadowTransformY[3];
    float4 ShadowTransformZ[3];
    float4 ShadowTransformW[3];
    DirectionalLight DirectionalLights[4];
};

float2 EnvironmentUv(float3 Direction)
{
    const float Pi = 3.14159265359;
    Direction = normalize(Direction);
    return float2(atan2(Direction.z, Direction.x) / (2.0 * Pi) + 0.5,
                  0.5 - asin(clamp(Direction.y, -1.0, 1.0)) / Pi);
}

float3 ApplyNormalMap(float3 GeometricNormal, float3 WorldPosition, float2 TexCoord)
{
    float3 PerturbedNormal = GeometricNormal;
    const float3 EncodedNormal = NormalTexture.Sample(NormalSampler, TexCoord).xyz;
    float3 TangentNormal = EncodedNormal * 2.0 - 1.0;
    TangentNormal.xy *= NormalScale;
    const float TangentNormalLengthSquared = dot(TangentNormal, TangentNormal);
    if (TangentNormalLengthSquared > 0.00000001)
    {
        TangentNormal *= rsqrt(TangentNormalLengthSquared);

        const float3 PositionDx = ddx(WorldPosition);
        const float3 PositionDy = ddy(WorldPosition);
        const float2 TexCoordDx = ddx(TexCoord);
        const float2 TexCoordDy = ddy(TexCoord);
        const float Determinant = TexCoordDx.x * TexCoordDy.y -
                                  TexCoordDx.y * TexCoordDy.x;
        if (abs(Determinant) > 0.00000001)
        {
            const float InverseDeterminant = 1.0 / Determinant;
            float3 Tangent =
                (PositionDx * TexCoordDy.y - PositionDy * TexCoordDx.y) *
                InverseDeterminant;
            float3 Bitangent =
                (PositionDy * TexCoordDx.x - PositionDx * TexCoordDy.x) *
                InverseDeterminant;
            Tangent -= GeometricNormal * dot(GeometricNormal, Tangent);
            const float TangentLengthSquared = dot(Tangent, Tangent);
            if (TangentLengthSquared > 0.00000001)
            {
                Tangent *= rsqrt(TangentLengthSquared);
                Bitangent -= GeometricNormal * dot(GeometricNormal, Bitangent);
                Bitangent -= Tangent * dot(Tangent, Bitangent);
                const float Handedness =
                    dot(cross(GeometricNormal, Tangent), Bitangent) < 0.0
                        ? -1.0
                        : 1.0;
                Bitangent = normalize(cross(GeometricNormal, Tangent)) * Handedness;
                PerturbedNormal =
                    normalize(Tangent * TangentNormal.x +
                              Bitangent * TangentNormal.y +
                              GeometricNormal * TangentNormal.z);
            }
        }
    }
    return PerturbedNormal;
}

float SampleShadowCascade(float3 WorldPosition, uint CascadeIndex)
{
    float Visibility = 1.0;
    const float4 Position = float4(WorldPosition, 1.0);
    const float4 LightPosition = float4(
        dot(Position, ShadowTransformX[CascadeIndex]),
        dot(Position, ShadowTransformY[CascadeIndex]),
        dot(Position, ShadowTransformZ[CascadeIndex]),
        dot(Position, ShadowTransformW[CascadeIndex]));
    if (abs(LightPosition.w) > 0.000001)
    {
        float3 LightNdc = LightPosition.xyz / LightPosition.w;
        if (LightNdc.x >= -1.0 && LightNdc.x <= 1.0 &&
            LightNdc.y >= -1.0 && LightNdc.y <= 1.0 &&
            LightNdc.z >= 0.0 && LightNdc.z <= 1.0)
        {
            const float2 ShadowUv =
                float2(LightNdc.x * 0.5 + 0.5, 0.5 - LightNdc.y * 0.5);
            float VisibilitySum = 0.0;
            for (int Y = -1; Y <= 1; ++Y)
            {
                for (int X = -1; X <= 1; ++X)
                {
                    const float StoredDepth = ShadowMap.SampleLevel(
                        ShadowSampler,
                        float3(ShadowUv + float2(X, Y) * ShadowTexelSize,
                               (float)CascadeIndex),
                        0);
                    VisibilitySum +=
                        LightNdc.z - ShadowDepthBias <= StoredDepth ? 1.0 : 0.0;
                }
            }
            Visibility = VisibilitySum / 9.0;
        }
    }
    return Visibility;
}

void SampleShadow(float3 WorldPosition, out float Visibility)
{
    Visibility = 1.0;
    if (ShadowCascadeCount == 0)
        return;

    const float ViewDepth = dot(WorldPosition - CameraPosition.xyz, CameraForward.xyz);
    uint CascadeIndex = 0;
    while (CascadeIndex + 1 < ShadowCascadeCount &&
           ViewDepth > CascadeSplitDepths[CascadeIndex])
        ++CascadeIndex;
    Visibility = SampleShadowCascade(WorldPosition, CascadeIndex);
    if (CascadeIndex + 1 < ShadowCascadeCount &&
        ViewDepth > CascadeBlendStarts[CascadeIndex])
    {
        const float BlendRange =
            max(CascadeSplitDepths[CascadeIndex] - CascadeBlendStarts[CascadeIndex], 0.0001);
        const float Blend = saturate(
            (ViewDepth - CascadeBlendStarts[CascadeIndex]) / BlendRange);
        const float NextVisibility =
            SampleShadowCascade(WorldPosition, CascadeIndex + 1);
        Visibility = lerp(Visibility, NextVisibility, Blend);
    }
}

void main(in PSInput Input, out PSOutput Output)
{
    float4 BaseColor = BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord) * BaseColorFactor;
    if (AlphaMode == 1 && BaseColor.a < AlphaCutoff)
        discard;

    const float Pi = 3.14159265359;
    float3 Normal = normalize(Input.Normal);
    Normal = ApplyNormalMap(Normal, Input.WorldPosition, Input.TexCoord);
    float3 View = normalize(ViewDirection.xyz);
    float4 MetallicRoughness =
        MetallicRoughnessTexture.Sample(MetallicRoughnessSampler, Input.TexCoord);
    float Metallic = saturate(MetallicFactor * MetallicRoughness.b);
    float Roughness = clamp(RoughnessFactor * MetallicRoughness.g, 0.045, 1.0);
    float3 F0 = lerp(0.04.xxx, BaseColor.rgb, Metallic);
    float3 DirectLighting = 0.0.xxx;

    for (uint LightIndex = 0; LightIndex < DirectionalLightCount; ++LightIndex)
    {
        float3 Light = normalize(-DirectionalLights[LightIndex].Direction.xyz);
        float3 HalfVector = normalize(View + Light);
        float NdotL = saturate(dot(Normal, Light));
        float NdotV = max(saturate(dot(Normal, View)), 0.001);
        float NdotH = saturate(dot(Normal, HalfVector));
        float VdotH = saturate(dot(View, HalfVector));
        float Alpha = Roughness * Roughness;
        float AlphaSquared = Alpha * Alpha;
        float Denominator = NdotH * NdotH * (AlphaSquared - 1.0) + 1.0;
        float Distribution = AlphaSquared /
            max(Pi * Denominator * Denominator, 0.000001);
        float GeometryK = (Roughness + 1.0) * (Roughness + 1.0) / 8.0;
        float GeometryView = NdotV / max(NdotV * (1.0 - GeometryK) + GeometryK, 0.000001);
        float GeometryLight = NdotL /
            max(NdotL * (1.0 - GeometryK) + GeometryK, 0.000001);
        float3 Fresnel = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
        float3 Specular = Distribution * GeometryView * GeometryLight * Fresnel /
            max(4.0 * NdotV * NdotL, 0.0001);
        float3 DiffuseWeight = (1.0 - Fresnel) * (1.0 - Metallic);
        float3 Radiance = DirectionalLights[LightIndex].ColorIntensity.rgb *
            DirectionalLights[LightIndex].ColorIntensity.a;
        float Shadow = 1.0;
        if (ShadowEnabled != 0 && DirectionalLights[LightIndex].Direction.w > 0.5)
            SampleShadow(Input.WorldPosition, Shadow);
        DirectLighting +=
            (DiffuseWeight * BaseColor.rgb / Pi + Specular) * Radiance * NdotL * Shadow;
    }

    float3 Ambient = BaseColor.rgb * (1.0 - Metallic) * 0.025;
    float3 EnvironmentSpecular = 0.0.xxx;
    if (EnvironmentEnabled != 0)
    {
        float3 DiffuseEnvironment =
            EnvironmentMap.SampleLevel(EnvironmentSampler, EnvironmentUv(Normal),
                                       EnvironmentMaxMip).rgb;
        Ambient = DiffuseEnvironment * BaseColor.rgb * (1.0 - Metallic);
        float3 Reflection = reflect(-View, Normal);
        float3 SpecularEnvironment =
            EnvironmentMap.SampleLevel(EnvironmentSampler, EnvironmentUv(Reflection),
                                       Roughness * EnvironmentMaxMip).rgb;
        float NdotV = max(saturate(dot(Normal, View)), 0.001);
        float3 EnvironmentFresnel =
            F0 + (1.0 - F0) * pow(1.0 - NdotV, 5.0);
        EnvironmentSpecular = SpecularEnvironment * EnvironmentFresnel;
    }
    float3 LinearColor = max(DirectLighting + Ambient + EnvironmentSpecular, 0.0.xxx);
    float3 ToneMapped = LinearColor / (LinearColor + 1.0.xxx);
    Output.Color = float4(pow(ToneMapped, 1.0 / 2.2), BaseColor.a);
}
)";
            constexpr char shadow_vertex_source[] = R"(
struct VSInput
{
    float3 Position : ATTRIB0;
    float2 TexCoord : ATTRIB1;
    float4 WorldTransformX : ATTRIB10;
    float4 WorldTransformY : ATTRIB11;
    float4 WorldTransformZ : ATTRIB12;
    float4 WorldTransformW : ATTRIB13;
};

struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

cbuffer ShadowConstants
{
    float4 ShadowTransformX;
    float4 ShadowTransformY;
    float4 ShadowTransformZ;
    float4 ShadowTransformW;
};

void main(in VSInput Input, out PSInput Output)
{
    float4 Position = float4(Input.Position, 1.0);
    float4 WorldPosition = float4(dot(Position, Input.WorldTransformX),
                                  dot(Position, Input.WorldTransformY),
                                  dot(Position, Input.WorldTransformZ),
                                  dot(Position, Input.WorldTransformW));
    Output.Position = float4(dot(WorldPosition, ShadowTransformX),
                             dot(WorldPosition, ShadowTransformY),
                             dot(WorldPosition, ShadowTransformZ),
                             dot(WorldPosition, ShadowTransformW));
    Output.TexCoord = Input.TexCoord;
}
)";
            constexpr char shadow_pixel_source[] = R"(
struct PSInput
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEX_COORD;
};

Texture2D BaseColorTexture;
SamplerState BaseColorSampler;

cbuffer MaterialConstants
{
    float4 BaseColorFactor;
    float AlphaCutoff;
    uint AlphaMode;
    float MetallicFactor;
    float RoughnessFactor;
};

void main(in PSInput Input)
{
    if (AlphaMode == 1 &&
        BaseColorTexture.Sample(BaseColorSampler, Input.TexCoord).a * BaseColorFactor.a <
            AlphaCutoff)
        discard;
}
)";
            Diligent::RefCntAutoPtr<Diligent::IShader> vertex_shader;
            Diligent::ShaderCreateInfo shader_info;
            shader_info.SourceLanguage = Diligent::SHADER_SOURCE_LANGUAGE_HLSL;
            shader_info.Desc.UseCombinedTextureSamplers = false;
            shader_info.EntryPoint = "main";
            shader_info.Source = vertex_source;
            shader_info.Desc.Name = "Wednesday static-scene vertex shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
            p_device->CreateShader(shader_info, &vertex_shader);
            if (!vertex_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the scene vertex shader.";
                return false;
            }

            Diligent::RefCntAutoPtr<Diligent::IShader> pixel_shader;
            shader_info.Source = pixel_source;
            shader_info.Desc.Name = "Wednesday static-scene pixel shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
            p_device->CreateShader(shader_info, &pixel_shader);
            if (!pixel_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the scene pixel shader.";
                return false;
            }
            Diligent::RefCntAutoPtr<Diligent::IShader> shadow_vertex_shader;
            shader_info.Source = shadow_vertex_source;
            shader_info.Desc.Name = "Wednesday shadow vertex shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_VERTEX;
            p_device->CreateShader(shader_info, &shadow_vertex_shader);
            if (!shadow_vertex_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow vertex shader.";
                return false;
            }
            Diligent::RefCntAutoPtr<Diligent::IShader> shadow_pixel_shader;
            shader_info.Source = shadow_pixel_source;
            shader_info.Desc.Name = "Wednesday shadow alpha-mask shader";
            shader_info.Desc.ShaderType = Diligent::SHADER_TYPE_PIXEL;
            p_device->CreateShader(shader_info, &shadow_pixel_shader);
            if (!shadow_pixel_shader)
            {
                r_diagnostic = "DiligentCore failed to compile the shadow pixel shader.";
                return false;
            }

            Diligent::LayoutElement layout[] = {
                {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {1, 0, 2, Diligent::VT_FLOAT32, Diligent::False},
                {2, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {3, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {4, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {5, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {6, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {7, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {8, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {9, 1, 3, Diligent::VT_FLOAT32, Diligent::False},
                {10, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {11, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {12, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {13, 1, 4, Diligent::VT_FLOAT32, Diligent::False}};
            constexpr std::array<std::size_t, 11> instance_offsets{
                offsetof(RenderInstance, clip_transform_x),
                offsetof(RenderInstance, clip_transform_y),
                offsetof(RenderInstance, clip_transform_z),
                offsetof(RenderInstance, clip_transform_w),
                offsetof(RenderInstance, normal_transform_x),
                offsetof(RenderInstance, normal_transform_y),
                offsetof(RenderInstance, normal_transform_z),
                offsetof(RenderInstance, world_transform_x),
                offsetof(RenderInstance, world_transform_y),
                offsetof(RenderInstance, world_transform_z),
                offsetof(RenderInstance, world_transform_w)};
            for (std::size_t index = 3; index < std::size(layout); ++index)
            {
                layout[index].RelativeOffset =
                    static_cast<Diligent::Uint32>(instance_offsets[index - 3]);
                layout[index].Stride =
                    static_cast<Diligent::Uint32>(sizeof(RenderInstance));
                layout[index].Frequency = Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
                layout[index].InstanceDataStepRate = 1;
            }
            Diligent::GraphicsPipelineStateCreateInfo pipeline_info;
            pipeline_info.PSODesc.Name = "Wednesday static-scene pipeline";
            pipeline_info.GraphicsPipeline.NumRenderTargets = 1;
            pipeline_info.GraphicsPipeline.RTVFormats[0] = p_swap_chain_desc.ColorBufferFormat;
            pipeline_info.GraphicsPipeline.DSVFormat = p_swap_chain_desc.DepthBufferFormat;
            pipeline_info.GraphicsPipeline.PrimitiveTopology =
                Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            pipeline_info.GraphicsPipeline.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
            pipeline_info.GraphicsPipeline.RasterizerDesc.FillMode = Diligent::FILL_MODE_SOLID;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable = Diligent::True;
            pipeline_info.GraphicsPipeline.InputLayout.LayoutElements = layout;
            pipeline_info.GraphicsPipeline.InputLayout.NumElements =
                static_cast<Diligent::Uint32>(std::size(layout));
            pipeline_info.pVS = vertex_shader;
            pipeline_info.pPS = pixel_shader;
            pipeline_info.PSODesc.ResourceLayout.DefaultVariableType =
                Diligent::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            const Diligent::ShaderResourceVariableDesc scene_variables[] = {
                {Diligent::SHADER_TYPE_PIXEL, "ShadowMap",
                 Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC}};
            pipeline_info.PSODesc.ResourceLayout.Variables = scene_variables;
            pipeline_info.PSODesc.ResourceLayout.NumVariables =
                static_cast<Diligent::Uint32>(std::size(scene_variables));
            p_device->CreateGraphicsPipelineState(pipeline_info, &r_pipeline);
            if (!r_pipeline)
            {
                r_diagnostic = "DiligentCore failed to create the scene graphics pipeline.";
                return false;
            }

            Diligent::GraphicsPipelineStateCreateInfo transparent_pipeline_info = pipeline_info;
            transparent_pipeline_info.PSODesc.Name =
                "Wednesday transparent static-scene pipeline";
            transparent_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable =
                Diligent::False;
            auto& transparent_blend =
                transparent_pipeline_info.GraphicsPipeline.BlendDesc.RenderTargets[0];
            transparent_blend.BlendEnable = Diligent::True;
            transparent_blend.SrcBlend = Diligent::BLEND_FACTOR_SRC_ALPHA;
            transparent_blend.DestBlend = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
            transparent_blend.BlendOp = Diligent::BLEND_OPERATION_ADD;
            transparent_blend.SrcBlendAlpha = Diligent::BLEND_FACTOR_ONE;
            transparent_blend.DestBlendAlpha = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
            transparent_blend.BlendOpAlpha = Diligent::BLEND_OPERATION_ADD;
            p_device->CreateGraphicsPipelineState(transparent_pipeline_info,
                                                  &r_transparent_pipeline);
            if (!r_transparent_pipeline)
            {
                r_diagnostic =
                    "DiligentCore failed to create the transparent scene graphics pipeline.";
                return false;
            }

            Diligent::LayoutElement shadow_layout[] = {
                {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False},
                {1, 0, 2, Diligent::VT_FLOAT32, Diligent::False},
                {10, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {11, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {12, 1, 4, Diligent::VT_FLOAT32, Diligent::False},
                {13, 1, 4, Diligent::VT_FLOAT32, Diligent::False}};
            shadow_layout[0].Stride = static_cast<Diligent::Uint32>(sizeof(RenderVertex));
            shadow_layout[1].Stride = static_cast<Diligent::Uint32>(sizeof(RenderVertex));
            shadow_layout[2].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_x));
            shadow_layout[3].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_y));
            shadow_layout[4].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_z));
            shadow_layout[5].RelativeOffset =
                static_cast<Diligent::Uint32>(offsetof(RenderInstance, world_transform_w));
            for (std::size_t index = 2; index < std::size(shadow_layout); ++index)
            {
                shadow_layout[index].Stride =
                    static_cast<Diligent::Uint32>(sizeof(RenderInstance));
                shadow_layout[index].Frequency =
                    Diligent::INPUT_ELEMENT_FREQUENCY_PER_INSTANCE;
                shadow_layout[index].InstanceDataStepRate = 1;
            }
            Diligent::GraphicsPipelineStateCreateInfo shadow_pipeline_info;
            shadow_pipeline_info.PSODesc.Name = "Wednesday directional shadow pipeline";
            shadow_pipeline_info.GraphicsPipeline.NumRenderTargets = 0;
            shadow_pipeline_info.GraphicsPipeline.DSVFormat = Diligent::TEX_FORMAT_D32_FLOAT;
            shadow_pipeline_info.GraphicsPipeline.PrimitiveTopology =
                Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            shadow_pipeline_info.GraphicsPipeline.RasterizerDesc.CullMode =
                Diligent::CULL_MODE_NONE;
            shadow_pipeline_info.GraphicsPipeline.RasterizerDesc.FillMode =
                Diligent::FILL_MODE_SOLID;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthEnable =
                Diligent::True;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthWriteEnable =
                Diligent::True;
            shadow_pipeline_info.GraphicsPipeline.DepthStencilDesc.DepthFunc =
                Diligent::COMPARISON_FUNC_LESS_EQUAL;
            shadow_pipeline_info.GraphicsPipeline.InputLayout.LayoutElements = shadow_layout;
            shadow_pipeline_info.GraphicsPipeline.InputLayout.NumElements =
                static_cast<Diligent::Uint32>(std::size(shadow_layout));
            shadow_pipeline_info.pVS = shadow_vertex_shader;
            shadow_pipeline_info.pPS = shadow_pixel_shader;
            shadow_pipeline_info.PSODesc.ResourceLayout.DefaultVariableType =
                Diligent::SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
            p_device->CreateGraphicsPipelineState(shadow_pipeline_info, &r_shadow_pipeline);
            if (!r_shadow_pipeline)
            {
                r_diagnostic =
                    "DiligentCore failed to create the directional shadow pipeline.";
                return false;
            }
            return true;
        }


} // namespace Wesd::rendering
