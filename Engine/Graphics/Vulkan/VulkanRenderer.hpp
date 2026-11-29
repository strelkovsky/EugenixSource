#pragma once
#include "Graphics/ImGuiRenderer.hpp"
#include "Graphics/IRenderer.hpp"
#include "Graphics/Scene.hpp"
#include "VulkanBackend.hpp"
#include <chrono>
#include <string>
#include <vector>
namespace Eugenix
{
    class SDLPlatform;
    class IInputSystem;
    class DebugConsole;
    class ImGuiTools;
    struct InputFrame;

    class VulkanRenderer final : public IRenderer
    {
    public:
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void RenderFrame() override;
        void WaitIdle() override;
        void ReplaceSceneAssets(const SceneAssets& assets) override;

    private:
        struct ObjectResources
        {
            std::unique_ptr<RHI::Buffer> uniforms;
            std::unique_ptr<RHI::BindingSet> bindings;
            std::unique_ptr<RHI::Buffer> deformedVertices;
        };

        struct RenderTargets
        {
            std::unique_ptr<RHI::Texture> depth;
            std::unique_ptr<RHI::Texture> ambientRaw;
            std::unique_ptr<RHI::Texture> ambientVisibility;
            std::unique_ptr<RHI::Texture> reflectionSource;
            std::unique_ptr<RHI::Texture> reflectionSurface;
            std::unique_ptr<RHI::Texture> reflectionSpecular;
            std::unique_ptr<RHI::Texture> sceneColor;
            std::unique_ptr<RHI::Texture> bloom;
            std::unique_ptr<RHI::Texture> bloomScratch;
            std::unique_ptr<RHI::BindingSet> sceneInput;
            std::unique_ptr<RHI::BindingSet> depthInput;
            std::unique_ptr<RHI::BindingSet> ambientFilterInput;
            std::unique_ptr<RHI::BindingSet> lightingInput;
            std::unique_ptr<RHI::BindingSet> reflectionInput;
            std::unique_ptr<RHI::BindingSet> bloomInput;
            std::unique_ptr<RHI::BindingSet> bloomScratchInput;
            std::unique_ptr<RHI::BindingSet> compositeInput;
        };

        struct FrameResources
        {
            RenderTargets targets;
            std::unique_ptr<RHI::Texture> shadowDepth;
            std::unique_ptr<RHI::Texture> pointShadowDepth;
            std::unique_ptr<RHI::BindingSet> shadows;
            std::unique_ptr<RHI::Buffer> exposureUniform;
            std::unique_ptr<RHI::BindingSet> exposureBinding;
            std::unique_ptr<RHI::Texture> exposureMeter;
            std::unique_ptr<RHI::Buffer> exposureReadback;
            bool exposureSamplePending = false;
            std::vector<ObjectResources> objects;
            ObjectResources lightMarker;
            ObjectResources camera;
            std::unique_ptr<RHI::Buffer> debugVertices;
            ImGuiFrameBuffers gui;
        };

        struct SampledTexture
        {
            std::unique_ptr<RHI::Texture> texture;
            std::unique_ptr<RHI::Buffer> staging;
        };

        struct MaterialResources
        {
            SampledTexture albedo;
            SampledTexture normal;
            SampledTexture surface;
            std::unique_ptr<RHI::BindingSet> bindings;
        };

        struct StagedBuffer
        {
            std::unique_ptr<RHI::Buffer> buffer;
            std::unique_ptr<RHI::Buffer> staging;
        };

        struct MeshResources
        {
            StagedBuffer vertices;
            StagedBuffer indices;
            std::uint32_t indexCount;
        };

        struct SceneResources
        {
            std::vector<MeshResources> meshes;
            std::vector<MaterialResources> materials;
            std::unique_ptr<RHI::Sampler> sampler;
            SampledTexture environmentSource;
            std::unique_ptr<RHI::Texture> environmentAtlas;
            std::unique_ptr<RHI::BindingSet> environmentInput;
            std::unique_ptr<RHI::GraphicsPipeline> skyboxPipeline;
            std::unique_ptr<RHI::GraphicsPipeline> environmentPrefilterPipeline;
            bool environmentPending = true;
        };

        MeshResources PrepareMesh(const Mesh& mesh);
        MaterialResources PrepareMaterial(const Material& material, RHI::Sampler& sampler);
        SampledTexture PrepareTexture(const ImageData& image, RHI::Format format, const char* name);
        SampledTexture PrepareTexture(RHI::Extent2D extent,
                                      std::span<const std::byte> pixels,
                                      RHI::Format format,
                                      std::uint32_t mipLevels,
                                      const char* name);
        static void UploadTexture(RHI::CommandList& commands, SampledTexture& sampled);
        void PrepareEnvironment(SceneResources& resources,
                                const std::optional<EnvironmentMap>& environment);
        void BuildEnvironmentAtlas(RHI::CommandList& commands);
        static void
        UploadBuffer(RHI::CommandList& commands, StagedBuffer& data, RHI::ResourceState state);
        RenderTargets CreateRenderTargets(RHI::Extent2D extent);
        ObjectResources CreateObjectResources(std::uint64_t size, const char* name);
        void UpdateExposureControls(const InputFrame& input, float delta);
        void UpdateAutoExposure(FrameResources& resources, float delta);
        void UpdateExposureTitle() const;
        void DrawDebugOverlay(RHI::CommandList& commands,
                              FrameResources& resources,
                              const SceneCamera& camera,
                              RHI::Extent2D extent,
                              RHI::Format format);

        const IScene* scene_ = nullptr;
        SDLPlatform* platform_ = nullptr;
        IInputSystem* input_ = nullptr;
        const DebugConsole* console_ = nullptr;
        ImGuiTools* tools_ = nullptr;
        std::string windowTitle_;
        Vulkan::Context context_;
        std::unique_ptr<RHI::GraphicsPipeline> scenePipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> sceneDepthPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> ssaoPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> ssaoFilterPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> ssrPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> shadowPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> pointShadowPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> lightMarkerPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> bloomExtractPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> bloomBlurPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> compositePipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> exposureMeterPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> debugOverlayPipeline_;
        ImGuiRenderer imgui_;
        SceneResources sceneResources_;
        std::unique_ptr<RHI::Sampler> shadowSampler_;
        std::unique_ptr<RHI::Sampler> postSampler_;
        std::unique_ptr<RHI::BindingLayout> textureLayout_;
        std::unique_ptr<RHI::BindingLayout> materialLayout_;
        std::unique_ptr<RHI::BindingLayout> shadowLayout_;
        std::unique_ptr<RHI::BindingLayout> texturePairLayout_;
        std::unique_ptr<RHI::BindingLayout> reflectionLayout_;
        std::unique_ptr<RHI::BindingLayout> exposureLayout_;
        std::unique_ptr<RHI::BindingLayout> objectLayout_;
        std::vector<FrameResources> frames_;
        std::chrono::steady_clock::time_point previousFrameTime_;
        float exposureEv_ = 0.0f;
        float targetExposureEv_ = 0.0f;
        int exposureDirection_ = 0;
        bool autoExposure_ = false;
        RHI::Format compositeFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
