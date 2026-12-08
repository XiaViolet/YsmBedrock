#include "PreviewDepthRenderer.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>

namespace ysm {
namespace {
using Microsoft::WRL::ComPtr;
void check(HRESULT hr, char const* op) {
    if (FAILED(hr)) throw std::runtime_error(std::string("Preview ") + op + " failed (" + std::to_string(hr) + ")");
}

constexpr char shader[] = R"(
Texture2D skin : register(t0);
SamplerState atlasSampler : register(s0);
struct Vertex { float3 p : POSITION; float2 uv : TEXCOORD0; uint argb : COLOR0; };
struct Pixel { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 tint : COLOR0; };
Pixel transform(Vertex v) {
    Pixel o;
    o.p = float4(v.p.x * 2 - 1, 1 - v.p.y * 2, v.p.z, 1);
    o.uv = v.uv;
    uint c = v.argb;
    o.tint = float4((c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24) / 255.0;
    return o;
}
Texture2D<float4> palette : register(t1);
cbuffer Projection : register(b0) { float4 xy; float2 zRange; uint unlit; uint cullClosed; };
struct RigVertex { float3 p : POSITION; float2 uv : TEXCOORD0; float light : TEXCOORD1;
    float3 normal : NORMAL; uint bone : BLENDINDICES; uint flags : TEXCOORD2; };
Pixel skinVertex(RigVertex v) {
    float3 a = palette.Load(int3(0,v.bone,0)).xyz, b = palette.Load(int3(1,v.bone,0)).xyz;
    float3 c = palette.Load(int3(2,v.bone,0)).xyz, t = palette.Load(int3(3,v.bone,0)).xyz;
    float4 meta = palette.Load(int3(4,v.bone,0));
    // Cofactors transform the oriented cross product even for mirrored or singular scales.
    float3 n = cross(b,c)*v.normal.x + cross(c,a)*v.normal.y + cross(a,b)*v.normal.z;
    float3 p = a*v.p.x+b*v.p.y+c*v.p.z+t;
    uint flags = uint(meta.z);
    uint color = uint(meta.x) | (uint(meta.y)<<16);
    Pixel o;
    o.p = float4(p.xy*xy.xy+xy.zw,zRange.y==0 ? .5 : saturate((zRange.x-p.z)*zRange.y),1);
    if ((flags&1) || ((v.flags&1) && (flags&2) && cullClosed && n.z>=0)) o.p=float4(0,0,-1,1);
    float light = unlit ? 1 : v.light<0 ? .75+.2*abs(n.z)*rsqrt(max(dot(n,n),1.e-30)) : v.light;
    o.uv=v.uv;
    o.tint=float4(floor(float3((color>>16)&255,(color>>8)&255,color&255)*light+.00001),color>>24)/255.;
    return o;
}
float4 opaque(Pixel p) : SV_Target {
    float4 c = skin.Sample(atlasSampler, p.uv) * p.tint;
    if (c.a < 0.9999) discard;
    return c;
}
float4 translucent(Pixel p) : SV_Target {
    float4 c = skin.Sample(atlasSampler, p.uv) * p.tint;
    if (c.a <= 0 || c.a >= 0.9999) discard;
    return c;
}
)";
ComPtr<ID3DBlob> compile(char const* entry, char const* profile) {
    ComPtr<ID3DBlob> bytecode, error;
    auto hr = D3DCompile(shader, sizeof(shader)-1, "menu-preview", nullptr, nullptr, entry,
                         profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &bytecode, &error);
    if (FAILED(hr) && error) throw std::runtime_error(static_cast<char const*>(error->GetBufferPointer()));
    check(hr, entry);
    return bytecode;
}

D3D11_TEXTURE2D_DESC textureDesc(unsigned width, unsigned height, DXGI_FORMAT format, UINT bind) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width; desc.Height = height; desc.MipLevels = 1; desc.ArraySize = 1;
    desc.SampleDesc.Count = 1; desc.Format = format; desc.BindFlags = bind;
    return desc;
}
}

