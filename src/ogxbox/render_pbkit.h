// Lumen's RmlUi renderer for the original Xbox's NV2A GPU, built on pbkit (the console's counterpart of render_xsdk.h).
//
// Supported: textured/coloured triangles, premultiplied-alpha blending, scissor
// (hardware window clip), RmlUi transforms (2D + perspective), image loading (stb_image),
// linear gradients (a ramp texture sampled along the gradient; radial and conic draw flat).
// Not yet supported: clip masks, layers, filters.
#pragma once
#include <RmlUi/Core/RenderInterface.h>
#include <cstdint>
#include <vector>

namespace lumen {

class RenderPbkit final : public Rml::RenderInterface {
public:
    // Call after pb_init(). Uploads shaders and creates the 1x1 white texture.
    RenderPbkit(int width, int height);
    ~RenderPbkit() override;

    // Call after pb_target_back_buffer() and the frame clear; before ctx->Render().
    void BeginFrame();
    // Call after ctx->Render(). Waits for the GPU to go idle, then frees released resources.
    void EndFrame();

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;
    void SetTransform(const Rml::Matrix4f* transform) override;
    Rml::CompiledShaderHandle CompileShader(const Rml::String& name, const Rml::Dictionary& parameters) override;
    void RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
        Rml::TextureHandle texture) override;
    void ReleaseShader(Rml::CompiledShaderHandle shader) override;

private:
    struct Geometry;
    struct Texture;
    struct Gradient;

    void Draw(const void* vertex_memory, const uint32_t* indices, uint32_t index_dwords, const Texture* texture,
        Rml::Vector2f translation);

    void ApplyScissor();
    void BindTexture(const Texture* t);
    Texture* CreateTexture(int w, int h, const Rml::byte* rgba_premultiplied);

    int width, height;
    Texture* white = nullptr;
    bool scissor_on = false;
    int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0; // sx1/sy1 exclusive
    Rml::Matrix4f transform;
    bool has_transform = false;
    std::vector<void*> pending_free; // GPU memory released this frame
};

} // namespace lumen
