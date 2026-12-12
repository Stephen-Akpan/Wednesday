#include "wednesday/assets/AssetPipeline.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace Wesd::assets
{
    AssetImportException::AssetImportException(AssetError p_error)
        : std::runtime_error(p_error.message), m_error(std::move(p_error))
    {
    }

    const AssetError& AssetImportException::error() const noexcept
    {
        return m_error;
    }

    namespace
    {
        std::string lowercase_ascii(std::string p_value)
        {
#ifdef _WIN32
            std::transform(p_value.begin(), p_value.end(), p_value.begin(),
                [](unsigned char p_character)
                {
                    return static_cast<char>(std::tolower(p_character));
                });
#endif
            return p_value;
        }

        AssetError cancelled_error(const std::filesystem::path& p_path)
        {
            return {
                AssetErrorCode::Cancelled,
                p_path,
                "cancel",
                "all consumers cancelled the asset request"
            };
        }

        std::optional<std::string> validate_scene(const CpuStaticScene& p_scene)
        {
            std::vector<std::size_t> parent_references(p_scene.nodes.size(), 0);
            for (std::size_t root : p_scene.root_nodes)
            {
                if (root >= p_scene.nodes.size())
                    return "scene root index is outside the node array";
                if (p_scene.nodes[root].parent_index != CpuSceneNode::no_parent)
                    return "scene root node declares a parent";
                ++parent_references[root];
            }

            for (std::size_t index = 0; index < p_scene.nodes.size(); ++index)
            {
                const CpuSceneNode& node = p_scene.nodes[index];
                if (!node.local_transform.is_finite())
                    return "node transform contains non-finite values";
                for (std::size_t child : node.children)
                {
                    if (child >= p_scene.nodes.size())
                        return "node child index is outside the node array";
                    if (p_scene.nodes[child].parent_index != index)
                        return "node child and parent indices disagree";
                    ++parent_references[child];
                }
                for (std::size_t mesh : node.meshes)
                {
                    if (mesh >= p_scene.meshes.size())
                        return "node mesh index is outside the mesh array";
                }
            }

            for (std::size_t index = 0; index < p_scene.nodes.size(); ++index)
            {
                if (parent_references[index] != 1)
                {
                    return "node hierarchy has a missing or duplicate parent reference";
                }
            }

            std::vector<bool> visited(p_scene.nodes.size(), false);
            std::vector<std::size_t> stack;
            for (auto root = p_scene.root_nodes.rbegin();
                root != p_scene.root_nodes.rend(); ++root)
            {
                stack.push_back(*root);
            }
            while (!stack.empty())
            {
                const std::size_t current = stack.back();
                stack.pop_back();
                if (visited[current])
                    return "node hierarchy contains a cycle or duplicate child";
                visited[current] = true;
                const auto& children = p_scene.nodes[current].children;
                stack.insert(stack.end(), children.begin(), children.end());
            }
            if (std::find(visited.begin(), visited.end(), false) != visited.end())
                return "node hierarchy contains a cycle or unreachable node";

            for (const CpuMesh& mesh : p_scene.meshes)
            {
                if (mesh.material_index &&
                    *mesh.material_index >= p_scene.materials.size())
                {
                    return "mesh material index is outside the material array";
                }
                if (!mesh.bounds_min.is_finite() || !mesh.bounds_max.is_finite())
                    return "mesh bounds contain non-finite values";
                if (mesh.bounds_min.x > mesh.bounds_max.x ||
                    mesh.bounds_min.y > mesh.bounds_max.y ||
                    mesh.bounds_min.z > mesh.bounds_max.z)
                {
                    return "mesh bounds are inverted";
                }
                if (mesh.indices.size() % 3 != 0)
                    return "triangle mesh index count is not divisible by three";
                for (const CpuVertex& vertex : mesh.vertices)
                {
                    if (!vertex.position.is_finite() ||
                        !vertex.normal.is_finite() ||
                        !vertex.tex_coord.is_finite())
                    {
                        return "mesh vertex contains non-finite values";
                    }
                    if (vertex.position.x < mesh.bounds_min.x ||
                        vertex.position.y < mesh.bounds_min.y ||
                        vertex.position.z < mesh.bounds_min.z ||
                        vertex.position.x > mesh.bounds_max.x ||
                        vertex.position.y > mesh.bounds_max.y ||
                        vertex.position.z > mesh.bounds_max.z)
                    {
                        return "mesh bounds do not contain all vertices";
                    }
                }
                for (std::uint32_t index : mesh.indices)
                {
                    if (index >= mesh.vertices.size())
                        return "mesh index is outside the vertex array";
                }
            }

            for (const CpuImage& image : p_scene.images)
            {
                if (image.width == 0 || image.height == 0 ||
                    image.channels == 0 || image.channels > 4)
                {
                    return "image dimensions or channel count are invalid";
                }
                const std::uint64_t pixel_count =
                    static_cast<std::uint64_t>(image.width) *
                    static_cast<std::uint64_t>(image.height);
                if (pixel_count >
                    std::numeric_limits<std::uint64_t>::max() / image.channels)
                {
                    return "decoded image byte count overflows its size representation";
                }
                const std::uint64_t required_bytes =
                    pixel_count * static_cast<std::uint64_t>(image.channels);
                if (required_bytes >
                        std::numeric_limits<std::size_t>::max() ||
                    image.pixels.size() != static_cast<std::size_t>(required_bytes))
                {
                    return "decoded image byte count does not match its dimensions";
                }
            }

            for (const CpuMaterial& material : p_scene.materials)
            {
                for (float channel : material.base_color)
                {
                    if (!std::isfinite(channel))
                        return "material base color contains non-finite values";
                }
                if (!std::isfinite(material.metallic) ||
                    !std::isfinite(material.roughness) ||
                    !std::isfinite(material.alpha_cutoff) ||
                    !std::isfinite(material.normal_scale) ||
                    material.metallic < 0.0f || material.metallic > 1.0f ||
                    material.roughness < 0.0f || material.roughness > 1.0f ||
                    material.alpha_cutoff < 0.0f || material.alpha_cutoff > 1.0f)
                {
                    return "material metallic/roughness values are invalid";
                }
                if (material.base_color_image &&
                    *material.base_color_image >= p_scene.images.size())
                {
                    return "material image index is outside the image array";
                }
                if (material.metallic_roughness_image)
                {
                    if (*material.metallic_roughness_image >= p_scene.images.size())
                        return "material metallic-roughness image index is outside the image array";
                    if (p_scene.images[*material.metallic_roughness_image].channels < 3)
                        return "material metallic-roughness image must have RGB channels";
                }
                if (material.normal_image)
                {
                    if (*material.normal_image >= p_scene.images.size())
                        return "material normal image index is outside the image array";
                    if (p_scene.images[*material.normal_image].channels < 3)
                        return "material normal image must have RGB channels";
                }
                const auto valid_sampler = [](const CpuTextureSampler& p_sampler)
                {
                    return (p_sampler.min_filter == CpuTextureFilter::Nearest ||
                            p_sampler.min_filter == CpuTextureFilter::Linear) &&
                           (p_sampler.mag_filter == CpuTextureFilter::Nearest ||
                            p_sampler.mag_filter == CpuTextureFilter::Linear) &&
                           (p_sampler.wrap_s == CpuTextureAddressMode::Repeat ||
                            p_sampler.wrap_s == CpuTextureAddressMode::MirroredRepeat ||
                            p_sampler.wrap_s == CpuTextureAddressMode::ClampToEdge) &&
                           (p_sampler.wrap_t == CpuTextureAddressMode::Repeat ||
                            p_sampler.wrap_t == CpuTextureAddressMode::MirroredRepeat ||
                            p_sampler.wrap_t == CpuTextureAddressMode::ClampToEdge);
                };
                if (!valid_sampler(material.base_color_sampler) ||
                    !valid_sampler(material.metallic_roughness_sampler) ||
                    !valid_sampler(material.normal_sampler))
                {
                    return "material texture sampler contains an invalid mode";
                }
            }
            return std::nullopt;
        }

        void set_state(
            const std::shared_ptr<detail::AssetRequestState>& p_state,
            AssetState p_new_state,
            std::optional<AssetError> p_error = std::nullopt,
            std::shared_ptr<const CpuStaticScene> p_asset = {})
        {
            std::lock_guard<std::mutex> lock(p_state->mutex);
            if (p_state->state == AssetState::Cancelled ||
                p_state->state == AssetState::Ready ||
                p_state->state == AssetState::Failed)
            {
                return;
            }
            p_state->state = p_new_state;
            p_state->error = std::move(p_error);
            p_state->asset = std::move(p_asset);
        }

        void push_completion(
            const std::shared_ptr<detail::AssetCompletionQueue>& p_queue,
            detail::AssetCompletion p_completion)
        {
            std::lock_guard<std::mutex> lock(p_queue->mutex);
            p_queue->completions.push_back(std::move(p_completion));
        }
    }

    bool ImportCancellationToken::is_cancelled() const noexcept
    {
        return m_cancelled && m_cancelled->load(std::memory_order_acquire);
    }

    ImportCancellationToken::ImportCancellationToken(
        std::shared_ptr<std::atomic_bool> p_cancelled)
        : m_cancelled(std::move(p_cancelled))
    {
    }

    AssetKey AssetKey::create(
        const std::filesystem::path& p_path,
        std::string p_importer_id,
        std::string p_options_fingerprint)
    {
        if (p_path.empty())
            throw std::invalid_argument("asset path must not be empty");
        if (p_importer_id.empty())
            throw std::invalid_argument("asset importer identifier must not be empty");

        std::error_code error;
        std::filesystem::path absolute_path = std::filesystem::absolute(p_path, error);
        if (error)
            throw std::invalid_argument("cannot resolve asset path: " + error.message());
        absolute_path = absolute_path.lexically_normal();
        return {
            absolute_path,
            lowercase_ascii(absolute_path.generic_string()),
            std::move(p_importer_id),
            std::move(p_options_fingerprint)
        };
    }

    bool AssetKey::operator==(const AssetKey& p_other) const noexcept
    {
        return normalized_path == p_other.normalized_path &&
            importer_id == p_other.importer_id &&
            options_fingerprint == p_other.options_fingerprint;
    }

    namespace detail
    {
        AssetRequestState::AssetRequestState(
            AssetKey p_key,
            std::shared_ptr<std::atomic_bool> p_cancelled)
            : key(std::move(p_key)), cancellation(std::move(p_cancelled))
        {
        }

        AssetConsumerLease::AssetConsumerLease(
            std::shared_ptr<AssetRequestState> p_state)
            : state(std::move(p_state))
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->state == AssetState::Cancelled ||
                state->cancellation->load(std::memory_order_acquire))
            {
                released.store(true, std::memory_order_release);
            }
            else
            {
                state->consumers.fetch_add(1, std::memory_order_relaxed);
            }
        }

        AssetConsumerLease::~AssetConsumerLease()
        {
            release();
        }

        void AssetConsumerLease::release() noexcept
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (released.exchange(true, std::memory_order_acq_rel))
                return;
            const std::size_t previous =
                state->consumers.fetch_sub(1, std::memory_order_acq_rel);
            if (previous != 1)
                return;

            if (state->state == AssetState::Queued ||
                state->state == AssetState::Loading ||
                state->state == AssetState::AwaitingPublication)
            {
                state->cancellation->store(true, std::memory_order_release);
            }
        }

        std::size_t AssetKeyHash::operator()(const AssetKey& p_key) const noexcept
        {
            std::size_t value = std::hash<std::string>{}(p_key.normalized_path);
            const auto combine = [&value](const std::string& p_component)
            {
                const std::size_t hash = std::hash<std::string>{}(p_component);
                value ^= hash + static_cast<std::size_t>(0x9E3779B9) +
                    (value << 6) + (value >> 2);
            };
            combine(p_key.importer_id);
            combine(p_key.options_fingerprint);
            return value;
        }
    }

    template <class T>
    AssetHandle<T>::AssetHandle(
        std::shared_ptr<detail::AssetConsumerLease> p_lease)
        : m_lease(std::move(p_lease))
    {
    }

    template <class T>
    AssetState AssetHandle<T>::state() const
    {
        if (!m_lease)
            return AssetState::Cancelled;
        std::lock_guard<std::mutex> lock(m_lease->state->mutex);
        if (m_lease->released.load(std::memory_order_acquire) &&
            (m_lease->state->state == AssetState::Queued ||
                m_lease->state->state == AssetState::Loading ||
                m_lease->state->state == AssetState::AwaitingPublication))
        {
            return AssetState::Cancelled;
        }
        return m_lease->state->state;
    }

    template <class T>
    std::optional<AssetError> AssetHandle<T>::error() const
    {
        if (!m_lease)
            return AssetError{
                AssetErrorCode::InvalidRequest, {}, "request", "asset handle is empty"
            };
        std::lock_guard<std::mutex> lock(m_lease->state->mutex);
        if (m_lease->released.load(std::memory_order_acquire) &&
            (m_lease->state->state == AssetState::Queued ||
                m_lease->state->state == AssetState::Loading ||
                m_lease->state->state == AssetState::AwaitingPublication))
        {
            return cancelled_error(m_lease->state->key.source_path);
        }
        return m_lease->state->error;
    }

    template <class T>
    std::shared_ptr<const T> AssetHandle<T>::get() const
    {
        if (!is_valid())
            throw std::logic_error("asset handle is empty");
        std::lock_guard<std::mutex> lock(m_lease->state->mutex);
        if (m_lease->state->state != AssetState::Ready ||
            !m_lease->state->asset)
        {
            if (m_lease->state->error)
                throw std::runtime_error(m_lease->state->error->message);
            throw std::logic_error("asset is not ready for access");
        }
        return std::static_pointer_cast<const T>(m_lease->state->asset);
    }

    template <class T>
    void AssetHandle<T>::cancel() noexcept
    {
        if (m_lease)
            m_lease->release();
    }

    template <class T>
    bool AssetHandle<T>::is_valid() const noexcept
    {
        return static_cast<bool>(m_lease) &&
            !m_lease->released.load(std::memory_order_acquire);
    }

    template class AssetHandle<StaticSceneAsset>;

    AssetPipeline::AssetPipeline(
        WorkerPool& p_workers,
        std::shared_ptr<StaticSceneImporter> p_importer,
        std::size_t p_max_in_flight)
        : m_owner_thread(std::this_thread::get_id()),
          m_workers(p_workers),
          m_importer(std::move(p_importer)),
          m_completions(std::make_shared<detail::AssetCompletionQueue>()),
          m_max_in_flight(p_max_in_flight)
    {
        if (!m_importer)
            throw std::invalid_argument("asset pipeline requires an importer");
        if (m_max_in_flight == 0)
            throw std::invalid_argument("asset pipeline capacity must be positive");
        m_jobs.reserve(m_max_in_flight);
    }

    AssetPipeline::~AssetPipeline()
    {
        shutdown_impl();
    }

    StaticSceneHandle AssetPipeline::request_static_scene(
        const std::filesystem::path& p_path,
        std::string p_options_fingerprint)
    {
        verify_owner_thread();
        if (!m_stopping && !m_shutdown)
            pump_completions();

        if (m_stopping || m_shutdown)
        {
            AssetKey invalid_key{
                p_path, p_path.generic_string(), "unknown", p_options_fingerprint
            };
            return make_failed_handle(invalid_key, {
                AssetErrorCode::WorkerPoolStopped, p_path, "request",
                "asset pipeline is shutting down"
            });
        }

        std::string importer_id;
        try
        {
            importer_id = m_importer->identifier();
        }
        catch (const AssetImportException& exception)
        {
            AssetKey invalid_key{ p_path, p_path.generic_string(), "unknown", {} };
            return make_failed_handle(invalid_key, exception.error());
        }
        catch (const std::exception& exception)
        {
            AssetKey invalid_key{ p_path, p_path.generic_string(), "unknown", {} };
            return make_failed_handle(invalid_key, {
                AssetErrorCode::InvalidRequest, p_path, "identify-importer",
                exception.what()
            });
        }
        catch (...)
        {
            AssetKey invalid_key{ p_path, p_path.generic_string(), "unknown", {} };
            return make_failed_handle(invalid_key, {
                AssetErrorCode::InvalidRequest, p_path, "identify-importer",
                "importer identifier failed with a non-standard exception"
            });
        }

        AssetKey key;
        try
        {
            key = AssetKey::create(
                p_path, std::move(importer_id), std::move(p_options_fingerprint));
        }
        catch (const AssetImportException& exception)
        {
            AssetKey invalid_key{ p_path, p_path.generic_string(), "unknown", {} };
            return make_failed_handle(invalid_key, exception.error());
        }
        catch (const std::exception& exception)
        {
            AssetKey invalid_key{ p_path, p_path.generic_string(), "unknown", {} };
            return make_failed_handle(invalid_key, {
                AssetErrorCode::InvalidRequest, p_path, "canonicalize-path",
                exception.what()
            });
        }

        {
            const auto cached = m_cache.find(key);
            if (cached != m_cache.end())
            {
                if (auto state = cached->second.lock())
                {
                    auto lease =
                        std::make_shared<detail::AssetConsumerLease>(state);
                    if (lease->released.load(std::memory_order_acquire) == false)
                        return StaticSceneHandle(std::move(lease));
                }
            }
        }

        auto cancellation = std::make_shared<std::atomic_bool>(false);
        auto state = std::make_shared<detail::AssetRequestState>(key, cancellation);
        auto lease = std::make_shared<detail::AssetConsumerLease>(state);
        m_cache.insert_or_assign(key, state);

        if (m_jobs.size() >= m_max_in_flight)
        {
            set_failure(state, {
                AssetErrorCode::QueueFull, key.source_path, "admission",
                "asset pipeline in-flight capacity is full"
            });
            return StaticSceneHandle(std::move(lease));
        }

        const auto importer = m_importer;
        const auto completion_queue = m_completions;
        TaskSubmission<void> submission;
        try
        {
            submission = m_workers.try_submit(
                [state, importer, completion_queue, key, cancellation]()
                {
                    detail::AssetCompletion completion;
                    completion.state = state;
                    ImportCancellationToken token(cancellation);

                    if (token.is_cancelled())
                    {
                        completion.error = cancelled_error(key.source_path);
                        push_completion(completion_queue, std::move(completion));
                        return;
                    }

                    set_state(state, AssetState::Loading);
                    try
                    {
                        CpuStaticScene result = importer->import(key, token);
                        if (token.is_cancelled())
                        {
                            completion.error = cancelled_error(key.source_path);
                        }
                        else if (const auto validation_error = validate_scene(result))
                        {
                            completion.error = AssetError{
                                AssetErrorCode::InvalidAsset,
                                key.source_path,
                                "validate",
                                *validation_error
                            };
                        }
                        else
                        {
                            completion.asset =
                                std::make_shared<const CpuStaticScene>(std::move(result));
                        }
                    }
                    catch (const AssetImportException& exception)
                    {
                        completion.error = exception.error();
                    }
                    catch (const std::exception& exception)
                    {
                        if (token.is_cancelled())
                            completion.error = cancelled_error(key.source_path);
                        else
                            completion.error = AssetError{
                                AssetErrorCode::ImportFailed,
                                key.source_path,
                                "import",
                                exception.what()
                            };
                    }
                    catch (...)
                    {
                        completion.error = AssetError{
                            token.is_cancelled()
                                ? AssetErrorCode::Cancelled
                                : AssetErrorCode::ImportFailed,
                            key.source_path,
                            "import",
                            token.is_cancelled()
                                ? "all consumers cancelled the asset request"
                                : "importer failed with a non-standard exception"
                        };
                    }

                    set_state(state, AssetState::AwaitingPublication);
                    push_completion(completion_queue, std::move(completion));
                });
        }
        catch (const std::exception& exception)
        {
            set_failure(state, {
                AssetErrorCode::ImportFailed, key.source_path, "submit",
                exception.what()
            });
            return StaticSceneHandle(std::move(lease));
        }

        if (!submission)
        {
            const AssetErrorCode code =
                submission.error == TaskSubmissionError::QueueFull
                    ? AssetErrorCode::QueueFull
                    : AssetErrorCode::WorkerPoolStopped;
            set_failure(state, {
                code, key.source_path, "submit",
                code == AssetErrorCode::QueueFull
                    ? "worker task queue is full"
                    : "worker pool is stopped"
            });
            return StaticSceneHandle(std::move(lease));
        }

        m_jobs.push_back({ std::move(*submission.future), state });
        return StaticSceneHandle(std::move(lease));
    }

    std::size_t AssetPipeline::pump_completions()
    {
        verify_owner_thread();
        std::vector<detail::AssetCompletion> completions;
        {
            std::lock_guard<std::mutex> lock(m_completions->mutex);
            completions.swap(m_completions->completions);
        }

        std::size_t published = 0;
        for (detail::AssetCompletion& completion : completions)
        {
            const auto& state = completion.state;
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->state == AssetState::Cancelled ||
                state->cancellation->load(std::memory_order_acquire) ||
                state->consumers.load(std::memory_order_acquire) == 0)
            {
                state->state = AssetState::Cancelled;
                state->error = cancelled_error(state->key.source_path);
                state->asset.reset();
            }
            else if (completion.error)
            {
                state->state = completion.error->code == AssetErrorCode::Cancelled
                    ? AssetState::Cancelled
                    : AssetState::Failed;
                state->error = std::move(completion.error);
                state->asset.reset();
            }
            else if (completion.asset)
            {
                state->state = AssetState::Ready;
                state->error.reset();
                state->asset = std::move(completion.asset);
                ++published;
            }
            else
            {
                state->state = AssetState::Failed;
                state->error = AssetError{
                    AssetErrorCode::InvalidAsset,
                    state->key.source_path,
                    "publish",
                    "importer returned neither a complete asset nor an error"
                };
                state->asset.reset();
            }
        }

        for (auto job = m_jobs.begin(); job != m_jobs.end();)
        {
            if (job->future.wait_for(std::chrono::seconds(0)) !=
                std::future_status::ready)
            {
                ++job;
                continue;
            }
            try
            {
                job->future.get();
            }
            catch (const std::exception& exception)
            {
                set_failure(job->state, {
                    AssetErrorCode::ImportFailed,
                    job->state->key.source_path,
                    "worker",
                    exception.what()
                });
            }
            catch (...)
            {
                set_failure(job->state, {
                    AssetErrorCode::ImportFailed,
                    job->state->key.source_path,
                    "worker",
                    "worker failed with a non-standard exception"
                });
            }
            job = m_jobs.erase(job);
        }
        return published;
    }

    void AssetPipeline::shutdown()
    {
        verify_owner_thread();
        shutdown_impl();
    }

    std::size_t AssetPipeline::in_flight_count() const
    {
        verify_owner_thread();
        return m_jobs.size();
    }

    void AssetPipeline::verify_owner_thread() const
    {
        if (std::this_thread::get_id() != m_owner_thread)
            throw std::logic_error("asset pipeline access must occur on its owning thread");
    }

    void AssetPipeline::shutdown_impl()
    {
        if (m_shutdown)
            return;
        m_stopping = true;
        for (Job& job : m_jobs)
        {
            job.state->cancellation->store(true, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(job.state->mutex);
                if (job.state->state == AssetState::Queued ||
                    job.state->state == AssetState::Loading ||
                    job.state->state == AssetState::AwaitingPublication)
                {
                    job.state->state = AssetState::Cancelled;
                    job.state->error = cancelled_error(job.state->key.source_path);
                    job.state->asset.reset();
                }
            }
        }
        for (Job& job : m_jobs)
        {
            job.future.wait();
            try
            {
                job.future.get();
            }
            catch (const std::exception& exception)
            {
                set_failure(job.state, {
                    AssetErrorCode::ImportFailed,
                    job.state->key.source_path,
                    "shutdown",
                    exception.what()
                });
            }
            catch (...)
            {
                set_failure(job.state, {
                    AssetErrorCode::ImportFailed,
                    job.state->key.source_path,
                    "shutdown",
                    "worker failed with a non-standard exception during shutdown"
                });
            }
        }
        {
            std::lock_guard<std::mutex> lock(m_completions->mutex);
            m_completions->completions.clear();
        }
        for (auto& entry : m_cache)
        {
            if (auto state = entry.second.lock())
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (state->state == AssetState::Queued ||
                    state->state == AssetState::Loading ||
                    state->state == AssetState::AwaitingPublication)
                {
                    state->state = AssetState::Cancelled;
                    state->error = cancelled_error(state->key.source_path);
                    state->asset.reset();
                }
            }
        }
        m_jobs.clear();
        m_cache.clear();
        m_shutdown = true;
    }

    StaticSceneHandle AssetPipeline::make_failed_handle(
        const AssetKey& p_key,
        AssetError p_error)
    {
        auto cancellation = std::make_shared<std::atomic_bool>(false);
        auto state = std::make_shared<detail::AssetRequestState>(p_key, cancellation);
        state->state = p_error.code == AssetErrorCode::Cancelled
            ? AssetState::Cancelled
            : AssetState::Failed;
        state->error = std::move(p_error);
        return StaticSceneHandle(
            std::make_shared<detail::AssetConsumerLease>(std::move(state)));
    }

    void AssetPipeline::set_failure(
        const std::shared_ptr<detail::AssetRequestState>& p_state,
        AssetError p_error)
    {
        std::lock_guard<std::mutex> lock(p_state->mutex);
        if (p_state->state == AssetState::Ready ||
            p_state->state == AssetState::Cancelled)
        {
            return;
        }
        p_state->state = AssetState::Failed;
        p_state->error = std::move(p_error);
        p_state->asset.reset();
    }
}
