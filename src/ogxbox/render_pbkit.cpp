// RmlUi render interface for the original Xbox NV2A GPU. See RenderPbkit.h.
#include "render_pbkit.h"
#include <hal/debug.h>
#include <pbkit/pbkit.h>
#include <windows.h>
#include <xboxkrnl/xboxkrnl.h>
#include <RmlUi/Core/Vertex.h>
#include <memory>
#include "ui_model.h"
#include "ui_system.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <strings.h>

#define MASK(mask, val) (((val) << (ffs(mask) - 1)) & (mask))
#define MAXRAM 0x03FFAFFF

namespace lumen {

static_assert(sizeof(Rml::Vertex) == 20, "Vertex layout changed");
static_assert(offsetof(Rml::Vertex, colour) == 8 && offsetof(Rml::Vertex, tex_coord) == 12, "Vertex layout changed");

enum { ATTR_POSITION = 0, ATTR_DIFFUSE = 3, ATTR_TEXCOORD0 = 9 };

// Commands for the GPU. Each pb_end() flushes the processor's writes and wakes the GPU, so a draw's go in as few blocks as
// pbkit's limit on one allows.
class Commands {
public:
    static constexpr uint32_t BLOCK_DWORDS = 128;

    Commands() : p(pb_begin()), start(p) {}
    ~Commands() { pb_end(p); }
    Commands(const Commands&) = delete;
    Commands& operator=(const Commands&) = delete;

    // How many dwords can be written now, at least this many.
    uint32_t Room(uint32_t dwords)
    {
        if (Left() < dwords) {
            pb_end(p);
            p = start = pb_begin();
        }
        return Left();
    }
    void Set(uint32_t method, uint32_t value)
    {
        Room(2);
        p = pb_push1(p, method, value);
    }
    // A method with room for this many values after it, to be written.
    uint32_t* Values(uint32_t method, uint32_t count)
    {
        Room(count + 1);
        pb_push(p, method, count);
        uint32_t* values = p + 1;
        p = values + count;
        return values;
    }

private:
    uint32_t Left() const { return BLOCK_DWORDS - (uint32_t)(p - start); }

    uint32_t* p;
    uint32_t* start;
};

struct RenderPbkit::Geometry {
    uint32_t id;          // no other geometry's, even once this one is gone
    void* vertices;       // GPU-visible contiguous memory
    uint32_t* indices;    // packed 16-bit pairs, pushed through the pushbuffer
    uint32_t index_dwords;
    std::vector<Rml::Vertex> cpu; // for gradients, which rewrite the texture coordinates
};

struct RenderPbkit::Texture {
    int w, h, pitch;
    void* data;
    size_t bytes;
    int tall = 0; // DXT1's: the height with its padding, a power of two; 0 for a linear A8R8G8B8 texture
};

struct RenderPbkit::Shader {
    // For one of ui_model.h's: its vertex program and constants. The rest is a gradient's.
    const ShaderConstants* constants = nullptr;
    uint32_t program = 0;

