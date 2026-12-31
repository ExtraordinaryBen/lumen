// Lumen's RmlUi renderer for the original Xbox's NV2A GPU, built on pbkit (the console's counterpart of render_xsdk.h).
//
// Supported: textured/coloured triangles, premultiplied-alpha blending, scissor
// (hardware window clip), RmlUi transforms (2D + perspective), image loading (stb_image),
// linear gradients (a ramp texture sampled along the gradient; radial and conic draw flat),
// Lumen's 3D cases and the light on them, placed and lit by the GPU.
// Not yet supported: clip masks, layers, filters.
#pragma once
#include <RmlUi/Core/RenderInterface.h>
#include <cstdint>
#include <vector>

namespace lumen {

class Commands;

class RenderPbkit final : public Rml::RenderInterface {
public:
    // Call after pb_init(). Uploads shaders and creates the 1x1 white texture.
    RenderPbkit(int width, int height);
    ~RenderPbkit() override;

    // Waits for the GPU to finish the frame before, then takes back the memory released since. Call it before pb_reset():
    // until then the GPU may still be reading the last frame's draws, vertices and textures.
    void WaitIdle();
    // Call after pb_target_back_buffer() and the frame clear; before ctx->Render().
    void BeginFrame();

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
    struct Shader;

    void Draw(const void* vertex_memory, const uint32_t* indices, uint32_t index_dwords, const Texture* texture,
        Rml::Vector2f translation, const Shader* model = nullptr);
    // Puts a vertex program after those already on the GPU; gives where it starts.
    template <size_t N> uint32_t LoadProgram(const uint32_t (&program)[N]);

    void ApplyScissor(Commands& commands);
    void BindTexture(Commands& commands, const Texture* t);
    Texture* CreateTexture(int w, int h, const Rml::byte* rgba_premultiplied);
    // A cover's DXT1 blocks as they are, w a power of two of at least 8 and h at least 8.
    Texture* CreateDxt1(int w, int h, const Rml::byte* blocks);

    // Memory the GPU reads, in whole pages. Each allocation is a slow call to the kernel and some are made every frame, so
    // released ones are kept for the next of their size, up to a limit, once the GPU is done with them and they've rested a
    // few frames. The rest is for xemu, where reusing them at once garbled titles' first letters, though the memory was right
    // at each draw. Its Vulkan renderer seems to be why: it updates its copy of memory that changed without waiting for draws
    // not yet sent that read it, unless it had copied it for them.
    struct Block {
        void* data;
        size_t bytes;
    };
    void* AllocGpu(size_t bytes);
    void FreeGpu(void* data, size_t bytes); // a few WaitIdle()s later
    static constexpr size_t REST_FRAMES = 3;
    void DropSpare();

    int width, height;
    uint32_t geometry_ids = 0;
    uint32_t program_end = 0, case_program = 0, gloss_program = 0; // the page's own starts at 0
    Texture* white = nullptr;
    bool scissor_on = false;
    int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0; // sx1/sy1 exclusive
    Rml::Matrix4f transform;
    bool has_transform = false;
    // What the GPU has been given in this frame: the texture, the vertex program and the clip's sides.
    const Texture* set_texture = nullptr;
    uint32_t set_program = 0;
    uint32_t set_clip[2] = {};
    std::vector<Block> released; // since the last WaitIdle()
    std::vector<Block> resting[REST_FRAMES]; // the ones before those, by frame
    size_t rest_at = 0; // the frame that has rested longest
    std::vector<Block> spare;
    size_t spare_bytes = 0;
};

} // namespace lumen
