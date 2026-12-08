#pragma once

#include "wednesday/assets/AssetPipeline.hpp"

namespace Wesd::assets
{
    class GltfStaticSceneImporter final : public StaticSceneImporter
    {
    public:
        std::string identifier() const override;
        CpuStaticScene import(
            const AssetKey& p_key,
            const ImportCancellationToken& p_cancellation) override;
    };
}