    UiGradient g;
    // What it was last drawn with, kept while it's the same geometry's: its colours, and the vertices with their places
    // along them.
    uint32_t geometry_id = 0;
    Texture* ramp = nullptr;
    void* vertices = nullptr;
    size_t vertex_bytes = 0;
};

constexpr size_t PAGE_BYTES = 4096, SPARE_MOST_BYTES = 1024 * 1024;

static size_t WholePages(size_t bytes)
{
    return (bytes + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1);
}

void* RenderPbkit::AllocGpu(size_t bytes)
{
    bytes = WholePages(bytes);
    for (size_t i = spare.size(); i-- > 0;) {
        if (spare[i].bytes != bytes) continue;
        void* data = spare[i].data;
        spare[i] = spare.back();
        spare.pop_back();
        spare_bytes -= bytes;
        return data;
    }
    const auto allocate = [bytes] {
        return MmAllocateContiguousMemoryEx(bytes, 0, MAXRAM, 0, PAGE_READWRITE | PAGE_WRITECOMBINE);
    };
    void* data = allocate();
    if (!data && !spare.empty()) {
        DropSpare();
        data = allocate();
    }
    return data;
}

void RenderPbkit::FreeGpu(void* data, size_t bytes)
{
    if (data) released.push_back({ data, WholePages(bytes) });
}

void RenderPbkit::DropSpare()
{
    for (const Block& block : spare) MmFreeContiguousMemory(block.data);
    spare.clear();
    spare_bytes = 0;
}

void RenderPbkit::WaitIdle()
{
    while (pb_busy()) {}
    std::vector<Block>& oldest = resting[rest_at];
    for (const Block& block : oldest) {
        if (spare_bytes + block.bytes <= SPARE_MOST_BYTES) {
            spare.push_back(block);
            spare_bytes += block.bytes;
        } else {
            MmFreeContiguousMemory(block.data);
        }
    }
    oldest.clear();
    oldest.swap(released);
    rest_at = (rest_at + 1) % REST_FRAMES;
}

template <size_t N> uint32_t RenderPbkit::LoadProgram(const uint32_t (&program)[N])
{
    const uint32_t start = program_end;
    uint32_t* p = pb_begin();
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_LOAD, start);
    pb_end(p);
    for (size_t i = 0; i < N / 4; i++) {
        p = pb_begin();
        pb_push(p++, NV097_SET_TRANSFORM_PROGRAM, 4);
        memcpy(p, &program[i * 4], 4 * 4);
        p += 4;
        pb_end(p);
    }
    program_end += N / 4;
    static_assert(N % 4 == 0, "an instruction is four dwords");
    return start;
}

RenderPbkit::RenderPbkit(int width, int height) : width(width), height(height)
{
    // Vertex programs
    static const uint32_t vs_program[] = {
#include "vs.inl"
    };
    static const uint32_t vs_case[] = {
#include "case.inl"
    };
    static const uint32_t vs_gloss[] = {
#include "gloss.inl"
    };
    static_assert(sizeof vs_program + sizeof vs_case + sizeof vs_gloss <= 136 * 16, "the GPU holds 136 instructions");
    uint32_t* p = pb_begin();
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_START, 0);
    p = pb_push1(p, NV097_SET_TRANSFORM_EXECUTION_MODE,
        MASK(NV097_SET_TRANSFORM_EXECUTION_MODE_MODE, NV097_SET_TRANSFORM_EXECUTION_MODE_MODE_PROGRAM)
            | MASK(NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE, NV097_SET_TRANSFORM_EXECUTION_MODE_RANGE_MODE_PRIV));
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_CXT_WRITE_EN, 0);
    pb_end(p);

    LoadProgram(vs_program);
    case_program = LoadProgram(vs_case);
    gloss_program = LoadProgram(vs_gloss);

    // Fragment program (texture * vertex colour)
    p = pb_begin();
#include "ps.inl"
    pb_end(p);

    const uint8_t white_px[4] = { 255, 255, 255, 255 };
    white = CreateTexture(1, 1, white_px);

    sx1 = width;
    sy1 = height;
}

RenderPbkit::~RenderPbkit()
{
    ReleaseTexture((Rml::TextureHandle)white);
    for (size_t i = 0; i <= REST_FRAMES; i++) WaitIdle(); // the released ones through their rest
    DropSpare();
}

