#pragma once
#include "scene-bsp.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

// Offscreen engine surface for the original 2012 client. The camera and
// model transforms come from the active map, prior to HUD_Redraw.
namespace Scene2012 {
using Microsoft::WRL::ComPtr;
struct Graphics {
    static constexpr UINT width=1280, height=720;
    using Texture=ComPtr<ID3D11ShaderResourceView>;
    struct Mesh {
        std::vector<Texture> images;
        Texture light;
        ComPtr<ID3D11Buffer> buffer;
        struct Range { unsigned base, count, texture; };
        std::vector<Range> ranges;
        UINT capacity=0;
        bool animated=false;
    };
    struct Frame {
        float eye[3], focalX;
        float front[3], focalY;
        float right[3], sky;
        float up[3], lightScale;
    };
    static_assert(sizeof(Frame)==64 && sizeof(Vertex)==32);
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> color, depth, readout;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> z;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> uniforms;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> tile, clamp;
    Texture white;
    Mesh world, skybox;
    Frame constants{};
    static void ok(HRESULT hr,const char *stage) {
        if (FAILED(hr)) {
            std::printf("View: graphics failed at %s status=%08lx\n",stage,static_cast<unsigned long>(hr));
            throw "Direct3D 11 surface unavailable";
        }
    }
    static ComPtr<ID3DBlob> code(const char *main,const char *profile) {
        const char shader[]=R"(
cbuffer ViewParams : register(b0) {
    float3 eye; float focalX;
    float3 front; float focalY;
    float3 right; float sky;
    float3 up; float lightScale;
};
struct Input {float3 p:POSITION; float2 st:TEXCOORD0; float2 lm:TEXCOORD1; float4 color:COLOR;};
struct Pixel {float4 p:SV_POSITION; float2 st:TEXCOORD0; float2 lm:TEXCOORD1; float4 color:COLOR;};
Pixel vertexMain(Input i) {
    Pixel o;
    float3 p=sky>0.5 ? i.p : i.p-eye;
    float d=dot(p,front);
    o.p=float4(dot(p,right)*focalX,dot(p,up)*focalY,sky>0.5 ? 0.999999*d : (d-2.0)*(25000.0/24998.0),d);
    o.st=i.st; o.lm=i.lm; o.color=i.color;
    return o;
}
Texture2D baseMap:register(t0);
Texture2D lightMap:register(t1);
SamplerState baseSampler:register(s0);
SamplerState lightSampler:register(s1);
float4 fragmentMain(Pixel i) : SV_TARGET {
    float4 surface=baseMap.Sample(baseSampler,i.st);
    clip(surface.a-0.46);
    float3 light=lightMap.Sample(lightSampler,i.lm).rgb;
    return float4(surface.rgb*saturate(light*lightScale)*i.color.rgb,1);
}
)";
        ComPtr<ID3DBlob> compiled, errors;
        const HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,main,profile,
                                     D3DCOMPILE_ENABLE_STRICTNESS,0,&compiled,&errors);
        if (FAILED(hr) && errors) std::printf("View: shader %.250s\n",static_cast<const char *>(errors->GetBufferPointer()));
        ok(hr,main);
        return compiled;
    }
    Texture texture(const Image &im,bool mipmap) {
        if (im.width<1 || im.width>4096 || im.height<1 || im.height>4096 ||
            im.rgba.size()!=unsigned(im.width*im.height*4)) throw "Invalid scene texture";
        D3D11_TEXTURE2D_DESC spec{};
        spec.Width=im.width; spec.Height=im.height;
        spec.ArraySize=spec.SampleDesc.Count=1;
        spec.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        spec.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if (mipmap) {
            spec.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
            spec.BindFlags|=D3D11_BIND_RENDER_TARGET;
        } else spec.MipLevels=1;
        ComPtr<ID3D11Texture2D> sheet;
        ok(device->CreateTexture2D(&spec,nullptr,&sheet),"texture");
        context->UpdateSubresource(sheet.Get(),0,nullptr,im.rgba.data(),im.width*4,0);
        Texture image;
        ok(device->CreateShaderResourceView(sheet.Get(),nullptr,&image),"texture view");
        if (mipmap) context->GenerateMips(image.Get());
        return image;
    }
    void upload(Mesh &mesh,const Geometry &source) {
        UINT n=0;
        mesh.ranges.clear();
        for (const auto &b:source.batches) {
            if (b.texture>=mesh.images.size() || b.triangles.size()%3 || b.triangles.size()>1000000-n)
                throw "Invalid draw batch";
            const auto count=static_cast<UINT>(b.triangles.size());
            if (count) mesh.ranges.push_back({n,count,b.texture});
            n+=count;
        }
        if (!n) return;
        if (n>mesh.capacity) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=n*sizeof(Vertex);
            desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            desc.Usage=D3D11_USAGE_DYNAMIC;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            ok(device->CreateBuffer(&desc,nullptr,mesh.buffer.ReleaseAndGetAddressOf()),"triangles");
            mesh.capacity=n;
        }
        D3D11_MAPPED_SUBRESOURCE mapping{};
        ok(context->Map(mesh.buffer.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapping),"vertex upload");
        auto *p=static_cast<Vertex *>(mapping.pData);
        for (const auto &b:source.batches) if (!b.triangles.empty()) {
            std::memcpy(p,b.triangles.data(),sizeof(Vertex)*b.triangles.size());
            p+=b.triangles.size();
        }
        context->Unmap(mesh.buffer.Get(),0);
    }
    Mesh create(const Geometry &source) {
        Mesh mesh;
        for (const auto &image:source.textures) mesh.images.push_back(texture(image,true));
        mesh.light=source.lightmap.rgba.empty()?white:texture(source.lightmap,false);
        upload(mesh,source);
        return mesh;
    }
    Graphics(const Bytes &bsp,const Reader &read) {
        D3D_FEATURE_LEVEL level{};
        auto open=[&](D3D_DRIVER_TYPE type) {
            return D3D11CreateDevice(nullptr,type,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_SINGLETHREADED,
                nullptr,0,D3D11_SDK_VERSION,&device,&level,&context);
        };
        const auto hr=open(D3D_DRIVER_TYPE_HARDWARE);
        if (FAILED(hr)) ok(open(D3D_DRIVER_TYPE_WARP),"device");
        std::printf("View: D3D11 %s level=%x\n",FAILED(hr)?"WARP":"GPU",unsigned(level));
        D3D11_TEXTURE2D_DESC spec{};
        spec.Width=width; spec.Height=height;
        spec.MipLevels=spec.ArraySize=spec.SampleDesc.Count=1;
        spec.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        spec.BindFlags=D3D11_BIND_RENDER_TARGET;
        ok(device->CreateTexture2D(&spec,nullptr,&color),"color");
        ok(device->CreateRenderTargetView(color.Get(),nullptr,&target),"target");
        spec.Usage=D3D11_USAGE_STAGING; spec.BindFlags=0; spec.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ok(device->CreateTexture2D(&spec,nullptr,&readout),"readback");
        spec.Usage=D3D11_USAGE_DEFAULT; spec.BindFlags=D3D11_BIND_DEPTH_STENCIL; spec.CPUAccessFlags=0;
        spec.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
        ok(device->CreateTexture2D(&spec,nullptr,&depth),"depth");
        ok(device->CreateDepthStencilView(depth.Get(),nullptr,&z),"depth view");
        D3D11_RASTERIZER_DESC state{};
        state.FillMode=D3D11_FILL_SOLID; state.CullMode=D3D11_CULL_NONE; state.DepthClipEnable=TRUE;
        ok(device->CreateRasterizerState(&state,&raster),"raster state");
        D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};
        context->RSSetState(raster.Get());
        context->RSSetViewports(1,&viewport);
        context->OMSetRenderTargets(1,target.GetAddressOf(),z.Get());
        auto v=code("vertexMain","vs_4_0"), f=code("fragmentMain","ps_4_0");
        ok(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs),"vertex shader");
        ok(device->CreatePixelShader(f->GetBufferPointer(),f->GetBufferSize(),nullptr,&ps),"pixel shader");
        const D3D11_INPUT_ELEMENT_DESC fields[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,28,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        ok(device->CreateInputLayout(fields,4,v->GetBufferPointer(),v->GetBufferSize(),&layout),"input layout");
        D3D11_BUFFER_DESC cb{};
        cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER; cb.ByteWidth=sizeof(Frame);
        ok(device->CreateBuffer(&cb,nullptr,&uniforms),"view parameters");
        context->VSSetConstantBuffers(0,1,uniforms.GetAddressOf());
        context->PSSetConstantBuffers(0,1,uniforms.GetAddressOf());
        context->VSSetShader(vs.Get(),nullptr,0);
        context->PSSetShader(ps.Get(),nullptr,0);
        context->IASetInputLayout(layout.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_SAMPLER_DESC sample{};
        sample.Filter=D3D11_FILTER_ANISOTROPIC; sample.MaxAnisotropy=8;
        sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        sample.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sample.MaxLOD=D3D11_FLOAT32_MAX;
        ok(device->CreateSamplerState(&sample,&tile),"texture filter");
        sample.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sample.AddressU=sample.AddressV=sample.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        ok(device->CreateSamplerState(&sample,&clamp),"lightmap filter");
        context->PSSetSamplers(1,1,clamp.GetAddressOf());
        white=texture({1,1,{255,255,255,255}},false);
        world=create(buildWorld(bsp,read));
        skybox=create(buildSky(read));
        std::printf("View: textures=%zu triangles=%u sky=%zu\n",world.images.size(),world.capacity/3,skybox.images.size());
    }
    void draw(const Mesh &mesh,bool sky=false,float lightScale=1.f) {
        if (mesh.ranges.empty()) return;
        constants.sky=sky?1.f:0.f;
        constants.lightScale=lightScale;
        context->UpdateSubresource(uniforms.Get(),0,nullptr,&constants,0,0);
        context->PSSetSamplers(0,1,sky?clamp.GetAddressOf():tile.GetAddressOf());
        context->PSSetShaderResources(1,1,mesh.light.GetAddressOf());
        const UINT stride=sizeof(Vertex), offset=0;
        context->IASetVertexBuffers(0,1,mesh.buffer.GetAddressOf(),&stride,&offset);
        for (const auto &b:mesh.ranges) {
            context->PSSetShaderResources(0,1,mesh.images[b.texture].GetAddressOf());
            context->Draw(b.count,b.base);
        }
    }
    void begin(const float *eye,const float *front,const float *right,const float *up,float fov) {
        if (!(fov>10 && fov<165)) throw "Unknown field of view";
        std::copy_n(eye,3,constants.eye); std::copy_n(front,3,constants.front);
        std::copy_n(right,3,constants.right); std::copy_n(up,3,constants.up);
        constants.focalX=1.f/std::tan(fov*0.00872664626f);
        constants.focalY=constants.focalX*width/height;
        constexpr float clear[4]={0,0,0,1};
        context->ClearRenderTargetView(target.Get(),clear);
        context->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1.f,0);
        draw(skybox,true);
        draw(world,false,2.f);
    }
    void drawViewModel(const Mesh &mesh) {
        // GoldSrc draws the view entity separately so it cannot intersect
        // nearby walls. Keep the original horizontal weapon projection.
        context->ClearDepthStencilView(z.Get(),D3D11_CLEAR_DEPTH,1.f,0);
        draw(mesh);
    }
    void finish(std::uint32_t *pixels) {
        context->CopyResource(readout.Get(),color.Get());
        D3D11_MAPPED_SUBRESOURCE frame{};
        ok(context->Map(readout.Get(),0,D3D11_MAP_READ,0,&frame),"frame readback");
        for (unsigned y=0;y<height;++y)
            std::memcpy(pixels+y*width,static_cast<unsigned char *>(frame.pData)+y*frame.RowPitch,width*4);
        context->Unmap(readout.Get(),0);
    }
};
}
