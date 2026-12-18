// language: C++
// file: framework/preview/esp_model.cpp
// target: Windows x64, DirectX 11, ImGui 1.91
// note: the model blob is embedded as RCDATA id 1 by framework/preview/mio.rc
#include "esp_model.h"

#include "../../roblox/features.hpp"
#include "../../roblox/sdk.hpp"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <objbase.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace esp_model
{
	namespace
	{
		// ------------------------------------------------------------------
		// blob layout
		// ------------------------------------------------------------------
		//
		// mio.blob is a flat, aligned bake of one glTF scene: a static vertex
		// stream, a 32-bit index stream, the node graph, the joint palette with
		// inverse bind matrices, per-primitive material descriptors, animation
		// channels, then the textures as encoded PNG/JPEG blobs. Parsing is
		// pointer-walking only — nothing is copied except what D3D needs.

		struct prim_t
		{
			unsigned start = 0;
			unsigned count = 0;
			int tex = -1;
			int opac = -1;
			unsigned blend = 0;
			unsigned cull_none = 0;
			float color[4] = { 1.f, 1.f, 1.f, 1.f };
		};

		struct chan_t
		{
			unsigned node = 0;
			unsigned path = 0;
			unsigned keys = 0;
			unsigned comps = 0;
			const float* times = nullptr;
			const float* values = nullptr;
		};

		struct cbuffer_t
		{
			float viewproj[16];
			float color[4];
			float flags[4];
			float eye[4];
			float glow[4];
			float bones[256][16];
		};
		static_assert(sizeof(cbuffer_t) == 16512, "constant buffer must match the shader layout");

		// ------------------------------------------------------------------
		// renderer state
		// ------------------------------------------------------------------

		struct state
		{
			bool tried = false;
			bool ok = false;

			ID3D11Device* dev = nullptr;
			ID3D11DeviceContext* ctx = nullptr;
			ID3D11Buffer* vb = nullptr;
			ID3D11Buffer* ib = nullptr;
			ID3D11Buffer* cbuf = nullptr;
			ID3D11VertexShader* vs = nullptr;
			ID3D11PixelShader* ps = nullptr;
			ID3D11InputLayout* layout = nullptr;
			ID3D11RasterizerState* rs_back = nullptr;
			ID3D11RasterizerState* rs_none = nullptr;
			ID3D11BlendState* blend = nullptr;
			ID3D11DepthStencilState* ds_on = nullptr;
			ID3D11DepthStencilState* ds_off = nullptr;
			ID3D11SamplerState* samp = nullptr;
			ID3D11ShaderResourceView* white = nullptr;
			ID3D11ShaderResourceView** srvs = nullptr;
			int* mask_red = nullptr;
			ID3D11Texture2D* depth_tex = nullptr;
			ID3D11DepthStencilView* dsv = nullptr;
			UINT depth_w = 0;
			UINT depth_h = 0;

			unsigned vert_n = 0;
			unsigned index_n = 0;
			unsigned vert_bytes = 0;
			unsigned idx_bytes = 0;
			int node_n = 0;
			int joint_n = 0;
			int prim_n = 0;
			int chan_n = 0;
			int tex_n = 0;
			float duration = 0.f;

			int* parent = nullptr;
			float* def_trs = nullptr;
			float* local = nullptr;
			float* world = nullptr;
			int* done = nullptr;
			int* joint_node = nullptr;
			float* ibm = nullptr;
			prim_t* prims = nullptr;
			chan_t* chans = nullptr;
			const unsigned char* cpu_verts = nullptr;
			const unsigned* cpu_idx = nullptr;

			unsigned char* vert_on = nullptr;
			float* joint_x = nullptr;
			float* joint_y = nullptr;
			unsigned char* joint_hit = nullptr;

			float bones[256][16] = {};
			bool bones_ready = false;

			bool cam_ready = false;
			int cam_up = 1;
			float cam_center[3] = {};
			float cam_dir[3] = {};
			float zn = 0.05f;
			float zf = 50.f;

			float vp[16] = {};
			float eye[3] = {};
			bool frame_ok = false;

			bool box_ok = false;
			float box_l = 0.f, box_t = 0.f, box_r = 0.f, box_b = 0.f;

			bool obb_ok = false;
			ImVec2 obb[8];

			float alpha = 1.f;
			float time = 0.f;
		};

		state g;

		// ------------------------------------------------------------------
		// matrix math — row-major, translation in [3] / [7] / [11]
		// ------------------------------------------------------------------

		void mat_ident(float* m)
		{
			std::memset(m, 0, sizeof(float) * 16);
			m[0] = m[5] = m[10] = m[15] = 1.f;
		}

		void mat_mul(float* out, const float* a, const float* b)
		{
			float r[16];
			for (int row = 0; row < 4; ++row)
				for (int col = 0; col < 4; ++col)
					r[row * 4 + col] =
						a[row * 4 + 0] * b[0 * 4 + col] +
						a[row * 4 + 1] * b[1 * 4 + col] +
						a[row * 4 + 2] * b[2 * 4 + col] +
						a[row * 4 + 3] * b[3 * 4 + col];
			std::memcpy(out, r, sizeof(r));
		}

		void mat_trs(float* m, const float* t)
		{
			float x = t[3], y = t[4], z = t[5], w = t[6];
			const float len = std::sqrt(x * x + y * y + z * z + w * w);
			if (len > 1e-8f)
			{
				x /= len; y /= len; z /= len; w /= len;
			}
			const float xx = x * x, yy = y * y, zz = z * z;
			const float xy = x * y, xz = x * z, yz = y * z;
			const float wx = w * x, wy = w * y, wz = w * z;

			m[0] = 1.f - 2.f * (yy + zz); m[1] = 2.f * (xy - wz);       m[2] = 2.f * (xz + wy);       m[3] = t[0];
			m[4] = 2.f * (xy + wz);       m[5] = 1.f - 2.f * (xx + zz); m[6] = 2.f * (yz - wx);       m[7] = t[1];
			m[8] = 2.f * (xz - wy);       m[9] = 2.f * (yz + wx);       m[10] = 1.f - 2.f * (xx + yy); m[11] = t[2];
			m[12] = 0.f; m[13] = 0.f; m[14] = 0.f; m[15] = 1.f;

			const float sx = t[7], sy = t[8], sz = t[9];
			m[0] *= sx; m[4] *= sx; m[8] *= sx;
			m[1] *= sy; m[5] *= sy; m[9] *= sy;
			m[2] *= sz; m[6] *= sz; m[10] *= sz;
		}

		void cross3(float* o, const float* a, const float* b)
		{
			o[0] = a[1] * b[2] - a[2] * b[1];
			o[1] = a[2] * b[0] - a[0] * b[2];
			o[2] = a[0] * b[1] - a[1] * b[0];
		}

		float dot3(const float* a, const float* b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

		// ------------------------------------------------------------------
		// shaders
		// ------------------------------------------------------------------

		const char* k_vs =
			"cbuffer CB : register(b0) {"
			" row_major float4x4 ViewProj;"
			" float4 Color;"
			" float4 Flags;"
			" float4 Eye;"
			" float4 Glow;"
			" row_major float4x4 Bones[256];"
			"};"
			"struct VSIn {"
			" float3 pos : POSITION;"
			" float3 nrm : NORMAL;"
			" float2 uv : TEXCOORD0;"
			" uint4 joints : BLENDINDICES;"
			" float4 w : BLENDWEIGHT;"
			"};"
			"struct VSOut {"
			" float4 pos : SV_Position;"
			" float2 uv : TEXCOORD0;"
			" float3 nrm : TEXCOORD1;"
			" float3 wpos : TEXCOORD2;"
			"};"
			"VSOut main(VSIn i) {"
			" float4 p = float4(i.pos, 1.0);"
			" float4 s = 0;"
			" float3 sn = 0;"
			" [unroll] for (int k = 0; k < 4; k++) {"
			"  s += i.w[k] * mul(Bones[i.joints[k]], p);"
			"  sn += i.w[k] * mul((float3x3)Bones[i.joints[k]], i.nrm);"
			" }"
			" VSOut o;"
			" o.pos = mul(ViewProj, s);"
			" o.uv = i.uv;"
			" o.nrm = sn;"
			" o.wpos = s.xyz;"
			" return o;"
			"}";

		const char* k_ps =
			"cbuffer CB : register(b0) {"
			" row_major float4x4 ViewProj;"
			" float4 Color;"
			" float4 Flags;"
			" float4 Eye;"
			" float4 Glow;"
			"};"
			"struct VSOut {"
			" float4 pos : SV_Position;"
			" float2 uv : TEXCOORD0;"
			" float3 nrm : TEXCOORD1;"
			" float3 wpos : TEXCOORD2;"
			"};"
			"Texture2D Albedo : register(t0);"
			"Texture2D Opacity : register(t1);"
			"SamplerState Samp : register(s0);"
			"float4 main(VSOut i) : SV_Target {"
			" if (Flags.w > 0.5) {"
			"  float3 n = i.nrm;"
			"  float nl = dot(n, n);"
			"  n = nl > 1e-8 ? n * rsqrt(nl) : float3(0.0, 1.0, 0.0);"
			"  float3 vd = Eye.xyz - i.wpos;"
			"  float vl = dot(vd, vd);"
			"  vd = vl > 1e-8 ? vd * rsqrt(vl) : float3(0.0, 0.0, 1.0);"
			"  float nd = saturate(dot(n, vd));"
			"  float rim = pow(saturate(1.0 - nd), Glow.w);"
			"  float3 body = Color.rgb * (0.55 + 0.45 * nd);"
			"  float3 rgb = saturate(body + Glow.rgb * rim);"
			"  return float4(rgb, Color.a);"
			" }"
			" float3 rgb = Color.rgb;"
			" float a = Color.a;"
			" if (Flags.x > 0.5) rgb *= Albedo.Sample(Samp, i.uv).rgb;"
			" if (Flags.y > 0.5) {"
			"  float4 o = Opacity.Sample(Samp, i.uv);"
			"  a *= (Flags.z > 0.5) ? o.r : o.a;"
			" }"
			" return float4(rgb, a);"
			"}";

		// ------------------------------------------------------------------
		// init
		// ------------------------------------------------------------------

		bool make_srv(const unsigned char* px, UINT w, UINT h, ID3D11ShaderResourceView** out)
		{
			D3D11_TEXTURE2D_DESC td = {};
			td.Width = w;
			td.Height = h;
			td.MipLevels = 1;
			td.ArraySize = 1;
			td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_IMMUTABLE;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

			D3D11_SUBRESOURCE_DATA sub = {};
			sub.pSysMem = px;
			sub.SysMemPitch = w * 4;

			ID3D11Texture2D* tex = nullptr;
			if (g.dev->CreateTexture2D(&td, &sub, &tex) != S_OK)
				return false;
			const HRESULT hr = g.dev->CreateShaderResourceView(tex, nullptr, out);
			tex->Release();
			return hr == S_OK;
		}

		bool decode_texture(const unsigned char* data, unsigned size, ID3D11ShaderResourceView** out, int* red_mask)
		{
			*red_mask = 1;
			*out = nullptr;
			if (!data || size == 0)
				return false;

			IWICImagingFactory* factory = nullptr;
			if (CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
				IID_PPV_ARGS(&factory)) != S_OK || !factory)
				return false;

			IWICStream* stream = nullptr;
			IWICBitmapDecoder* dec = nullptr;
			IWICBitmapFrameDecode* frame = nullptr;
			IWICFormatConverter* conv = nullptr;
			unsigned char* px = nullptr;
			UINT w = 0, h = 0;

			if (factory->CreateStream(&stream) == S_OK &&
				stream->InitializeFromMemory(const_cast<BYTE*>(data), size) == S_OK &&
				factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &dec) == S_OK &&
				dec->GetFrame(0, &frame) == S_OK &&
				factory->CreateFormatConverter(&conv) == S_OK &&
				conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.f,
					WICBitmapPaletteTypeCustom) == S_OK &&
				conv->GetSize(&w, &h) == S_OK && w > 0 && h > 0)
			{
				px = static_cast<unsigned char*>(std::malloc(static_cast<size_t>(w) * h * 4));
				if (px && conv->CopyPixels(nullptr, w * 4, w * h * 4, px) != S_OK)
				{
					std::free(px);
					px = nullptr;
				}
			}

			if (conv) conv->Release();
			if (frame) frame->Release();
			if (dec) dec->Release();
			if (stream) stream->Release();
			factory->Release();

			if (!px)
				return false;

			// Some masks are authored as red-channel-only ORM-style atlases.
			// Detect that once here so the pixel shader knows which channel to read.
			int red = 1;
			const unsigned n = w * h;
			unsigned step = n / 2048u;
			if (step < 1)
				step = 1;
			for (unsigned i = 0; i < n; i += step)
			{
				if (px[i * 4 + 3] < 250)
				{
					red = 0;
					break;
				}
			}
			*red_mask = red;

			const bool made = make_srv(px, w, h, out);
			std::free(px);
			return made;
		}

		bool init()
		{
			if (g.tried)
				return g.ok;
			g.tried = true;

			HRSRC hrs = FindResourceW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), RT_RCDATA);
			if (!hrs)
				return false;
			HGLOBAL hg = LoadResource(GetModuleHandleW(nullptr), hrs);
			const DWORD sz = SizeofResource(GetModuleHandleW(nullptr), hrs);
			const unsigned char* blob = static_cast<const unsigned char*>(LockResource(hg));
			if (!blob || sz < 36 || std::memcmp(blob, "MIO1", 4) != 0)
				return false;

			const unsigned char* p = blob + 4;
			const unsigned char* end = blob + sz;

			auto ru32 = [&]() -> unsigned {
				unsigned v = 0;
				if (p + 4 <= end) std::memcpy(&v, p, 4);
				p += 4;
				return v;
			};
			auto ri32 = [&]() -> int {
				int v = 0;
				if (p + 4 <= end) std::memcpy(&v, p, 4);
				p += 4;
				return v;
			};
			auto rf32 = [&]() -> float {
				float v = 0.f;
				if (p + 4 <= end) std::memcpy(&v, p, 4);
				p += 4;
				return v;
			};

			g.vert_n = ru32();
			g.index_n = ru32();
			g.node_n = static_cast<int>(ru32());
			g.joint_n = static_cast<int>(ru32());
			g.prim_n = static_cast<int>(ru32());
			g.chan_n = static_cast<int>(ru32());
			g.tex_n = static_cast<int>(ru32());
			g.duration = rf32();

			if (g.vert_n == 0 || g.index_n == 0 || g.node_n <= 0 || g.joint_n <= 0 ||
				g.joint_n > 256 || g.prim_n <= 0)
				return false;

			const unsigned char* vert_ptr = p;
			g.vert_bytes = g.vert_n * 52u;
			if (p + g.vert_bytes > end)
				return false;
			p += g.vert_bytes;

			const unsigned char* idx_ptr = p;
			g.idx_bytes = g.index_n * 4u;
			if (p + g.idx_bytes > end)
				return false;
			p += g.idx_bytes;

			const size_t nodes = static_cast<size_t>(g.node_n);
			const size_t joints = static_cast<size_t>(g.joint_n);
			const size_t prims = static_cast<size_t>(g.prim_n);
			const size_t chans = static_cast<size_t>(g.chan_n);

			g.parent = static_cast<int*>(std::malloc(sizeof(int) * nodes));
			g.def_trs = static_cast<float*>(std::malloc(sizeof(float) * nodes * 10));
			g.local = static_cast<float*>(std::malloc(sizeof(float) * nodes * 10));
			g.world = static_cast<float*>(std::malloc(sizeof(float) * nodes * 16));
			g.done = static_cast<int*>(std::malloc(sizeof(int) * nodes));
			g.joint_node = static_cast<int*>(std::malloc(sizeof(int) * joints));
			g.ibm = static_cast<float*>(std::malloc(sizeof(float) * joints * 16));
			g.prims = static_cast<prim_t*>(std::malloc(sizeof(prim_t) * prims));
			g.chans = static_cast<chan_t*>(std::malloc(sizeof(chan_t) * (chans > 0 ? chans : 1)));
			if (!g.parent || !g.def_trs || !g.local || !g.world || !g.done ||
				!g.joint_node || !g.ibm || !g.prims || !g.chans)
				return false;

			for (int i = 0; i < g.node_n; ++i)
			{
				g.parent[i] = ri32();
				for (int k = 0; k < 10; ++k)
					g.def_trs[i * 10 + k] = rf32();
			}
			for (int i = 0; i < g.joint_n; ++i)
			{
				g.joint_node[i] = ri32();
				for (int k = 0; k < 16; ++k)
					g.ibm[i * 16 + k] = rf32();
			}
			for (int i = 0; i < g.prim_n; ++i)
			{
				g.prims[i].start = ru32();
				g.prims[i].count = ru32();
				g.prims[i].tex = ri32();
				g.prims[i].opac = ri32();
				g.prims[i].blend = ru32();
				g.prims[i].cull_none = ru32();
				for (int k = 0; k < 4; ++k)
					g.prims[i].color[k] = rf32();
			}
			for (int i = 0; i < g.chan_n; ++i)
			{
				g.chans[i].node = ru32();
				g.chans[i].path = ru32();
				g.chans[i].keys = ru32();
				g.chans[i].comps = g.chans[i].path == 1 ? 4u : 3u;
				const unsigned nk = g.chans[i].keys;
				const unsigned nc = g.chans[i].comps;
				if (p + (nk + nk * nc) * 4u > end)
					return false;
				g.chans[i].times = reinterpret_cast<const float*>(p);
				p += nk * 4u;
				g.chans[i].values = reinterpret_cast<const float*>(p);
				p += nk * nc * 4u;
			}
			if (p > end)
				return false;

			g.cpu_verts = vert_ptr;
			g.cpu_idx = reinterpret_cast<const unsigned*>(idx_ptr);

			// Which vertices are actually referenced by a drawable primitive —
			// the box comes from those only, so stray hull vertices never inflate it.
			g.vert_on = static_cast<unsigned char*>(std::calloc(g.vert_n, 1));
			if (!g.vert_on)
				return false;
			for (int i = 0; i < g.prim_n; ++i)
			{
				if (g.prims[i].tex < 0)
					continue;
				const unsigned start = g.prims[i].start;
				const unsigned count = g.prims[i].count;
				if (start + count > g.index_n)
					continue;
				for (unsigned k = 0; k < count; ++k)
				{
					const unsigned vi = g.cpu_idx[start + k];
					if (vi < g.vert_n)
						g.vert_on[vi] = 1;
				}
			}

			g.joint_x = static_cast<float*>(std::malloc(sizeof(float) * joints));
			g.joint_y = static_cast<float*>(std::malloc(sizeof(float) * joints));
			g.joint_hit = static_cast<unsigned char*>(std::calloc(joints, 1));
			if (!g.joint_x || !g.joint_y || !g.joint_hit)
				return false;

			// The overlay's own device: ImGui_ImplDX11_Data starts with the
			// device and the immediate context, so read them straight off the
			// backend pointer instead of creating a second device.
			void* user = ImGui::GetIO().BackendRendererUserData;
			if (!user)
				return false;
			std::memcpy(&g.dev, user, sizeof(g.dev));
			std::memcpy(&g.ctx, static_cast<char*>(user) + sizeof(g.dev), sizeof(g.ctx));
			if (!g.dev || !g.ctx)
				return false;

			// --- shaders
			ID3DBlob* vs_blob = nullptr;
			ID3DBlob* err = nullptr;
			if (FAILED(D3DCompile(k_vs, std::strlen(k_vs), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vs_blob, &err)))
			{
				if (err) err->Release();
				return false;
			}
			if (err) { err->Release(); err = nullptr; }

			if (g.dev->CreateVertexShader(vs_blob->GetBufferPointer(), vs_blob->GetBufferSize(), nullptr, &g.vs) != S_OK)
			{
				vs_blob->Release();
				return false;
			}

			D3D11_INPUT_ELEMENT_DESC ild[] = {
				{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			};
			const bool layout_ok = g.dev->CreateInputLayout(ild, 5, vs_blob->GetBufferPointer(),
				vs_blob->GetBufferSize(), &g.layout) == S_OK;
			vs_blob->Release();
			if (!layout_ok)
				return false;

			ID3DBlob* ps_blob = nullptr;
			if (FAILED(D3DCompile(k_ps, std::strlen(k_ps), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &ps_blob, &err)))
			{
				if (err) err->Release();
				return false;
			}
			if (err) { err->Release(); err = nullptr; }
			const bool ps_ok = g.dev->CreatePixelShader(ps_blob->GetBufferPointer(), ps_blob->GetBufferSize(), nullptr, &g.ps) == S_OK;
			ps_blob->Release();
			if (!ps_ok)
				return false;

			// --- geometry
			D3D11_BUFFER_DESC bd = {};
			bd.ByteWidth = g.vert_bytes;
			bd.Usage = D3D11_USAGE_IMMUTABLE;
			bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			D3D11_SUBRESOURCE_DATA srd = {};
			srd.pSysMem = vert_ptr;
			if (g.dev->CreateBuffer(&bd, &srd, &g.vb) != S_OK)
				return false;

			bd.ByteWidth = g.idx_bytes;
			bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
			srd.pSysMem = idx_ptr;
			if (g.dev->CreateBuffer(&bd, &srd, &g.ib) != S_OK)
				return false;

			bd.ByteWidth = sizeof(cbuffer_t);
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			srd.pSysMem = nullptr;
			if (g.dev->CreateBuffer(&bd, nullptr, &g.cbuf) != S_OK)
				return false;

			// --- states
			D3D11_RASTERIZER_DESC rd = {};
			rd.FillMode = D3D11_FILL_SOLID;
			rd.CullMode = D3D11_CULL_BACK;
			rd.FrontCounterClockwise = TRUE;
			rd.DepthClipEnable = TRUE;
			rd.ScissorEnable = TRUE;
			if (g.dev->CreateRasterizerState(&rd, &g.rs_back) != S_OK)
				return false;
			rd.CullMode = D3D11_CULL_NONE;
			if (g.dev->CreateRasterizerState(&rd, &g.rs_none) != S_OK)
				return false;

			D3D11_BLEND_DESC bld = {};
			bld.RenderTarget[0].BlendEnable = TRUE;
			bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
			bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
			bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			if (g.dev->CreateBlendState(&bld, &g.blend) != S_OK)
				return false;

			D3D11_DEPTH_STENCIL_DESC dsd = {};
			dsd.DepthEnable = TRUE;
			dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			dsd.DepthFunc = D3D11_COMPARISON_LESS;
			if (g.dev->CreateDepthStencilState(&dsd, &g.ds_on) != S_OK)
				return false;
			dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			if (g.dev->CreateDepthStencilState(&dsd, &g.ds_off) != S_OK)
				return false;

			D3D11_SAMPLER_DESC sd = {};
			sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
			sd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
			sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
			sd.MaxLOD = D3D11_FLOAT32_MAX;
			sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
			if (g.dev->CreateSamplerState(&sd, &g.samp) != S_OK)
				return false;

			// --- textures
			const unsigned char white_px[4] = { 255, 255, 255, 255 };
			if (!make_srv(white_px, 1, 1, &g.white))
				return false;

			const size_t tex_slots = static_cast<size_t>(g.tex_n > 0 ? g.tex_n : 1);
			g.srvs = static_cast<ID3D11ShaderResourceView**>(std::malloc(sizeof(void*) * tex_slots));
			g.mask_red = static_cast<int*>(std::malloc(sizeof(int) * tex_slots));
			if (!g.srvs || !g.mask_red)
				return false;
			for (size_t i = 0; i < tex_slots; ++i)
			{
				g.srvs[i] = nullptr;
				g.mask_red[i] = 0;
			}

			CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			for (int i = 0; i < g.tex_n; ++i)
			{
				const unsigned len = ru32();
				if (p + len > end)
					return false;
				const unsigned char* data = p;
				p += len;
				const int mis = static_cast<int>(p - blob) & 3;
				if (mis)
					p += 4 - mis;

				ID3D11ShaderResourceView* view = nullptr;
				int red = 0;
				if (decode_texture(data, len, &view, &red) && view)
				{
					g.srvs[i] = view;
					g.mask_red[i] = red;
				}
				else
				{
					g.white->AddRef();
					g.srvs[i] = g.white;
				}
			}

			for (int i = 0; i < 256; ++i)
				mat_ident(g.bones[i]);
			g.bones_ready = true;
			g.ok = true;
			return true;
		}

		// ------------------------------------------------------------------
		// animation + skinning
		// ------------------------------------------------------------------

		void pose(float time)
		{
			std::memcpy(g.local, g.def_trs, sizeof(float) * static_cast<size_t>(g.node_n) * 10);

			for (int i = 0; i < g.chan_n; ++i)
			{
				const chan_t& ch = g.chans[i];
				if (ch.node >= static_cast<unsigned>(g.node_n) || ch.keys == 0)
					continue;

				const int comps = static_cast<int>(ch.comps);
				const int off = ch.path == 0 ? 0 : ch.path == 1 ? 3 : 7;
				const float* times = ch.times;
				const float* values = ch.values;
				const int n = static_cast<int>(ch.keys);
				float out[4] = { 0.f, 0.f, 0.f, 0.f };

				if (n == 1 || time <= times[0])
				{
					std::memcpy(out, values, sizeof(float) * static_cast<size_t>(comps));
				}
				else if (time >= times[n - 1])
				{
					std::memcpy(out, values + static_cast<size_t>(n - 1) * comps, sizeof(float) * static_cast<size_t>(comps));
				}
				else
				{
					int lo = 0, hi = n - 1;
					while (hi - lo > 1)
					{
						const int mid = (lo + hi) >> 1;
						if (times[mid] <= time) lo = mid; else hi = mid;
					}
					const float dt = times[hi] - times[lo];
					const float u = dt > 1e-8f ? (time - times[lo]) / dt : 0.f;
					const float* a = values + static_cast<size_t>(lo) * comps;
					const float* b = values + static_cast<size_t>(hi) * comps;

					if (comps == 4)
					{
						// shortest-arc slerp for quaternion tracks
						float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
						float bx = b[0], by = b[1], bz = b[2], bw = b[3];
						if (dot < 0.f)
						{
							dot = -dot;
							bx = -bx; by = -by; bz = -bz; bw = -bw;
						}
						float w0, w1;
						if (dot > 0.9995f)
						{
							w0 = 1.f - u;
							w1 = u;
						}
						else
						{
							const float th = std::acos(dot);
							const float s = std::sin(th);
							w0 = std::sin((1.f - u) * th) / s;
							w1 = std::sin(u * th) / s;
						}
						out[0] = a[0] * w0 + bx * w1;
						out[1] = a[1] * w0 + by * w1;
						out[2] = a[2] * w0 + bz * w1;
						out[3] = a[3] * w0 + bw * w1;
					}
					else
					{
						for (int k = 0; k < comps; ++k)
							out[k] = a[k] * (1.f - u) + b[k] * u;
					}
				}

				for (int k = 0; k < comps; ++k)
					g.local[ch.node * 10 + off + k] = out[k];
			}

			for (int i = 0; i < g.node_n; ++i)
			{
				mat_ident(g.world + i * 16);
				g.done[i] = 0;
			}

			for (int pass = 0; pass < g.node_n; ++pass)
			{
				int progressed = 0;
				for (int i = 0; i < g.node_n; ++i)
				{
					if (g.done[i])
						continue;
					const int par = g.parent[i];
					if (par >= 0 && (par >= g.node_n || !g.done[par]))
						continue;

					float m[16];
					mat_trs(m, g.local + i * 10);
					if (par < 0)
						std::memcpy(g.world + i * 16, m, sizeof(m));
					else
						mat_mul(g.world + i * 16, g.world + par * 16, m);

					g.done[i] = 1;
					progressed = 1;
				}
				if (!progressed)
					break;
			}

			for (int j = 0; j < g.joint_n; ++j)
			{
				const int ni = g.joint_node[j];
				if (ni < 0 || ni >= g.node_n)
				{
					mat_ident(g.bones[j]);
					continue;
				}
				mat_mul(g.bones[j], g.world + ni * 16, g.ibm + j * 16);
			}
		}

		void joint_bounds(float* mn, float* mx)
		{
			mn[0] = mn[1] = mn[2] = 1e9f;
			mx[0] = mx[1] = mx[2] = -1e9f;
			for (int j = 0; j < g.joint_n; ++j)
			{
				const int ni = g.joint_node[j];
				if (ni < 0 || ni >= g.node_n)
					continue;
				const float* m = g.world + ni * 16;
				const float p[3] = { m[3], m[7], m[11] };
				for (int k = 0; k < 3; ++k)
				{
					if (p[k] < mn[k]) mn[k] = p[k];
					if (p[k] > mx[k]) mx[k] = p[k];
				}
			}
		}

		// ------------------------------------------------------------------
		// camera — framed once off the bind pose, then held
		// ------------------------------------------------------------------

		void build_camera(float vw, float vh)
		{
			pose(0.f);
			float mn[3], mx[3];
			joint_bounds(mn, mx);

			float ext[3] = { mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2] };
			for (int k = 0; k < 3; ++k)
				if (ext[k] < 0.01f)
					ext[k] = 0.01f;

			g.cam_up = 1;
			if (ext[2] >= ext[1] && ext[2] >= ext[0])
				g.cam_up = 2;
			else if (ext[0] >= ext[1] && ext[0] >= ext[2])
				g.cam_up = 0;

			for (int k = 0; k < 3; ++k)
				g.cam_center[k] = (mn[k] + mx[k]) * 0.5f;

			float aspect = vw / vh;
			if (aspect < 0.05f)
				aspect = 0.05f;
			const float tny = std::tan(28.f * 3.14159265f / 180.f * 0.5f);
			float dist = (ext[1] * 0.5f * 1.22f) / tny;
			const float dist_w = (ext[0] * 0.5f * 1.22f) / (tny * aspect);
			if (dist_w > dist)
				dist = dist_w;
			if (dist < 0.5f)
				dist = 0.5f;

			g.cam_dir[0] = 0.f;
			g.cam_dir[1] = ext[1] * 0.02f;
			g.cam_dir[2] = dist;

			const float back = std::sqrt(g.cam_dir[0] * g.cam_dir[0] + g.cam_dir[1] * g.cam_dir[1] + g.cam_dir[2] * g.cam_dir[2]);
			const float radius = 0.5f * std::sqrt(ext[0] * ext[0] + ext[1] * ext[1] + ext[2] * ext[2]);
			g.zn = back * 0.02f;
			if (g.zn < 0.05f)
				g.zn = 0.05f;
			g.zf = back + radius * 8.f;
			if (g.zf < g.zn + 1.f)
				g.zf = g.zn + 10.f;
			g.cam_ready = true;
		}

		bool build_frame(float vw, float vh)
		{
			const float eye[3] = {
				g.cam_center[0] + g.cam_dir[0],
				g.cam_center[1] + g.cam_dir[1],
				g.cam_center[2] + g.cam_dir[2]
			};
			g.eye[0] = eye[0];
			g.eye[1] = eye[1];
			g.eye[2] = eye[2];

			float up[3] = {};
			up[g.cam_up] = 1.f;

			float f[3] = { g.cam_center[0] - eye[0], g.cam_center[1] - eye[1], g.cam_center[2] - eye[2] };
			const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
			if (fl < 1e-6f)
				return false;
			f[0] /= fl; f[1] /= fl; f[2] /= fl;

			float s[3];
			cross3(s, f, up);
			float sl = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
			if (sl < 1e-4f)
			{
				up[0] = 0.f; up[1] = 1.f; up[2] = 0.f;
				cross3(s, f, up);
				sl = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
				if (sl < 1e-6f)
					return false;
			}
			s[0] /= sl; s[1] /= sl; s[2] /= sl;

			float u[3];
			cross3(u, s, f);

			// glTF is right-handed and looks down -Z; D3D wants depth 0..1.
			const float view[16] = {
				s[0], s[1], s[2], -dot3(s, eye),
				u[0], u[1], u[2], -dot3(u, eye),
				-f[0], -f[1], -f[2], dot3(f, eye),
				0.f, 0.f, 0.f, 1.f
			};

			const float aspect = vw / vh;
			const float fy = 1.f / std::tan(28.f * 3.14159265f / 180.f * 0.5f);
			const float fx = fy / aspect;
			const float zn = g.zn;
			const float zf = g.zf;
			const float proj[16] = {
				fx, 0.f, 0.f, 0.f,
				0.f, fy, 0.f, 0.f,
				0.f, 0.f, zf / (zn - zf), (zn * zf) / (zn - zf),
				0.f, 0.f, -1.f, 0.f
			};

			mat_mul(g.vp, proj, view);
			g.frame_ok = true;
			return true;
		}

		bool project(const ImVec2& origin, float w, float h, float x, float y, float z, ImVec2& out)
		{
			const float px = g.vp[0] * x + g.vp[1] * y + g.vp[2] * z + g.vp[3];
			const float py = g.vp[4] * x + g.vp[5] * y + g.vp[6] * z + g.vp[7];
			const float pw = g.vp[12] * x + g.vp[13] * y + g.vp[14] * z + g.vp[15];
			if (pw < 0.001f)
				return false;
			out.x = origin.x + (px / pw * 0.5f + 0.5f) * w;
			out.y = origin.y + (1.f - (py / pw * 0.5f + 0.5f)) * h;
			return true;
		}

		void build_overlay_geometry(const ImVec2& origin, float w, float h)
		{
			g.box_ok = false;
			g.obb_ok = false;

			if (!g.frame_ok)
				return;

			// 2D box from the skinned silhouette
			if (g.cpu_verts && g.vert_on && g.vert_n > 0)
			{
				float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
				bool hit = false;
				for (unsigned i = 0; i < g.vert_n; ++i)
				{
					if (!g.vert_on[i])
						continue;
					const unsigned char* v = g.cpu_verts + static_cast<size_t>(i) * 52u;
					const float* pos = reinterpret_cast<const float*>(v);
					const unsigned char* jn = v + 32;
					const float* wt = reinterpret_cast<const float*>(v + 36);

					float ox = 0.f, oy = 0.f, oz = 0.f;
					for (int k = 0; k < 4; ++k)
					{
						if (wt[k] == 0.f || jn[k] >= static_cast<unsigned>(g.joint_n))
							continue;
						const float* bn = g.bones[jn[k]];
						ox += wt[k] * (bn[0] * pos[0] + bn[1] * pos[1] + bn[2] * pos[2] + bn[3]);
						oy += wt[k] * (bn[4] * pos[0] + bn[5] * pos[1] + bn[6] * pos[2] + bn[7]);
						oz += wt[k] * (bn[8] * pos[0] + bn[9] * pos[1] + bn[10] * pos[2] + bn[11]);
					}

					ImVec2 sp;
					if (!project(origin, w, h, ox, oy, oz, sp))
						continue;
					if (sp.x < minx) minx = sp.x;
					if (sp.y < miny) miny = sp.y;
					if (sp.x > maxx) maxx = sp.x;
					if (sp.y > maxy) maxy = sp.y;
					hit = true;
				}
				if (hit)
				{
					g.box_l = std::floor(minx) - 1.f;
					g.box_t = std::floor(miny) - 1.f;
					g.box_r = std::ceil(maxx) + 1.f;
					g.box_b = std::ceil(maxy) + 1.f;
					g.box_ok = true;
				}
			}

			// projected joints, for the skeleton and the head circle
			for (int j = 0; j < g.joint_n; ++j)
			{
				g.joint_hit[j] = 0;
				const int ni = g.joint_node[j];
				if (ni < 0 || ni >= g.node_n)
					continue;
				const float* m = g.world + ni * 16;
				ImVec2 sp;
				if (!project(origin, w, h, m[3], m[7], m[11], sp))
					continue;
				g.joint_x[j] = sp.x;
				g.joint_y[j] = sp.y;
				g.joint_hit[j] = 1;
			}

			// 3D OBB from joint extents — 8 corners, 12 edges
			float mn[3], mx[3];
			joint_bounds(mn, mx);
			const float pad = 0.06f * ImMax(mx[1] - mn[1], 0.1f);
			mn[0] -= pad; mn[1] -= pad * 0.5f; mn[2] -= pad;
			mx[0] += pad; mx[1] += pad * 0.5f; mx[2] += pad;

			const float cx[2] = { mn[0], mx[0] };
			const float cy[2] = { mn[1], mx[1] };
			const float cz[2] = { mn[2], mx[2] };
			bool all = true;
			for (int i = 0; i < 8; ++i)
			{
				const float x = cx[i & 1];
				const float y = cy[(i >> 1) & 1];
				const float z = cz[(i >> 2) & 1];
				if (!project(origin, w, h, x, y, z, g.obb[i]))
					all = false;
			}
			g.obb_ok = all;
		}

		// ------------------------------------------------------------------
		// D3D pass
		// ------------------------------------------------------------------

		void render_model(const ImDrawList*, const ImDrawCmd* cmd)
		{
			if (!g.dev || !g.ctx || !g.frame_ok || !cmd)
				return;

			ID3D11VertexShader* old_vs = nullptr;
			ID3D11ClassInstance* vs_ci[4] = {};
			UINT vs_n = 4;
			ID3D11PixelShader* old_ps = nullptr;
			ID3D11ClassInstance* ps_ci[4] = {};
			UINT ps_n = 4;
			ID3D11Buffer* old_vs_cb = nullptr;
			ID3D11Buffer* old_ps_cb = nullptr;
			ID3D11InputLayout* old_layout = nullptr;
			ID3D11Buffer* old_vb = nullptr;
			UINT old_stride = 0, old_voff = 0;
			ID3D11Buffer* old_ib = nullptr;
			DXGI_FORMAT old_ib_fmt = DXGI_FORMAT_UNKNOWN;
			UINT old_ib_off = 0;
			D3D11_PRIMITIVE_TOPOLOGY old_topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
			ID3D11RasterizerState* old_rs = nullptr;
			ID3D11BlendState* old_blend = nullptr;
			float old_bf[4] = {};
			UINT old_mask = 0xffffffffu;
			ID3D11DepthStencilState* old_ds = nullptr;
			UINT old_stencil = 0;
			ID3D11ShaderResourceView* old_srv[2] = {};
			ID3D11SamplerState* old_samp = nullptr;
			ID3D11RenderTargetView* old_rtv = nullptr;
			ID3D11DepthStencilView* old_dsv = nullptr;
			UINT vpc = 1;
			UINT sc = 1;
			D3D11_VIEWPORT old_vp = {};
			D3D11_RECT old_rect = {};

			g.ctx->VSGetShader(&old_vs, vs_ci, &vs_n);
			g.ctx->PSGetShader(&old_ps, ps_ci, &ps_n);
			g.ctx->VSGetConstantBuffers(0, 1, &old_vs_cb);
			g.ctx->PSGetConstantBuffers(0, 1, &old_ps_cb);
			g.ctx->IAGetInputLayout(&old_layout);
			g.ctx->IAGetVertexBuffers(0, 1, &old_vb, &old_stride, &old_voff);
			g.ctx->IAGetIndexBuffer(&old_ib, &old_ib_fmt, &old_ib_off);
			g.ctx->IAGetPrimitiveTopology(&old_topo);
			g.ctx->RSGetState(&old_rs);
			g.ctx->OMGetBlendState(&old_blend, old_bf, &old_mask);
			g.ctx->OMGetDepthStencilState(&old_ds, &old_stencil);
			g.ctx->PSGetShaderResources(0, 2, old_srv);
			g.ctx->PSGetSamplers(0, 1, &old_samp);
			g.ctx->OMGetRenderTargets(1, &old_rtv, &old_dsv);
			g.ctx->RSGetViewports(&vpc, &old_vp);
			g.ctx->RSGetScissorRects(&sc, &old_rect);

			ImDrawData* dd = ImGui::GetDrawData();
			float sx = dd ? dd->FramebufferScale.x : 1.f;
			float sy = dd ? dd->FramebufferScale.y : 1.f;
			if (sx < 0.01f) sx = 1.f;
			if (sy < 0.01f) sy = 1.f;
			const ImVec2 origin = dd ? dd->DisplayPos : ImVec2(0.f, 0.f);

			const float cx0 = (cmd->ClipRect.x - origin.x) * sx;
			const float cy0 = (cmd->ClipRect.y - origin.y) * sy;
			const float cx1 = (cmd->ClipRect.z - origin.x) * sx;
			const float cy1 = (cmd->ClipRect.w - origin.y) * sy;
			const float vw = cx1 - cx0;
			const float vh = cy1 - cy0;

			do
			{
				if (!old_rtv || vw < 2.f || vh < 2.f)
					break;

				// depth target that matches the swap chain back buffer
				ID3D11Resource* res = nullptr;
				ID3D11Texture2D* rt = nullptr;
				D3D11_TEXTURE2D_DESC td = {};
				old_rtv->GetResource(&res);
				if (res)
					res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&rt));
				if (res)
					res->Release();
				if (rt)
				{
					rt->GetDesc(&td);
					rt->Release();
				}
				if (td.Width == 0 || td.Height == 0)
					break;

				if (!g.dsv || g.depth_w != td.Width || g.depth_h != td.Height)
				{
					if (g.dsv) { g.dsv->Release(); g.dsv = nullptr; }
					if (g.depth_tex) { g.depth_tex->Release(); g.depth_tex = nullptr; }

					D3D11_TEXTURE2D_DESC d = {};
					d.Width = td.Width;
					d.Height = td.Height;
					d.MipLevels = 1;
					d.ArraySize = 1;
					d.Format = DXGI_FORMAT_D32_FLOAT;
					d.SampleDesc = td.SampleDesc;
					d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
					if (g.dev->CreateTexture2D(&d, nullptr, &g.depth_tex) == S_OK)
						g.dev->CreateDepthStencilView(g.depth_tex, nullptr, &g.dsv);
					g.depth_w = td.Width;
					g.depth_h = td.Height;
				}
				if (!g.dsv)
					break;

				cbuffer_t cpu;
				std::memset(&cpu, 0, sizeof(cpu));
				std::memcpy(cpu.viewproj, g.vp, sizeof(g.vp));
				std::memcpy(cpu.bones, g.bones, sizeof(g.bones));
				cpu.eye[0] = g.eye[0];
				cpu.eye[1] = g.eye[1];
				cpu.eye[2] = g.eye[2];

				D3D11_VIEWPORT vp = {};
				vp.TopLeftX = cx0;
				vp.TopLeftY = cy0;
				vp.Width = vw;
				vp.Height = vh;
				vp.MinDepth = 0.f;
				vp.MaxDepth = 1.f;

				D3D11_RECT clipr;
				clipr.left = static_cast<LONG>(std::floor(cx0));
				clipr.top = static_cast<LONG>(std::floor(cy0));
				clipr.right = static_cast<LONG>(std::ceil(cx1));
				clipr.bottom = static_cast<LONG>(std::ceil(cy1));

				const float blend_f[4] = { 0.f, 0.f, 0.f, 0.f };
				UINT stride = 52;
				UINT voff = 0;

				g.ctx->OMSetRenderTargets(1, &old_rtv, g.dsv);
				g.ctx->ClearDepthStencilView(g.dsv, D3D11_CLEAR_DEPTH, 1.f, 0);
				g.ctx->RSSetViewports(1, &vp);
				g.ctx->RSSetScissorRects(1, &clipr);
				g.ctx->OMSetBlendState(g.blend, blend_f, 0xffffffffu);
				g.ctx->VSSetShader(g.vs, nullptr, 0);
				g.ctx->PSSetShader(g.ps, nullptr, 0);
				g.ctx->IASetInputLayout(g.layout);
				g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
				g.ctx->IASetVertexBuffers(0, 1, &g.vb, &stride, &voff);
				g.ctx->IASetIndexBuffer(g.ib, DXGI_FORMAT_R32_UINT, 0);
				g.ctx->VSSetConstantBuffers(0, 1, &g.cbuf);
				g.ctx->PSSetConstantBuffers(0, 1, &g.cbuf);
				g.ctx->PSSetSamplers(0, 1, &g.samp);

				for (int i = 0; i < g.prim_n; ++i)
				{
					const prim_t& pr = g.prims[i];
					if (pr.count == 0)
						continue;

					g.ctx->RSSetState(pr.cull_none ? g.rs_none : g.rs_back);
					g.ctx->OMSetDepthStencilState(pr.blend ? g.ds_off : g.ds_on, 0);

					cpu.color[0] = pr.color[0];
					cpu.color[1] = pr.color[1];
					cpu.color[2] = pr.color[2];
					cpu.color[3] = pr.color[3] * g.alpha;
					cpu.flags[0] = (pr.tex >= 0 && pr.tex < g.tex_n) ? 1.f : 0.f;
					cpu.flags[1] = (pr.opac >= 0 && pr.opac < g.tex_n) ? 1.f : 0.f;
					cpu.flags[2] = (cpu.flags[1] > 0.f && g.mask_red[pr.opac]) ? 1.f : 0.f;
					cpu.flags[3] = 0.f;

					D3D11_MAPPED_SUBRESOURCE mapped;
					if (g.ctx->Map(g.cbuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped) != S_OK)
						continue;
					std::memcpy(mapped.pData, &cpu, sizeof(cpu));
					g.ctx->Unmap(g.cbuf, 0);

					ID3D11ShaderResourceView* bind[2];
					bind[0] = cpu.flags[0] > 0.f ? g.srvs[pr.tex] : g.white;
					bind[1] = cpu.flags[1] > 0.f ? g.srvs[pr.opac] : g.white;
					g.ctx->PSSetShaderResources(0, 2, bind);
					g.ctx->DrawIndexed(pr.count, pr.start, 0);
				}
			} while (false);

			g.ctx->OMSetRenderTargets(1, &old_rtv, old_dsv);
			if (old_rtv) old_rtv->Release();
			if (old_dsv) old_dsv->Release();
			if (vpc > 0)
				g.ctx->RSSetViewports(vpc, &old_vp);
			if (sc > 0)
				g.ctx->RSSetScissorRects(sc, &old_rect);
			g.ctx->RSSetState(old_rs);
			if (old_rs) old_rs->Release();
			g.ctx->OMSetBlendState(old_blend, old_bf, old_mask);
			if (old_blend) old_blend->Release();
			g.ctx->OMSetDepthStencilState(old_ds, old_stencil);
			if (old_ds) old_ds->Release();
			g.ctx->PSSetShaderResources(0, 2, old_srv);
			if (old_srv[0]) old_srv[0]->Release();
			if (old_srv[1]) old_srv[1]->Release();
			g.ctx->PSSetSamplers(0, 1, &old_samp);
			if (old_samp) old_samp->Release();
			g.ctx->PSSetShader(old_ps, ps_ci, ps_n);
			if (old_ps) old_ps->Release();
			for (UINT i = 0; i < ps_n && i < 4; ++i)
				if (ps_ci[i]) ps_ci[i]->Release();
			g.ctx->VSSetShader(old_vs, vs_ci, vs_n);
			if (old_vs) old_vs->Release();
			for (UINT i = 0; i < vs_n && i < 4; ++i)
				if (vs_ci[i]) vs_ci[i]->Release();
			g.ctx->VSSetConstantBuffers(0, 1, &old_vs_cb);
			if (old_vs_cb) old_vs_cb->Release();
			g.ctx->PSSetConstantBuffers(0, 1, &old_ps_cb);
			if (old_ps_cb) old_ps_cb->Release();
			g.ctx->IASetInputLayout(old_layout);
			if (old_layout) old_layout->Release();
			g.ctx->IASetVertexBuffers(0, 1, &old_vb, &old_stride, &old_voff);
			if (old_vb) old_vb->Release();
			g.ctx->IASetIndexBuffer(old_ib, old_ib_fmt, old_ib_off);
			if (old_ib) old_ib->Release();
			g.ctx->IASetPrimitiveTopology(old_topo);
		}

		// ------------------------------------------------------------------
		// overlay painting — every branch reads rbx::g_cfg
		// ------------------------------------------------------------------

		ImU32 col(const ImVec4& c, float a = 1.f)
		{
			const float k = ImClamp(a * g.alpha, 0.f, 1.f);
			return IM_COL32(
				static_cast<int>(ImClamp(c.x, 0.f, 1.f) * 255.f),
				static_cast<int>(ImClamp(c.y, 0.f, 1.f) * 255.f),
				static_cast<int>(ImClamp(c.z, 0.f, 1.f) * 255.f),
				static_cast<int>(k * 255.f));
		}

		ImVec4 health_color(float ratio)
		{
			ratio = ImClamp(ratio, 0.f, 1.f);
			if (ratio > 0.5f)
			{
				const float t = (ratio - 0.5f) * 2.f;
				return ImVec4(0.95f - 0.44f * t, 0.62f + 0.20f * t, 0.28f + 0.06f * t, 1.f);
			}
			const float t = ratio * 2.f;
			return ImVec4(0.92f, 0.22f + 0.40f * t, 0.26f + 0.02f * t, 1.f);
		}

		ImFont* face(float size)
		{
			ImFont* f = font->get(inter_semibold, size);
			return f ? f : ImGui::GetFont();
		}

		void text_centered(ImDrawList* dl, ImFont* f, float cx, float y, const char* s, ImU32 c, bool outline)
		{
			if (!f || !s || !s[0])
				return;
			const ImVec2 sz = gui->text_size(f, s);
			const ImVec2 pos(std::floor(cx - sz.x * 0.5f), std::floor(y));
			if (outline)
			{
				const ImU32 under = IM_COL32(0, 0, 0, static_cast<int>(165.f * g.alpha));
				for (int dx = -1; dx <= 1; ++dx)
					for (int dy = -1; dy <= 1; ++dy)
						if (dx || dy)
							dl->AddText(f, f->FontSize, ImVec2(pos.x + dx, pos.y + dy), under, s);
			}
			dl->AddText(f, f->FontSize, pos, c, s);
		}

		void paint_overlay(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, const target& t)
		{
			const rbx::CheatConfig& cfg = rbx::g_cfg;
			if (!g.frame_ok)
				return;

			dl->PushClipRect(p0, p1, true);

			const ImVec4 tint = t.priority ? cfg.esp_priority_color
				: t.whitelisted ? cfg.esp_friend_color
				: cfg.esp_box_color;

			/* -------- skeleton -------------------------------------------------
			 * Joint indices are the model's own palette slots; pairs below are the
			 * spine, both arms, both legs and the neck bridge. Two passes: a black
			 * underlay for contrast, then the configured colour. */
			if (cfg.esp_skeleton && g.joint_hit)
			{
				const ImVec4 bone_col = cfg.esp_skeleton_health_color
					? health_color(t.max_health > 0.f ? t.health / t.max_health : 0.f)
					: cfg.esp_skeleton_color;
				const float th = ImMax(1.f, s_(cfg.esp_skeleton_thickness));

				static const int pairs[][2] = {
					{ 8, 7 }, { 7, 6 },
					{ 88, 89 }, { 89, 90 }, { 90, 97 },
					{ 91, 92 }, { 92, 93 }, { 93, 119 },
					{ 5, 4 }, { 4, 3 },
					{ 172, 173 }, { 173, 174 },
					{ 179, 180 }, { 180, 181 },
				};

				bool has_sh = false, has_hp = false;
				ImVec2 sh(0.f, 0.f), hp(0.f, 0.f);
				if (g.joint_n > 91 && g.joint_hit[88] && g.joint_hit[91])
				{
					sh = ImVec2((g.joint_x[88] + g.joint_x[91]) * 0.5f, (g.joint_y[88] + g.joint_y[91]) * 0.5f);
					has_sh = true;
				}
				if (g.joint_n > 179 && g.joint_hit[172] && g.joint_hit[179])
				{
					hp = ImVec2((g.joint_x[172] + g.joint_x[179]) * 0.5f, (g.joint_y[172] + g.joint_y[179]) * 0.5f);
					has_hp = true;
				}

				auto seg = [&](const ImVec2& a, const ImVec2& b, ImU32 c, float w)
				{
					for (int dx = -1; dx <= 1; ++dx)
						for (int dy = -1; dy <= 1; ++dy)
							if (dx || dy)
								dl->AddLine(ImVec2(a.x + dx, a.y + dy), ImVec2(b.x + dx, b.y + dy),
									IM_COL32(0, 0, 0, static_cast<int>(150.f * g.alpha)), w);
					dl->AddLine(a, b, c, w);
				};

				const ImU32 bone_u32 = col(bone_col, 0.95f);
				for (const auto& pr : pairs)
				{
					if (pr[0] >= g.joint_n || pr[1] >= g.joint_n)
						continue;
					if (!g.joint_hit[pr[0]] || !g.joint_hit[pr[1]])
						continue;
					seg(ImVec2(g.joint_x[pr[0]], g.joint_y[pr[0]]),
						ImVec2(g.joint_x[pr[1]], g.joint_y[pr[1]]), bone_u32, th);
				}
				if (has_sh && g.joint_hit[6] && g.joint_hit[5])
				{
					seg(ImVec2(g.joint_x[6], g.joint_y[6]), sh, bone_u32, th);
					seg(sh, ImVec2(g.joint_x[5], g.joint_y[5]), bone_u32, th);
					seg(sh, ImVec2(g.joint_x[88], g.joint_y[88]), bone_u32, th);
					seg(sh, ImVec2(g.joint_x[91], g.joint_y[91]), bone_u32, th);
				}
				if (has_hp && g.joint_hit[3])
				{
					seg(ImVec2(g.joint_x[3], g.joint_y[3]), hp, bone_u32, th);
					seg(hp, ImVec2(g.joint_x[172], g.joint_y[172]), bone_u32, th);
					seg(hp, ImVec2(g.joint_x[179], g.joint_y[179]), bone_u32, th);
				}

				if (cfg.esp_skeleton_joints)
				{
					for (int j = 0; j < g.joint_n; ++j)
						if (g.joint_hit[j])
							dl->AddCircleFilled(ImVec2(g.joint_x[j], g.joint_y[j]), ImMax(1.6f, th * 1.4f), bone_u32, 8);
				}
			}

			/* -------- head circle ---------------------------------------------- */
			if (cfg.esp_head_circle && g.joint_n > 7 && g.joint_hit[6] && g.joint_hit[7])
			{
				const ImVec2 head(g.joint_x[6], g.joint_y[6]);
				const float dx = g.joint_x[6] - g.joint_x[7];
				const float dy = g.joint_y[6] - g.joint_y[7];
				const float r = ImMax(s_(7.f), std::sqrt(dx * dx + dy * dy) * 0.78f);
				dl->AddCircle(head, r + 1.f, IM_COL32(0, 0, 0, static_cast<int>(150.f * g.alpha)), 32, ImMax(1.f, s_(1.6f)));
				dl->AddCircle(head, r, col(tint, 0.95f), 32, ImMax(1.f, s_(1.3f)));
			}

			/* -------- snaplines ------------------------------------------------- */
			if (cfg.esp_snaplines && g.box_ok)
			{
				float oy = p1.y;
				if (cfg.esp_snapline_origin == 1) oy = (p0.y + p1.y) * 0.5f;
				else if (cfg.esp_snapline_origin == 2) oy = p0.y;
				dl->AddLine(ImVec2((g.box_l + g.box_r) * 0.5f, oy),
					ImVec2((g.box_l + g.box_r) * 0.5f, g.box_b),
					col(cfg.esp_snapline_color, 0.8f), ImMax(1.f, s_(cfg.esp_snapline_thickness)));
			}

			/* -------- boxes ----------------------------------------------------- */
			if (g.box_ok)
			{
				const float L = g.box_l, T = g.box_t, R = g.box_r, B = g.box_b;
				const float th = ImMax(1.f, s_(cfg.esp_box_thickness));

				if (cfg.esp_boxes)
				{
					if (cfg.esp_box_filled)
						dl->AddRectFilled(ImVec2(L, T), ImVec2(R, B),
							col(tint, ImClamp(cfg.esp_box_fill_alpha / 100.f, 0.f, 1.f) * 0.55f), s_(2.f));

					if (cfg.esp_box_style == 0)
					{
						dl->AddRect(ImVec2(L - 1.f, T - 1.f), ImVec2(R + 1.f, B + 1.f),
							IM_COL32(0, 0, 0, static_cast<int>(150.f * g.alpha)), s_(2.f), 0, th);
						dl->AddRect(ImVec2(L, T), ImVec2(R, B), col(tint, 0.95f), s_(2.f), 0, th);
					}
					else if (cfg.esp_box_style == 1)
					{
						const float len = ImClamp(ImMin(R - L, B - T) * 0.26f, s_(8.f), s_(22.f));
						const ImU32 c = col(tint, 0.95f);
						const ImU32 u = IM_COL32(0, 0, 0, static_cast<int>(150.f * g.alpha));

						auto corner = [&](float x, float y, float dx, float dy)
						{
							dl->AddLine(ImVec2(x + dx, y + dy), ImVec2(x + dx * len + dx, y + dy), u, th + 1.f);
							dl->AddLine(ImVec2(x + dx, y + dy), ImVec2(x + dx, y + dy * len + dy), u, th + 1.f);
							dl->AddLine(ImVec2(x, y), ImVec2(x + dx * len, y), c, th);
							dl->AddLine(ImVec2(x, y), ImVec2(x, y + dy * len), c, th);
						};
						corner(L, T, 1.f, 1.f);
						corner(R, T, -1.f, 1.f);
						corner(L, B, 1.f, -1.f);
						corner(R, B, -1.f, -1.f);
					}
					else if (g.obb_ok)
					{
						// real 3D OBB: 8 corners projected, all 12 edges drawn
						const ImU32 c = col(tint, 0.72f);
						const ImU32 u = IM_COL32(0, 0, 0, static_cast<int>(110.f * g.alpha));
						for (int a = 0; a < 8; ++a)
						{
							for (int b = a + 1; b < 8; ++b)
							{
								const int diff = a ^ b;
								if (diff != 1 && diff != 2 && diff != 4)
									continue;
								dl->AddLine(g.obb[a], g.obb[b], u, th + 1.f);
								dl->AddLine(g.obb[a], g.obb[b], c, th);
							}
						}
						dl->AddRect(ImVec2(L, T), ImVec2(R, B), col(tint, 0.9f), s_(2.f), 0, th);
					}
				}

				/* -------- health bar ------------------------------------------- */
				const float ratio = t.max_health > 0.f ? ImClamp(t.health / t.max_health, 0.f, 1.f) : 0.f;
				if (cfg.esp_health_bar)
				{
					const float bw = s_(4.f);
					const float pad = s_(5.f);
					const ImVec2 h0(L - pad - bw, T);
					const ImVec2 h1(L - pad, B);

					dl->AddRectFilled(h0, h1, IM_COL32(0, 0, 0, static_cast<int>(190.f * g.alpha)), bw * 0.5f);
					const float fh = (h1.y - h0.y) * ratio;
					if (fh > 0.5f)
						dl->AddRectFilled(ImVec2(h0.x, h1.y - fh), h1, col(health_color(ratio), 0.98f), bw * 0.5f);
					dl->AddRect(ImVec2(h0.x - 1.f, h0.y - 1.f), ImVec2(h1.x + 1.f, h1.y + 1.f),
						col(clr->border.Value, 0.6f), bw * 0.5f, 0, 1.f);

					if (cfg.esp_health_text)
					{
						char hp[16];
						std::snprintf(hp, sizeof(hp), "%d", static_cast<int>(t.health + 0.5f));
						ImFont* f = face(9.f);
						const ImVec2 sz = gui->text_size(f, hp);
						dl->AddText(f, f->FontSize, ImVec2(h0.x + bw * 0.5f - sz.x * 0.5f, h0.y - sz.y - s_(3.f)),
							col(clr->white.Value, 0.95f), hp);
					}
				}

				/* -------- labels ------------------------------------------------- */
				ImFont* f11 = face(11.f);
				ImFont* f10 = face(10.f);
				const float cx = (L + R) * 0.5f;

				if (cfg.esp_name || cfg.esp_display_name)
				{
					const char* label = (t.name && t.name[0]) ? t.name : "Player";
					const ImVec2 sz = gui->text_size(f11, label);
					text_centered(dl, f11, cx, T - sz.y - s_(5.f), label, col(clr->white.Value, 0.98f), true);
				}

				if (cfg.esp_distance)
				{
					char d[32];
					std::snprintf(d, sizeof(d), "%.0fm", t.distance);
					const ImVec2 sz = gui->text_size(f10, d);
					text_centered(dl, f10, cx, B + s_(3.f), d, col(clr->accent.Value, 0.95f), true);
					(void)sz;
				}

				/* -------- priority pulse ----------------------------------------- */
				if (t.priority)
				{
					const float pulse = 0.5f + 0.5f * std::sin(g.time * 3.4f);
					dl->AddRect(ImVec2(L - s_(3.f), T - s_(3.f)), ImVec2(R + s_(3.f), B + s_(3.f)),
						col(cfg.esp_priority_color, 0.16f + 0.30f * pulse), s_(3.f), 0, s_(1.f));
				}
			}

			dl->PopClipRect();
		}
	}

	// ----------------------------------------------------------------------
	// public
	// ----------------------------------------------------------------------

	bool ready()
	{
		return init();
	}

	void draw(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, const target& t, float fade)
	{
		if (!dl)
			return;
		const float w = p1.x - p0.x;
		const float h = p1.y - p0.y;
		if (w < 16.f || h < 16.f)
			return;
		if (!init())
			return;

		g.alpha = ImClamp(fade, 0.f, 1.f);
		g.time = static_cast<float>(ImGui::GetTime());

		if (!g.cam_ready)
			build_camera(w, h);

		float time = 0.f;
		if (g.duration > 0.f)
		{
			time = std::fmod(g.time, g.duration);
			if (time < 0.f)
				time += g.duration;
		}

		pose(time);
		if (!build_frame(w, h))
			return;
		build_overlay_geometry(p0, w, h);

		dl->PushClipRect(p0, p1, true);
		dl->AddCallback(&render_model, nullptr);
		dl->PopClipRect();

		paint_overlay(dl, p0, p1, t);
	}

	// ----------------------------------------------------------------------
	// standalone window
	// ----------------------------------------------------------------------

	void draw_window()
	{
		if (!rbx::g_cfg.preview_window)
			return;

		ImGuiIO& io = ImGui::GetIO();

		// window position: park it beside the hub the first time
		ImGui::SetNextWindowSize(ImVec2(s_(316.f), s_(468.f)), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSizeConstraints(ImVec2(s_(248.f), s_(360.f)), ImVec2(FLT_MAX, FLT_MAX));
		{
			float px = var->gui.menu_pos.x - s_(332.f);
			if (px < s_(8.f))
				px = var->gui.menu_pos.x + s_(910.f);
			if (px + s_(316.f) > io.DisplaySize.x)
				px = ImMax(s_(8.f), io.DisplaySize.x - s_(324.f));
			ImGui::SetNextWindowPos(ImVec2(px, var->gui.menu_pos.y), ImGuiCond_FirstUseEver);
		}

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, s_(11.f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.f, 0.f, 0.f, 0.f));

		bool open = true;
		if (ImGui::Begin("##esp_model_window", &open,
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
			ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings))
		{
			ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImVec2 pos = ImGui::GetWindowPos();
			const ImVec2 size = ImGui::GetWindowSize();
			const ImRect card(pos, ImVec2(pos.x + size.x, pos.y + size.y));

			// card bed: theme panel pulled towards the page root, forced opaque so
			// cust_panel_opacity can never wash the figure out
			const auto solid_mix = [](float k) -> ImU32 {
				const ImVec4& a = clr->child.Value;
				const ImVec4& b = clr->layout.Value;
				const float r = ImClamp((a.x + (b.x - a.x) * k) * 0.92f, 0.f, 1.f);
				const float gg = ImClamp((a.y + (b.y - a.y) * k) * 0.92f, 0.f, 1.f);
				const float bb = ImClamp((a.z + (b.z - a.z) * k) * 0.92f, 0.f, 1.f);
				return IM_COL32(static_cast<int>(r * 255.f), static_cast<int>(gg * 255.f),
					static_cast<int>(bb * 255.f), 255);
			};

			dl->AddRectFilled(card.Min, card.Max, solid_mix(0.45f), s_(11.f));
			dl->AddRectFilled(card.Min, ImVec2(card.Max.x, card.Min.y + s_(34.f)), solid_mix(0.20f), s_(11.f));
			dl->AddRect(card.Min, card.Max, IM_COL32(255, 255, 255, 16), s_(11.f), 0, 1.f);

			// ---- header
			const float hdr_h = s_(34.f);
			const float pad = s_(10.f);
			const ImRect close_r(ImVec2(card.Max.x - pad - s_(16.f), card.Min.y + s_(9.f)),
				ImVec2(card.Max.x - pad, card.Min.y + s_(25.f)));
			const ImRect drag_r(ImVec2(card.Min.x + pad, card.Min.y), ImVec2(close_r.Min.x - s_(8.f), card.Min.y + hdr_h));

			ImFont* f10 = face(10.f);
			dl->AddText(f10, f10->FontSize, ImVec2(card.Min.x + pad, card.Min.y + s_(10.f)),
				IM_COL32(255, 255, 255, 235), "ESP PREVIEW");

			// target line
			target t;
			const rbx::WorldSnapshot snap = rbx::g_sdk.snapshot();
			const rbx::PlayerData* pick = nullptr;
			for (const auto& p : snap.players)
			{
				if (p.is_local)
					continue;
				if (!var->gui.preview_target.empty() && p.name == var->gui.preview_target)
				{
					pick = &p;
					break;
				}
				if (!pick && var->gui.preview_target.empty())
					pick = &p;
			}

			if (pick && rbx::g_cfg.preview_follow)
			{
				t.name = pick->name.c_str();
				t.health = pick->health;
				t.max_health = pick->max_health > 0.f ? pick->max_health : 100.f;
				t.distance = pick->distance_to_local;
				t.live = true;
				t.priority = rbx::g_features.is_priority(pick->name);
				t.whitelisted = rbx::g_features.is_whitelisted(pick->name);
			}
			else
			{
				t.name = "Mio";
				t.health = rbx::g_cfg.preview_health;
				t.max_health = 100.f;
				t.distance = rbx::g_cfg.preview_distance;
				t.live = false;
			}

			// ---- body
			const ImRect body(
				ImVec2(card.Min.x + s_(9.f), card.Min.y + hdr_h),
				ImVec2(card.Max.x - s_(9.f), card.Max.y - s_(32.f)));

			const ImRect stage(body.Min, body.Max);
			dl->AddRectFilled(stage.Min, stage.Max, solid_mix(0.85f), s_(8.f));

			// grid — reads as a viewport, not a flat panel
			{
				const float cell = s_(22.f);
				dl->PushClipRect(stage.Min, stage.Max, true);
				for (float x = stage.Min.x + cell; x < stage.Max.x; x += cell)
					dl->AddLine(ImVec2(x, stage.Min.y), ImVec2(x, stage.Max.y), IM_COL32(255, 255, 255, 11), 1.f);
				for (float y = stage.Min.y + cell; y < stage.Max.y; y += cell)
					dl->AddLine(ImVec2(stage.Min.x, y), ImVec2(stage.Max.x, y), IM_COL32(255, 255, 255, 11), 1.f);
				dl->PopClipRect();
			}

			draw(dl, stage.Min, stage.Max, t, 1.f);

			dl->AddRect(stage.Min, stage.Max, IM_COL32(255, 255, 255, 18), s_(8.f), 0, 1.f);

			// ---- footer
			{
				ImFont* f9 = face(9.f);
				char left[128];
				std::snprintf(left, sizeof(left), "%s", t.name ? t.name : "Mio");
				dl->AddText(f9, f9->FontSize, ImVec2(card.Min.x + pad, card.Max.y - s_(22.f)),
					IM_COL32(236, 236, 245, 235), left);

				char meta[64];
				std::snprintf(meta, sizeof(meta), "%d HP", static_cast<int>(t.health + 0.5f));
				const ImVec2 meta_sz = gui->text_size(f9, meta);
				dl->AddText(f9, f9->FontSize,
					ImVec2(card.Max.x - pad - meta_sz.x - s_(54.f), card.Max.y - s_(22.f)),
					IM_COL32(150, 150, 162, 235), meta);

				// live / sim chip
				const char* tag = t.live ? "LIVE" : "SIM";
				const ImVec2 tag_sz = gui->text_size(f9, tag);
				const float chip_w = tag_sz.x + s_(16.f);
				const ImRect chip(ImVec2(card.Max.x - pad - chip_w, card.Max.y - s_(24.f)),
					ImVec2(card.Max.x - pad, card.Max.y - s_(9.f)));
				const ImVec4 chip_c = t.live ? ImVec4(0.42f, 0.90f, 0.60f, 1.f) : ImVec4(0.62f, 0.64f, 0.74f, 1.f);
				dl->AddRectFilled(chip.Min, chip.Max, IM_COL32(
					static_cast<int>(chip_c.x * 255.f), static_cast<int>(chip_c.y * 255.f),
					static_cast<int>(chip_c.z * 255.f), 34), s_(4.f));
				dl->AddCircleFilled(ImVec2(chip.Min.x + s_(7.f), chip.GetCenter().y), s_(1.8f),
					IM_COL32(static_cast<int>(chip_c.x * 255.f), static_cast<int>(chip_c.y * 255.f),
						static_cast<int>(chip_c.z * 255.f), 255), 8);
				dl->AddText(f9, f9->FontSize, ImVec2(chip.Min.x + s_(12.f), chip.Min.y + s_(2.f)),
					IM_COL32(static_cast<int>(chip_c.x * 255.f), static_cast<int>(chip_c.y * 255.f),
						static_cast<int>(chip_c.z * 255.f), 245), tag);
			}

			// ---- header interactions, drawn last so hover wins
			ImGui::SetCursorScreenPos(drag_r.Min);
			ImGui::InvisibleButton("##esp_pv_drag", ImVec2(drag_r.GetWidth(), drag_r.GetHeight()));
			if (ImGui::IsItemActive())
			{
				const ImVec2 delta = io.MouseDelta;
				ImGui::SetWindowPos(ImVec2(pos.x + delta.x, pos.y + delta.y));
			}

			ImGui::SetCursorScreenPos(close_r.Min);
			const bool close_pressed = ImGui::InvisibleButton("##esp_pv_close", ImVec2(close_r.GetWidth(), close_r.GetHeight()));
			const bool close_hovered = ImGui::IsItemHovered();
			const ImU32 cross = close_hovered ? IM_COL32(255, 255, 255, 235) : IM_COL32(190, 190, 200, 190);
			const ImVec2 cc = close_r.GetCenter();
			const float k = s_(3.5f);
			dl->AddLine(ImVec2(cc.x - k, cc.y - k), ImVec2(cc.x + k, cc.y + k), cross, 1.4f);
			dl->AddLine(ImVec2(cc.x - k, cc.y + k), ImVec2(cc.x + k, cc.y - k), cross, 1.4f);
			if (close_pressed)
				rbx::g_cfg.preview_window = false;
		}
		ImGui::End();

		ImGui::PopStyleColor();
		ImGui::PopStyleVar(3);

		if (!open)
			rbx::g_cfg.preview_window = false;
	}
}