void RenderPbkit::BeginFrame()
{
    uint32_t* p = pb_begin();

    // Fixed 2D state: premultiplied alpha blend, no depth/cull/stencil/lighting.
    p = pb_push1(p, NV097_SET_DEPTH_TEST_ENABLE, 0);
    p = pb_push1(p, NV097_SET_DEPTH_MASK, 0);
    p = pb_push1(p, NV097_SET_CULL_FACE_ENABLE, 0);
    p = pb_push1(p, NV097_SET_FRONT_FACE, NV097_SET_FRONT_FACE_V_CW); // for RenderModel
    p = pb_push1(p, NV097_SET_CULL_FACE, NV097_SET_CULL_FACE_V_BACK);
    p = pb_push1(p, NV097_SET_STENCIL_TEST_ENABLE, 0);
    p = pb_push1(p, NV097_SET_ALPHA_TEST_ENABLE, 0);
    p = pb_push1(p, NV097_SET_LIGHTING_ENABLE, 0);
    p = pb_push1(p, NV097_SET_COLOR_MASK,
        NV097_SET_COLOR_MASK_BLUE_WRITE_ENABLE | NV097_SET_COLOR_MASK_GREEN_WRITE_ENABLE
            | NV097_SET_COLOR_MASK_RED_WRITE_ENABLE | NV097_SET_COLOR_MASK_ALPHA_WRITE_ENABLE);
    p = pb_push1(p, NV097_SET_BLEND_ENABLE, 1);
    p = pb_push1(p, NV097_SET_BLEND_FUNC_SFACTOR, NV097_SET_BLEND_FUNC_SFACTOR_V_ONE);
    p = pb_push1(p, NV097_SET_BLEND_FUNC_DFACTOR, NV097_SET_BLEND_FUNC_SFACTOR_V_ONE_MINUS_SRC_ALPHA);
    p = pb_push1(p, NV097_SET_BLEND_EQUATION, NV097_SET_BLEND_EQUATION_V_FUNC_ADD);

    // Only texture stage 0 is used.
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(1), 0x0003ffc0);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(2), 0x0003ffc0);
    p = pb_push1(p, NV20_TCL_PRIMITIVE_3D_TX_ENABLE(3), 0x0003ffc0);
    pb_end(p);

    // Reset all vertex attributes, then describe ours, all RmlUi's vertices (the buffer address changes per draw).
    p = pb_begin();
    const auto format = [](uint32_t type, uint32_t size) {
        return MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE, type) | MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_SIZE, size)
            | MASK(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_STRIDE, sizeof(Rml::Vertex));
    };
    uint32_t formats[16];
    for (uint32_t& f : formats) f = NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F;
    formats[ATTR_POSITION] = formats[ATTR_TEXCOORD0] = format(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F, 2);
    formats[ATTR_DIFFUSE] = format(NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL, 4);
    pb_push(p++, NV097_SET_VERTEX_DATA_ARRAY_FORMAT, 16);
    memcpy(p, formats, sizeof formats);
    p += 16;
    // The page's vertex program, and c5, the zero its compiler made.
    p = pb_push1(p, NV097_SET_TRANSFORM_PROGRAM_START, 0);
    p = pb_push1(p, NV097_SET_TRANSFORM_CONSTANT_LOAD, 96 + 5);
    pb_push(p++, NV097_SET_TRANSFORM_CONSTANT, 4);
    for (int i = 0; i < 4; i++) *(p++) = 0;
    pb_end(p);
    // What's set on the GPU from here on, so a draw sends only what's different.
    set_texture = nullptr;
    set_program = 0;
    set_clip[0] = set_clip[1] = UINT32_MAX;

    scissor_on = false;
    sx0 = sy0 = 0;
    sx1 = width;
    sy1 = height;
    has_transform = false;
}

RenderPbkit::Texture* RenderPbkit::CreateTexture(int w, int h, const Rml::byte* rgba)
{
    Texture* t = new Texture;
    t->w = w;
    t->h = h;
    t->pitch = (w * 4 + 63) & ~63; // keep rows 64-byte aligned
    t->bytes = (size_t)t->pitch * h;
    t->data = AllocGpu(t->bytes);
    if (!t->data) {
        delete t;
        return nullptr;
    }
    // A8R8G8B8 is B,G,R,A in memory; RmlUi gives R,G,B,A (premultiplied). A pixel at a time, as the memory isn't cached.
    for (int y = 0; y < h; y++) {
        uint32_t* dst = (uint32_t*)((uint8_t*)t->data + (size_t)y * t->pitch);
        const uint8_t* src = rgba + (size_t)y * w * 4;
        for (int x = 0; x < w; x++, src += 4) {
            uint32_t pixel;
            __builtin_memcpy(&pixel, src, 4); // memcpy is a call here: nxdk builds with -fno-builtin
            dst[x] = (pixel & 0xff00ff00u) | (pixel & 0xffu) << 16 | (pixel >> 16 & 0xffu);
        }
    }
    return t;
}