struct PreviewDepthRenderer::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11PixelShader> opaqueShader, translucentShader;
    ComPtr<ID3D11DepthStencilState> writeDepth, readDepth;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vertices;
    UINT capacity = 0;
    ComPtr<ID3D11Texture2D> color, readback;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11ShaderResourceView> atlas;
    struct CachedSkin {
        std::weak_ptr<TextureImage const> owner;
        ComPtr<ID3D11ShaderResourceView> view;
        bool translucent;
    };
    // Front is least recently bound. Weak owners let us reclaim SRVs when a card leaves the page.
    std::vector<CachedSkin> skins;
    std::uint64_t skinUploads = 0;
    unsigned width = 0, height = 0;
    bool skinTranslucent = false;

    ComPtr<ID3D11VertexShader> rigShader;
    ComPtr<ID3D11InputLayout> rigLayout;
    ComPtr<ID3D11Texture2D> palette;
    ComPtr<ID3D11ShaderResourceView> paletteView;
    ComPtr<ID3D11Buffer> projection;
    unsigned paletteRows = 0;
    struct CachedRig {
        std::weak_ptr<PreviewRigGeometry const> owner;
        ComPtr<ID3D11Buffer> buffer;
    };
    std::vector<CachedRig> rigs;
    std::uint64_t rigUploads = 0;
    struct Staging {
        ComPtr<ID3D11Texture2D> image;
        unsigned width = 0, height = 0, cols = 0, count = 0, targetWidth = 0, targetHeight = 0;
    };
    Staging stages[2];
    unsigned head = 0, pending = 0;
    Impl() {
        check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                &device, nullptr, &ctx), "D3D11 device");
        auto vs = compile("transform", "vs_4_0");
        check(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertexShader), "vertex shader");
        auto ps = [&](char const* name, ID3D11PixelShader** output) {
            auto code = compile(name, "ps_4_0");
            check(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, output), name);
        };
        ps("opaque", opaqueShader.GetAddressOf());
        ps("translucent", translucentShader.GetAddressOf());
        D3D11_INPUT_ELEMENT_DESC fields[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(PreviewMeshVertex,x), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(PreviewMeshVertex,u), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32_UINT, 0, offsetof(PreviewMeshVertex,color), D3D11_INPUT_PER_VERTEX_DATA, 0}
        };
        check(device->CreateInputLayout(fields, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &layout), "vertex layout");
        auto code = compile("skinVertex", "vs_4_0");
        check(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &rigShader),
              "rig shader");
        D3D11_INPUT_ELEMENT_DESC rigFields[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R32_UINT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 2, DXGI_FORMAT_R32_UINT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        static_assert(sizeof(PreviewRigVertex) == 44);
        check(device->CreateInputLayout(rigFields, 6, code->GetBufferPointer(), code->GetBufferSize(), &rigLayout),
              "rig layout");
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth = 32;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        check(device->CreateBuffer(&cb, nullptr, &projection), "projection");
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vertexShader.Get(), nullptr, 0);

        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.DepthClipEnable = TRUE; rs.ScissorEnable = TRUE;
        ComPtr<ID3D11RasterizerState> raster;
        check(device->CreateRasterizerState(&rs, &raster), "rasterizer");
        ctx->RSSetState(raster.Get());
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER; sd.MaxLOD = D3D11_FLOAT32_MAX;
        ComPtr<ID3D11SamplerState> sampler;
        check(device->CreateSamplerState(&sd, &sampler), "skin sampler");
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable = TRUE; ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        check(device->CreateDepthStencilState(&ds, &writeDepth), "opaque depth state");
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        check(device->CreateDepthStencilState(&ds, &readDepth), "transparent depth state");
        D3D11_BLEND_DESC bd{};
        auto& b = bd.RenderTarget[0];
        b.BlendEnable = TRUE;
        b.SrcBlend = D3D11_BLEND_SRC_ALPHA; b.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; b.BlendOp = D3D11_BLEND_OP_ADD;
        b.SrcBlendAlpha = D3D11_BLEND_ONE; b.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        b.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device->CreateBlendState(&bd, &blend), "transparent blend");
    }

    std::uint64_t targetAllocations = 0;
    void resize(unsigned targetWidth, unsigned targetHeight) {
        if (targetWidth == width && targetHeight == height) return;
        if (!targetWidth || !targetHeight || targetWidth > 1024 || targetHeight > 1024)
            throw std::runtime_error("Invalid preview target size");
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        auto desc = textureDesc(targetWidth, targetHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
        check(device->CreateTexture2D(&desc, nullptr, color.ReleaseAndGetAddressOf()), "color surface");
        check(device->CreateRenderTargetView(color.Get(), nullptr, target.ReleaseAndGetAddressOf()), "color target");
        desc.BindFlags = 0; desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&desc, nullptr, readback.ReleaseAndGetAddressOf()), "readback");
        desc = textureDesc(targetWidth, targetHeight, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL);
        ComPtr<ID3D11Texture2D> z;
        check(device->CreateTexture2D(&desc, nullptr, &z), "depth surface");
        check(device->CreateDepthStencilView(z.Get(), nullptr, depth.ReleaseAndGetAddressOf()), "depth target");
        D3D11_VIEWPORT viewport{0, 0, float(targetWidth), float(targetHeight), 0, 1};
        ctx->RSSetViewports(1, &viewport);
        ++targetAllocations;
        width = targetWidth;
        height = targetHeight;
    }

    void bindSkin(std::shared_ptr<TextureImage const> const& skin) {
        if (!skin || skin->width == 0 || skin->height == 0 ||
            skin->rgba.size() != size_t(skin->width) * skin->height * 4)
            throw std::runtime_error("Invalid preview skin");
        std::erase_if(skins, [](auto const& entry) { return entry.owner.expired(); });
        auto hit = std::find_if(skins.begin(), skins.end(), [&](auto const& entry) { return entry.owner.lock() == skin; });
        if (hit != skins.end()) {
            atlas = hit->view;
            skinTranslucent = hit->translucent;
            ctx->PSSetShaderResources(0, 1, atlas.GetAddressOf());
            std::rotate(hit, hit + 1, skins.end());
            return;
        }
        skinTranslucent=false;
        for(std::size_t i=3;i<skin->rgba.size();i+=4) if(skin->rgba[i]>0 && skin->rgba[i]<255){skinTranslucent=true;break;}
        auto desc = textureDesc(skin->width, skin->height, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE);
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA source{skin->rgba.data(), skin->width * 4, 0};
        ComPtr<ID3D11Texture2D> texture;
        check(device->CreateTexture2D(&desc, &source, &texture), "skin texture");
        check(device->CreateShaderResourceView(texture.Get(), nullptr, atlas.ReleaseAndGetAddressOf()), "skin view");
        ctx->PSSetShaderResources(0, 1, atlas.GetAddressOf());
        if (skins.size() == 16) skins.erase(skins.begin());
        skins.push_back({skin, atlas, skinTranslucent});
        ++skinUploads;
    }

    void rig(PreviewRigDraw const& draw) {
        if (!draw.geometry || !draw.skin || draw.geometry->vertices.empty() || draw.bones.empty()) return;
        bindSkin(draw.skin);
        std::erase_if(rigs, [](auto const& e) { return e.owner.expired(); });
        auto hit =
            std::find_if(rigs.begin(), rigs.end(), [&](auto const& e) { return e.owner.lock() == draw.geometry; });
        if (hit == rigs.end()) {
            auto const& data = draw.geometry->vertices;
            D3D11_BUFFER_DESC desc{};
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.ByteWidth = UINT(data.size() * sizeof(data.front()));
            desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA init{data.data(), 0, 0};
            ComPtr<ID3D11Buffer> buffer;
            check(device->CreateBuffer(&desc, &init, &buffer), "static rig VB");
            if (rigs.size() == 16) rigs.erase(rigs.begin());
            rigs.push_back({draw.geometry, std::move(buffer)});
            ++rigUploads;
        } else
            std::rotate(hit, hit + 1, rigs.end());
        UINT stride = sizeof(PreviewRigVertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, rigs.back().buffer.GetAddressOf(), &stride, &offset);
        if (draw.bones.size() > paletteRows) {
            auto desc =
                textureDesc(5, UINT(draw.bones.size()), DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE);
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            check(device->CreateTexture2D(&desc, nullptr, palette.ReleaseAndGetAddressOf()), "bone palette");
            check(device->CreateShaderResourceView(palette.Get(), nullptr, paletteView.ReleaseAndGetAddressOf()),
                  "bone palette SRV");
            paletteRows = desc.Height;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(palette.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "bone upload");
        for (unsigned i = 0; i < draw.bones.size(); ++i) {
            auto const& bone = draw.bones[i];
            auto* row =
                reinterpret_cast<float*>(static_cast<unsigned char*>(mapped.pData) + size_t(i) * mapped.RowPitch);
            std::memcpy(row, bone.world, 64);
            row[16] = float(bone.color & 65535);
            row[17] = float(bone.color >> 16);
            row[18] = float(bone.flags);
            row[19] = 0;
        }
        ctx->Unmap(palette.Get(), 0);
        struct Constants {
            float xy[4], z[2];
            UINT unlit, cull;
        } constants;
        std::copy_n(draw.projXY, 4, constants.xy);
        std::copy_n(draw.projZ, 2, constants.z);
        constants.unlit = draw.noLighting;
        constants.cull = draw.cullOneSided;
        check(ctx->Map(projection.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "rig projection");
        std::memcpy(mapped.pData, &constants, sizeof(constants));
        ctx->Unmap(projection.Get(), 0);
        ctx->VSSetConstantBuffers(0, 1, projection.GetAddressOf());
        ctx->VSSetShaderResources(1, 1, paletteView.GetAddressOf());
        ctx->VSSetShader(rigShader.Get(), nullptr, 0);
        ctx->IASetInputLayout(rigLayout.Get());
        passes(UINT(draw.geometry->vertices.size()), skinTranslucent || draw.anyBoneTranslucent);
    }
    void passes(UINT count, bool translucent) {
        ctx->OMSetDepthStencilState(writeDepth.Get(), 0);
        ctx->OMSetBlendState(nullptr, nullptr, UINT_MAX);
        ctx->PSSetShader(opaqueShader.Get(), nullptr, 0);
        ctx->Draw(count, 0);
        if (!translucent) return;
        ctx->OMSetDepthStencilState(readDepth.Get(), 0);
        ctx->OMSetBlendState(blend.Get(), nullptr, UINT_MAX);
        ctx->PSSetShader(translucentShader.Get(), nullptr, 0);
        ctx->Draw(count, 0);
    }
    void batch(std::span<PreviewRigDraw const> draws, unsigned w, unsigned h, Staging& stage) {
        // Card grids stay resident across synchronous interaction edges and streaming frames.
        // The large menu preview has its own full-size single viewport.
        bool home = w == 104 && h == 140, tiles = w == 108 && h == 164;
        if (draws.empty() || draws.size() > (tiles ? 4u : 10u) || !w || !h || w > 1024 || h > 1024)
            throw std::invalid_argument("Invalid rig batch");
        auto count = static_cast<unsigned>(draws.size());
        unsigned cols = home ? 5u : tiles ? 2u : std::min(5u, count);
        unsigned rows = home || tiles ? 2u : (count + cols - 1) / cols;
        resize(cols * w, rows * h);
        ctx->OMSetRenderTargets(1, target.GetAddressOf(), depth.Get());
        constexpr float clear[4]{};
        ctx->ClearRenderTargetView(target.Get(), clear);
        ctx->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        for (unsigned i = 0; i < count; ++i) {
            D3D11_VIEWPORT vp{float(i % cols * w), float(i / cols * h), float(w), float(h), 0, 1};
            D3D11_RECT clip{LONG(i % cols * w), LONG(i / cols * h), LONG((i % cols + 1) * w),
                            LONG((i / cols + 1) * h)};
            ctx->RSSetViewports(1, &vp);
            ctx->RSSetScissorRects(1, &clip);
            rig(draws[i]);
        }
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        if (!stage.image || stage.targetWidth != width || stage.targetHeight != height) {
            auto desc = textureDesc(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            check(device->CreateTexture2D(&desc, nullptr, stage.image.ReleaseAndGetAddressOf()), "batch staging");
        }
        stage.targetWidth = width;
        stage.targetHeight = height;
        stage.cols = cols;
        stage.width = w;
        stage.height = h;
        stage.count = count;
        ctx->CopyResource(stage.image.Get(), color.Get());
    }
    std::vector<TextureImage> read(Staging const& stage, bool nonblocking) {
        std::vector<TextureImage> result(stage.count);
        D3D11_MAPPED_SUBRESOURCE pixels{};
        auto hr =
            ctx->Map(stage.image.Get(), 0, D3D11_MAP_READ, nonblocking ? D3D11_MAP_FLAG_DO_NOT_WAIT : 0, &pixels);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return {};
        check(hr, "batch readback");
        struct Unmap {
            ID3D11DeviceContext* ctx;
            ID3D11Texture2D* tex;
            ~Unmap() { ctx->Unmap(tex, 0); }
        } guard{ctx.Get(), stage.image.Get()};
        for (unsigned i = 0; i < stage.count; ++i) {
            auto& out = result[i];
            out.width = stage.width;
            out.height = stage.height;
            // Home cards publish into a taller transparent layout after the GPU readback.
            if (out.width == 104 && out.height == 140) out.rgba.reserve(104 * 180 * 4);
            out.rgba.resize(size_t(out.width) * out.height * 4);
            for (unsigned y = 0; y < out.height; ++y) {
                auto src = static_cast<unsigned char const*>(pixels.pData) +
                           size_t(i / stage.cols * out.height + y) * pixels.RowPitch +
                           i % stage.cols * out.width * 4;
                auto dst = out.rgba.data() + size_t(y) * out.width * 4;
                std::memcpy(dst, src, out.width * 4);
                for (unsigned x = 0; x < out.width; ++x, dst += 4)
                    if (unsigned a = dst[3]; a && a != 255)
                        for (int c = 0; c < 3; ++c)
                            dst[c] = static_cast<unsigned char>(std::min(255u, (dst[c] * 255u + a / 2) / a));
            }
        }
        return result;
    }
    Staging sync;
    void draw(std::span<PreviewMeshVertex const> data) {
        if (data.empty()) return;
        if (data.size_bytes() > std::numeric_limits<UINT>::max()) throw std::runtime_error("Preview mesh too large");
        UINT bytes = static_cast<UINT>(data.size_bytes());
        if (bytes > capacity) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = static_cast<UINT>(std::min<std::uint64_t>(std::numeric_limits<UINT>::max(), std::max<std::uint64_t>(bytes, std::uint64_t(capacity) + capacity / 2 + 4096))); desc.Usage = D3D11_USAGE_DYNAMIC; desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            check(device->CreateBuffer(&desc, nullptr, vertices.ReleaseAndGetAddressOf()), "vertex buffer");
            capacity = desc.ByteWidth;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "vertex upload");
        std::memcpy(mapped.pData, data.data(), bytes);
        ctx->Unmap(vertices.Get(), 0);
        UINT stride = sizeof(PreviewMeshVertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, vertices.GetAddressOf(), &stride, &offset);
        ctx->IASetInputLayout(layout.Get()); ctx->VSSetShader(vertexShader.Get(),nullptr,0);
        passes(UINT(data.size()),skinTranslucent || std::any_of(data.begin(),data.end(),[](auto const& vertex){
            auto alpha=vertex.color>>24; return alpha>0 && alpha<255;
        }));
    }
};

PreviewDepthRenderer::PreviewDepthRenderer() : impl(std::make_unique<Impl>()) {}
PreviewDepthRenderer::~PreviewDepthRenderer() = default;
std::uint64_t PreviewDepthRenderer::skinUploadCount() const { return impl->skinUploads; }
std::uint64_t PreviewDepthRenderer::geometryUploadCount() const { return impl->rigUploads; }
std::uint64_t PreviewDepthRenderer::targetAllocationCount() const { return impl->targetAllocations; }
TextureImage PreviewDepthRenderer::renderRigged(PreviewRigDraw const& draw, unsigned w, unsigned h) {
    auto images = renderRiggedBatch({&draw, 1}, w, h);
    return std::move(images.front());
}
std::vector<TextureImage> PreviewDepthRenderer::renderRiggedBatch(std::span<PreviewRigDraw const> draws, unsigned w,
                                                                  unsigned h) {
    impl->batch(draws, w, h, impl->sync);
    return impl->read(impl->sync, false);
}
bool PreviewDepthRenderer::submitRiggedBatch(std::span<PreviewRigDraw const> draws, unsigned w, unsigned h) {
    if (impl->pending == 2) return false;
    impl->batch(draws, w, h, impl->stages[(impl->head + impl->pending) % 2]);
    impl->ctx->Flush();
    ++impl->pending;
    return true;
}
std::vector<TextureImage> PreviewDepthRenderer::pollRiggedBatch() {
    if (!impl->pending) return {};
    auto result = impl->read(impl->stages[impl->head], true);
    if (!result.empty()) {
        impl->head ^= 1;
        --impl->pending;
    }
    return result;
}
void PreviewDepthRenderer::discardPendingBatches() {
    impl->pending = 0;
    impl->head = 0;
}
void PreviewDepthRenderer::clearFrame() {
    auto& g = *impl;
    if (!g.width && !g.height && !g.atlas && !g.vertices && !g.color) return;
    ID3D11ShaderResourceView* emptyAtlas = nullptr;
    g.ctx->PSSetShaderResources(0, 1, &emptyAtlas);
    g.ctx->VSSetShaderResources(1, 1, &emptyAtlas);
    ID3D11Buffer* emptyBuffer = nullptr;
    UINT zero = 0;
    g.ctx->IASetVertexBuffers(0, 1, &emptyBuffer, &zero, &zero);
    g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    g.atlas.Reset();
    g.skins.clear(); g.rigs.clear(); g.sync={}; g.stages[0]={}; g.stages[1]={}; discardPendingBatches();
    g.palette.Reset(); g.paletteView.Reset(); g.paletteRows=0;
    g.vertices.Reset();
    g.capacity = 0;
    g.target.Reset();
    g.depth.Reset();
    g.color.Reset();
    g.readback.Reset();
    g.width = 0;
    g.height = 0;
}
TextureImage PreviewDepthRenderer::render(PreviewMesh const& mesh, unsigned side) {
    return render(mesh, side, side);
}
TextureImage PreviewDepthRenderer::render(PreviewMesh const& mesh, unsigned width, unsigned height) {
    auto& g = *impl;
    g.resize(width, height);
    D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1}; g.ctx->RSSetViewports(1,&vp);
    D3D11_RECT clip{0,0,LONG(width),LONG(height)};
    g.ctx->RSSetScissorRects(1,&clip);
    g.bindSkin(mesh.skin);
    g.ctx->OMSetRenderTargets(1, g.target.GetAddressOf(), g.depth.Get());
    constexpr float clear[4]{};
    g.ctx->ClearRenderTargetView(g.target.Get(), clear);
    g.ctx->ClearDepthStencilView(g.depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    g.draw(mesh.vertices);
    g.ctx->OMSetRenderTargets(0, nullptr, nullptr);
    g.ctx->CopyResource(g.readback.Get(), g.color.Get());
    TextureImage out;
    out.width = width;
    out.height = height;
    out.rgba.resize(size_t(width) * height * 4);
    D3D11_MAPPED_SUBRESOURCE pixels{};
    check(g.ctx->Map(g.readback.Get(), 0, D3D11_MAP_READ, 0, &pixels), "frame readback");
    for (UINT row = 0; row < height; ++row) {
        auto src = static_cast<unsigned char const*>(pixels.pData) + size_t(row) * pixels.RowPitch;
        std::memcpy(out.rgba.data() + size_t(row) * width * 4, src, size_t(width) * 4);
    }
    g.ctx->Unmap(g.readback.Get(), 0);

    for (size_t i = 0; i < out.rgba.size(); i += 4) {
        unsigned a = out.rgba[i+3];
        if (a && a != 255) for (size_t c = 0; c < 3; ++c)
            out.rgba[i+c] = static_cast<unsigned char>(std::min(255u, (out.rgba[i+c]*255u+a/2)/a));
    }
    return out;
}
}
