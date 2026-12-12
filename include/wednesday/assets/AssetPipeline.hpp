#pragma once

#include "wednesday/core/WorkerPool.hpp"
#include "wednesday/math/Transform3D.hpp"
#include "wednesday/math/Vector2.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Wesd::assets
{
    enum class AssetState
    {
        Queued,
        Loading,
        AwaitingPublication,
        Ready,
        Failed,
        Cancelled
    };

    enum class AssetErrorCode
    {
        InvalidRequest,
        UnsupportedFormat,
        UnsupportedFeature,
        ReadFailed,
        MalformedAsset,
        ResourceLimit,
        QueueFull,
        WorkerPoolStopped,
        ImportFailed,
        InvalidAsset,
        Cancelled
    };

    struct AssetError
    {
        AssetErrorCode code = AssetErrorCode::ImportFailed;
        std::filesystem::path source_path;
        std::string stage;
        std::string message;
    };

    class AssetImportException final : public std::runtime_error
    {
    public:
        explicit AssetImportException(AssetError p_error);
        const AssetError& error() const noexcept;

    private:
        AssetError m_error;
    };

    struct CpuVertex
    {
        math::Vector3 position;
        math::Vector3 normal;
        math::Vector2 tex_coord;
    };

    struct CpuMesh
    {
        std::string name;
        std::vector<CpuVertex> vertices;
        std::vector<std::uint32_t> indices;
        math::Vector3 bounds_min;
        math::Vector3 bounds_max;
        std::optional<std::size_t> material_index;
    };

    enum class CpuTextureFilter
    {
        Nearest,
        Linear
    };

    enum class CpuTextureAddressMode
    {
        Repeat,
        MirroredRepeat,
        ClampToEdge
    };

    struct CpuTextureSampler
    {
        CpuTextureFilter min_filter = CpuTextureFilter::Linear;
        CpuTextureFilter mag_filter = CpuTextureFilter::Linear;
        CpuTextureAddressMode wrap_s = CpuTextureAddressMode::Repeat;
        CpuTextureAddressMode wrap_t = CpuTextureAddressMode::Repeat;
    };

    struct CpuMaterial
    {
        enum class AlphaMode
        {
            Opaque,
            Mask,
            Blend
        };

        std::string name;
        std::array<float, 4> base_color{ 1.0f, 1.0f, 1.0f, 1.0f };
        float metallic = 1.0f;
        float roughness = 1.0f;
        std::optional<std::size_t> base_color_image;
        std::optional<std::size_t> metallic_roughness_image;
        std::optional<std::size_t> normal_image;
        AlphaMode alpha_mode = AlphaMode::Opaque;
        float alpha_cutoff = 0.5f;
        float normal_scale = 1.0f;
        bool double_sided = false;
        CpuTextureSampler base_color_sampler;
        CpuTextureSampler metallic_roughness_sampler;
        CpuTextureSampler normal_sampler;
    };

    struct CpuImage
    {
        std::string name;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t channels = 0;
        std::vector<std::uint8_t> pixels;
    };

    struct CpuSceneNode
    {
        static constexpr std::size_t no_parent = static_cast<std::size_t>(-1);

        std::string name;
        math::Transform3D local_transform;
        std::size_t parent_index = no_parent;
        std::vector<std::size_t> children;
        std::vector<std::size_t> meshes;
    };

    struct CpuStaticScene
    {
        std::uint64_t source_bytes = 0;
        std::vector<std::string> warnings;
        std::vector<CpuSceneNode> nodes;
        std::vector<std::size_t> root_nodes;
        std::vector<CpuMesh> meshes;
        std::vector<CpuMaterial> materials;
        std::vector<CpuImage> images;
    };

    using StaticSceneAsset = CpuStaticScene;

    class ImportCancellationToken
    {
    public:
        bool is_cancelled() const noexcept;

    private:
        friend class AssetPipeline;
        explicit ImportCancellationToken(std::shared_ptr<std::atomic_bool> p_cancelled);

        std::shared_ptr<std::atomic_bool> m_cancelled;
    };

    struct AssetKey
    {
        std::filesystem::path source_path;
        std::string normalized_path;
        std::string importer_id;
        std::string options_fingerprint;

        static AssetKey create(
            const std::filesystem::path& p_path,
            std::string p_importer_id,
            std::string p_options_fingerprint);

        bool operator==(const AssetKey& p_other) const noexcept;
    };

    class StaticSceneImporter
    {
    public:
        virtual ~StaticSceneImporter() = default;
        virtual std::string identifier() const = 0;
        virtual CpuStaticScene import(
            const AssetKey& p_key,
            const ImportCancellationToken& p_cancellation) = 0;
    };

    namespace detail
    {
        struct AssetRequestState
        {
            explicit AssetRequestState(
                AssetKey p_key,
                std::shared_ptr<std::atomic_bool> p_cancelled);

            AssetKey key;
            mutable std::mutex mutex;
            AssetState state = AssetState::Queued;
            std::optional<AssetError> error;
            std::shared_ptr<const CpuStaticScene> asset;
            std::shared_ptr<std::atomic_bool> cancellation;
            std::atomic<std::size_t> consumers{ 0 };
        };

        struct AssetConsumerLease
        {
            explicit AssetConsumerLease(std::shared_ptr<AssetRequestState> p_state);
            ~AssetConsumerLease();

            AssetConsumerLease(const AssetConsumerLease&) = delete;
            AssetConsumerLease& operator=(const AssetConsumerLease&) = delete;

            void release() noexcept;

            std::shared_ptr<AssetRequestState> state;
            std::atomic_bool released{ false };
        };

        struct AssetCompletion
        {
            std::shared_ptr<AssetRequestState> state;
            std::shared_ptr<const CpuStaticScene> asset;
            std::optional<AssetError> error;
        };

        struct AssetCompletionQueue
        {
            std::mutex mutex;
            std::vector<AssetCompletion> completions;
        };

        struct AssetKeyHash
        {
            std::size_t operator()(const AssetKey& p_key) const noexcept;
        };
    }

    template <class T>
    class AssetHandle
    {
    public:
        AssetHandle() = default;

        AssetState state() const;
        std::optional<AssetError> error() const;
        std::shared_ptr<const T> get() const;
        void cancel() noexcept;
        bool is_valid() const noexcept;

    private:
        friend class AssetPipeline;
        explicit AssetHandle(std::shared_ptr<detail::AssetConsumerLease> p_lease);

        std::shared_ptr<detail::AssetConsumerLease> m_lease;
    };

    using StaticSceneHandle = AssetHandle<StaticSceneAsset>;

    class AssetPipeline
    {
    public:
        AssetPipeline(
            WorkerPool& p_workers,
            std::shared_ptr<StaticSceneImporter> p_importer,
            std::size_t p_max_in_flight);
        ~AssetPipeline();

        AssetPipeline(const AssetPipeline&) = delete;
        AssetPipeline& operator=(const AssetPipeline&) = delete;

        StaticSceneHandle request_static_scene(
            const std::filesystem::path& p_path,
            std::string p_options_fingerprint = {});
        std::size_t pump_completions();
        void shutdown();
        std::size_t in_flight_count() const;

    private:
        struct Job
        {
            std::future<void> future;
            std::shared_ptr<detail::AssetRequestState> state;
        };

        void verify_owner_thread() const;
        void shutdown_impl();
        StaticSceneHandle make_failed_handle(const AssetKey& p_key, AssetError p_error);
        void set_failure(
            const std::shared_ptr<detail::AssetRequestState>& p_state,
            AssetError p_error);

        const std::thread::id m_owner_thread;
        WorkerPool& m_workers;
        std::shared_ptr<StaticSceneImporter> m_importer;
        std::shared_ptr<detail::AssetCompletionQueue> m_completions;
        const std::size_t m_max_in_flight;
        std::unordered_map<
            AssetKey,
            std::weak_ptr<detail::AssetRequestState>,
            detail::AssetKeyHash> m_cache;
        std::vector<Job> m_jobs;
        bool m_stopping = false;
        bool m_shutdown = false;
    };
}