// The GPU takes DXT1 only in sizes that are powers of two, so the texture is made taller and its lower part left unused. The
// row of blocks after the image is its last one upside down, as filtering at the lower edge reads a little past it.
RenderPbkit::Texture* RenderPbkit::CreateDxt1(int w, int h, const Rml::byte* blocks)
{
    Texture* t = new Texture;
    t->w = w;
    t->h = h;
    t->pitch = w / 4 * 8; // a row of blocks
    t->tall = 8;
    while (t->tall < h) t->tall *= 2;
    t->bytes = (size_t)t->pitch * (t->tall / 4);
    t->data = AllocGpu(t->bytes);
    if (!t->data) {
        delete t;
        return nullptr;
    }
    // 32 bits at a time: memcpy here goes byte by byte, and the memory isn't cached.
    const size_t row = (size_t)t->pitch / 4, used = row * (h / 4), all = t->bytes / 4;
    uint32_t* dst = (uint32_t*)t->data;
    for (size_t i = 0; i < used; i++) __builtin_memcpy(&dst[i], blocks + i * 4, 4);
    size_t i = used;
    if (used < all) {
        for (; i < used + row; i += 2) {
            uint32_t colours, indices; // a byte of indices for each of the block's four rows
            __builtin_memcpy(&colours, blocks + (i - row) * 4, 4);
            __builtin_memcpy(&indices, blocks + (i - row) * 4 + 4, 4);
            dst[i] = colours;
            dst[i + 1] = __builtin_bswap32(indices);
        }
    }
    for (; i < all; i++) dst[i] = 0;
    return t;
}

Rml::TextureHandle RenderPbkit::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dim)
{
    return (Rml::TextureHandle)CreateTexture(dim.x, dim.y, source.data());
}

Rml::TextureHandle RenderPbkit::LoadTexture(Rml::Vector2i& dim, const Rml::String& source)
{
    UiImage image;
    if (!ui_load_image_native(source, image))
        return 0;
    dim = image.size;
    const uint64_t start = KeQueryPerformanceCounter();
    Texture* texture;
    if (image.dxt1 && dim.x >= 8 && dim.y >= 8 && (dim.x & (dim.x - 1)) == 0) {
        texture = CreateDxt1(dim.x, dim.y, image.data.data());
    } else {
        std::vector<Rml::byte> pixels;
        if (image.dxt1)
            ui_dxt1_to_rgba(image.data.data(), dim.x, dim.y, pixels);
        else
            pixels = std::move(image.data);
        texture = CreateTexture(dim.x, dim.y, pixels.data());
    }
    ui_image_uploaded(source, (double)(KeQueryPerformanceCounter() - start) * 1000.0 / (double)KeQueryPerformanceFrequency());
    return (Rml::TextureHandle)texture;
}

void RenderPbkit::ReleaseTexture(Rml::TextureHandle handle)
{
    Texture* t = (Texture*)handle;
    if (!t) return;
    if (set_texture == t) set_texture = nullptr; // the next one may be at its address
    FreeGpu(t->data, t->bytes);
    delete t;
}

Rml::CompiledGeometryHandle RenderPbkit::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
    if (vertices.size() > 65535) return 0; // 16-bit hardware indices

    Geometry* g = new Geometry;
    g->id = ++geometry_ids;
    g->vertices = AllocGpu(vertices.size() * sizeof(Rml::Vertex));
    if (!g->vertices) {
        delete g;
        return 0;
    }
    memcpy(g->vertices, vertices.data(), vertices.size() * sizeof(Rml::Vertex));
    g->cpu.assign(vertices.begin(), vertices.end());

    g->index_dwords = (uint32_t)((indices.size() + 1) / 2);
    g->indices = new uint32_t[g->index_dwords];
    for (uint32_t i = 0; i < g->index_dwords; i++) {
        uint32_t lo = (uint32_t)indices[i * 2];
        size_t hi_at = (size_t)i * 2 + 1;
        uint32_t hi = hi_at < indices.size() ? (uint32_t)indices[hi_at] : lo; // pad: incomplete triangle is dropped
        g->indices[i] = lo | (hi << 16);
    }
    return (Rml::CompiledGeometryHandle)g;
}

