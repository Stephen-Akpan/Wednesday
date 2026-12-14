#pragma once

#include "Common/interface/RefCntAutoPtr.hpp"
#include "Graphics/GraphicsEngine/interface/PipelineState.h"
#include "Graphics/GraphicsEngine/interface/RenderDevice.h"
#include "Graphics/GraphicsEngine/interface/SwapChain.h"

#include <string>

namespace Wesd::rendering
{
    bool create_scene_pipeline(
        Diligent::IRenderDevice* p_device,
        const Diligent::SwapChainDesc& p_swap_chain_desc,
        Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_pipeline,
        Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_transparent_pipeline,
        Diligent::RefCntAutoPtr<Diligent::IPipelineState>& r_shadow_pipeline,
        std::string& r_diagnostic);
} // namespace Wesd::rendering