void RenderPbkit::ReleaseGeometry(Rml::CompiledGeometryHandle handle)
{
    Geometry* g = (Geometry*)handle;
    if (!g) return;
    FreeGpu(g->vertices, g->cpu.size() * sizeof(Rml::Vertex));
    delete[] g->indices;
    delete g;
}

void RenderPbkit::EnableScissorRegion(bool enable)
{
    scissor_on = enable;
}

void RenderPbkit::SetScissorRegion(Rml::Rectanglei r)
{
    sx0 = r.Left();
    sy0 = r.Top();
    sx1 = r.Right();
    sy1 = r.Bottom();
}

void RenderPbkit::SetTransform(const Rml::Matrix4f* t)
{
    has_transform = t != nullptr;
    if (t) transform = *t;
}

void RenderPbkit::ApplyScissor(Commands& commands)
{
    int x0 = 0, y0 = 0, x1 = width, y1 = height;
    if (scissor_on) {
        x0 = std::max(0, sx0);
        y0 = std::max(0, sy0);
        x1 = std::min(width, sx1);
        y1 = std::min(height, sy1);
    }
    // Inclusive window-clip rectangle; an empty region becomes a 1px sliver off-screen-ish at 0,0.
    int xmax = std::max(x0, x1 - 1), ymax = std::max(y0, y1 - 1);
    uint32_t horiz = (uint32_t)x0 | ((uint32_t)xmax << 16);
    uint32_t vert = (uint32_t)y0 | ((uint32_t)ymax << 16);

    if (horiz == set_clip[0] && vert == set_clip[1]) return;
    set_clip[0] = horiz;
    set_clip[1] = vert;
    commands.Set(NV097_SET_WINDOW_CLIP_TYPE, 0); // inclusive
    uint32_t* rects = commands.Values(NV097_SET_WINDOW_CLIP_HORIZONTAL, 8);
    for (int i = 0; i < 8; i++) rects[i] = horiz;
    rects = commands.Values(NV097_SET_WINDOW_CLIP_VERTICAL, 8);
    for (int i = 0; i < 8; i++) rects[i] = vert;
}

void RenderPbkit::BindTexture(Commands& commands, const Texture* t)
{
    if (t == set_texture) return;
    set_texture = t;
    const DWORD address = (DWORD)t->data & 0x03ffffff;
    uint32_t* place = commands.Values(NV20_TCL_PRIMITIVE_3D_TX_OFFSET(0), 2);
    place[0] = address;
    if (t->tall) {
        // DXT1, one level, its sides as powers of two.
        place[1] = 0x00010c2a | (uint32_t)(ffs(t->w) - 1) << 20 | (uint32_t)(ffs(t->tall) - 1) << 24;
    } else {
        place[1] = 0x0001122a; // linear A8R8G8B8
        commands.Set(NV20_TCL_PRIMITIVE_3D_TX_NPOT_PITCH(0), t->pitch << 16);
        commands.Set(NV20_TCL_PRIMITIVE_3D_TX_NPOT_SIZE(0), (t->w << 16) | t->h);
    }
    commands.Set(NV20_TCL_PRIMITIVE_3D_TX_WRAP(0), 0x00030303); // clamp
    commands.Set(NV20_TCL_PRIMITIVE_3D_TX_ENABLE(0), 0x4003ffc0);
    commands.Set(NV20_TCL_PRIMITIVE_3D_TX_FILTER(0), 0x02022000); // bilinear (0x04074000, in nxdk's mesh sample, blurs)
    // A linear texture is read by texel, DXT1 from 0 to 1 over all of it, of which the image is the upper part. In c4
    // (vs.inl has where the constants are).
    const float texscale[4] = { t->tall ? 1.f : (float)t->w, t->tall ? (float)t->h / t->tall : (float)t->h, 1.f, 1.f };
    commands.Set(NV097_SET_TRANSFORM_CONSTANT_LOAD, 96 + 4);
    memcpy(commands.Values(NV097_SET_TRANSFORM_CONSTANT, 4), texscale, sizeof texscale);
}

void RenderPbkit::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture)
{
    const Geometry* g = (const Geometry*)handle;
    if (!g) return;
    Draw(g->vertices, g->indices, g->index_dwords, texture ? (const Texture*)texture : white, translation);
}

void RenderPbkit::Draw(const void* vertex_memory, const uint32_t* indices, uint32_t index_dwords, const Texture* tex,
    Rml::Vector2f translation, const Shader* model)
{
    if (!tex) return;

    // Row-vector matrix R such that [x y 0 1] * R = transform * [x+tx y+ty 0 1].
    // Built from the images of the basis vectors so RmlUi's storage order doesn't matter.
    float r[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 0 }, { translation.x, translation.y, 0, 1 } };
    if (has_transform) {
        Rml::Vector4f ex = transform * Rml::Vector4f(1, 0, 0, 0);
        Rml::Vector4f ey = transform * Rml::Vector4f(0, 1, 0, 0);
        Rml::Vector4f o = transform * Rml::Vector4f(translation.x, translation.y, 0, 1);
        const Rml::Vector4f rows[3] = { ex, ey, o };
        const int dst[3] = { 0, 1, 3 };
        for (int i = 0; i < 3; i++) {
            r[dst[i]][0] = rows[i].x;
            r[dst[i]][1] = rows[i].y;
            r[dst[i]][2] = 0.f; // z is unused with depth test off
            r[dst[i]][3] = rows[i].w;
        }
        if (model) {
            const Rml::Vector4f ez = transform * Rml::Vector4f(0, 0, 1, 0);
            r[2][0] = ez.x;
            r[2][1] = ez.y;
            r[2][3] = ez.w;
        }
    }
    Commands commands;
    ApplyScissor(commands);
    BindTexture(commands, tex);

    const uint32_t program = model ? model->program : 0;
    if (program != set_program) {
        commands.Set(NV097_SET_TRANSFORM_PROGRAM_START, program);
        commands.Set(NV097_SET_CULL_FACE_ENABLE, program != 0);
        set_program = program;
    }
    commands.Set(NV097_SET_TRANSFORM_CONSTANT_LOAD, 96); // c0-c3, m_xform
    memcpy(commands.Values(NV097_SET_TRANSFORM_CONSTANT, 16), r, sizeof r);
    if (model) {
        // Its own start at c6, and go up to 32 dwords at a time.
        const float* values = &model->constants->values[0].x;
        const uint32_t dwords = (uint32_t)model->constants->count * 4;
        commands.Set(NV097_SET_TRANSFORM_CONSTANT_LOAD, 96 + 6);
        for (uint32_t i = 0; i < dwords; i += 32) {
            const uint32_t n = std::min<uint32_t>(32, dwords - i);
            memcpy(commands.Values(NV097_SET_TRANSFORM_CONSTANT, n), values + i, n * 4);
        }
    }

    const uint32_t base = (uint32_t)vertex_memory & 0x03ffffff;
    commands.Set(NV097_SET_VERTEX_DATA_ARRAY_OFFSET + ATTR_POSITION * 4, base + offsetof(Rml::Vertex, position));
    commands.Set(NV097_SET_VERTEX_DATA_ARRAY_OFFSET + ATTR_DIFFUSE * 4, base + offsetof(Rml::Vertex, colour));
    commands.Set(NV097_SET_VERTEX_DATA_ARRAY_OFFSET + ATTR_TEXCOORD0 * 4, base + offsetof(Rml::Vertex, tex_coord));

    // The indices, two to a dword, in whole triangles, so threes of dwords; between a begin and an end of two dwords each.
    for (uint32_t i = 0; i < index_dwords;) {
        const uint32_t left = index_dwords - i, around = 5;
        const uint32_t room = commands.Room(around + std::min<uint32_t>(left, 30)) - around;
        const uint32_t n = std::min(left, room / 3 * 3);
        commands.Set(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_TRIANGLES);
        memcpy(commands.Values(0x40000000 | NV20_TCL_PRIMITIVE_3D_INDEX_DATA, n), &indices[i], n * sizeof(uint32_t));
        commands.Set(NV097_SET_BEGIN_END, NV097_SET_BEGIN_END_OP_END);
        i += n;
    }
}

Rml::CompiledShaderHandle RenderPbkit::CompileShader(const Rml::String& name, const Rml::Dictionary& parameters)
{
    auto gradient = std::make_unique<Shader>();
    const bool is_case = name == UI_CASE_SHADER;
    if (is_case || name == UI_GLOSS_SHADER) {
        gradient->constants = static_cast<const ShaderConstants*>(Rml::Get<void*>(parameters, UI_CONSTANTS_PARAMETER, nullptr));
        gradient->program = is_case ? case_program : gloss_program;
        return gradient->constants ? (Rml::CompiledShaderHandle)gradient.release() : 0;
    }
    if (!ui_gradient_compile(name, parameters, gradient->g)) return 0;
    return (Rml::CompiledShaderHandle)gradient.release();
}

void RenderPbkit::ReleaseShader(Rml::CompiledShaderHandle shader)
{
    Shader* gradient = (Shader*)shader;
    if (!gradient) return;
    ReleaseTexture((Rml::TextureHandle)gradient->ramp);
    FreeGpu(gradient->vertices, gradient->vertex_bytes);
    delete gradient;
}

// A linear gradient is linear in position, so each vertex gets its place along the gradient as a texture
// coordinate and the GPU interpolates it across a ramp texture holding the stops' colours. Radial, conic and
// repeating gradients aren't linear across a triangle; they draw as the first stop's colour for now.
void RenderPbkit::RenderShader(Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry,
    Rml::Vector2f translation, Rml::TextureHandle)
{
    Shader* gradient = (Shader*)shader;
    const Geometry* g = (const Geometry*)geometry;
    if (!gradient || !g || g->cpu.empty()) return;
    if (gradient->constants) {
        Draw(g->vertices, g->indices, g->index_dwords, white, translation, gradient);
        return;
    }
    if (gradient->geometry_id == g->id) {
        Draw(gradient->vertices, g->indices, g->index_dwords, gradient->ramp, translation);
        return;
    }

    const bool linear = gradient->g.kind == UiGradient::LINEAR;
    const size_t n = g->cpu.size();
    std::vector<float> t(n, 0.f);
    float lo = 0.f, hi = 1.f;
    if (linear) {
        lo = 1e30f;
        hi = -1e30f;
        for (size_t i = 0; i < n; i++) {
            t[i] = ui_gradient_param(gradient->g, g->cpu[i].tex_coord);
            lo = std::min(lo, t[i]);
            hi = std::max(hi, t[i]);
        }
        if (hi - lo < 1e-6f) hi = lo + 1e-6f;
    }

    const int RAMP = 256;
    std::vector<uint8_t> ramp((size_t)RAMP * 4);
    for (int k = 0; k < RAMP; k++) {
        float c[4];
        ui_gradient_colour_at(gradient->g, lo + (hi - lo) * k / (RAMP - 1), c);
        for (int j = 0; j < 4; j++) ramp[(size_t)k * 4 + j] = (uint8_t)(std::min(1.f, std::max(0.f, c[j])) * 255.f + 0.5f);
    }
    Texture* tex = CreateTexture(RAMP, 1, ramp.data());
    Rml::Vertex* v = (Rml::Vertex*)AllocGpu(n * sizeof(Rml::Vertex));
    if (!tex || !v) {
        if (tex) ReleaseTexture((Rml::TextureHandle)tex);
        FreeGpu(v, n * sizeof(Rml::Vertex));
        return;
    }
    for (size_t i = 0; i < n; i++) {
        v[i] = g->cpu[i];
        const float u = linear ? (t[i] - lo) / (hi - lo) * (RAMP - 1) + 0.5f : 0.5f;
        v[i].tex_coord = Rml::Vector2f(u / RAMP, 0.5f);
    }
    ReleaseTexture((Rml::TextureHandle)gradient->ramp);
    FreeGpu(gradient->vertices, gradient->vertex_bytes);
    gradient->geometry_id = g->id;
    gradient->ramp = tex;
    gradient->vertices = v;
    gradient->vertex_bytes = n * sizeof(Rml::Vertex);
    Draw(v, g->indices, g->index_dwords, tex, translation);
}

} // namespace lumen
