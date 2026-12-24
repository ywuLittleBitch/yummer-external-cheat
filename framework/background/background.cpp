// language: C++, file: background.cpp, target: Windows 10/11 x64, MSVC (stdcpp20)
//
// Fundo personalizado do hub. Diferente do loader antigo:
//  * decodifica TODOS os frames do GIF (nao so o frame 0),
//  * respeita o delay de cada frame (/grctlext/Delay) e o slider de velocidade,
//  * compoe frames parciais com transparencia sobre um canvas acumulado,
//  * sobe um unico texture2D dinamico por frame em vez de N texturas imutaveis,
//  * reduz a resolucao automaticamente quando o GIF estoura o orcamento de RAM,
//  * recarrega quando o arquivo e reescrito e tenta de novo quando falha.
//
// O loader antigo tambem era o motivo do hub "sumir": a imagem era multiplicada
// pela cor do tema (cust_window). Tema escuro -> multiplicador ~0 -> o wallpaper
// virava um retangulo preto cobrindo o menu inteiro. A cor agora vem do cfg.

#define NOMINMAX
#include "background.h"

#include <Windows.h>
#include <wincodec.h>
#include <propidl.h>
#include <propvarutil.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace bg_image
{
	namespace
	{
		constexpr int    k_max_frames   = 600;
		constexpr size_t k_max_bytes    = 640ull * 1024ull * 1024ull;
		constexpr int    k_max_dim      = 4096; // imagem estatica
		constexpr int    k_max_anim_dim = 1600; // frame de GIF
		constexpr float  k_min_scale    = 0.20f;
		constexpr unsigned long long k_mtime_poll_ms = 1000ull;
		constexpr unsigned long long k_retry_ms      = 2000ull;

		struct frame_t
		{
			std::vector<unsigned char> px;   // BGRA, tw * th * 4
			int delay_ms = 100;
		};

		ID3D11Device*             g_device  = nullptr;
		ID3D11DeviceContext*      g_context = nullptr;
		ID3D11Texture2D*          g_tex     = nullptr;
		ID3D11ShaderResourceView* g_srv     = nullptr;

		std::vector<frame_t> g_frames;
		int   g_w = 0, g_h = 0;
		int   g_index = 0;
		int   g_uploaded = -1;
		float g_acc_ms = 0.f;

		std::string        g_path;          // fonte aplicada
		std::string        g_want;          // fonte pedida
		unsigned long long g_mtime = 0;
		unsigned long long g_next_poll = 0;
		unsigned long long g_next_retry = 0;
		bool g_dirty = true;
		bool g_failed = false;

		char g_status[160] = "sem fundo";

		unsigned long long file_mtime(const char* path)
		{
			WIN32_FILE_ATTRIBUTE_DATA fad{};
			if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad))
				return 0;
			return (static_cast<unsigned long long>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
				static_cast<unsigned long long>(fad.ftLastWriteTime.dwLowDateTime);
		}

		void release_gpu()
		{
			if (g_srv) { g_srv->Release(); g_srv = nullptr; }
			if (g_tex) { g_tex->Release(); g_tex = nullptr; }
			g_uploaded = -1;
		}

		void release_all()
		{
			release_gpu();
			g_frames.clear();
			g_frames.shrink_to_fit();
			g_w = g_h = 0;
			g_index = 0;
			g_acc_ms = 0.f;
		}

		int frame_delay_ms(IWICBitmapFrameDecode* frame)
		{
			int delay = 100;
			PROPVARIANT prop;
			PropVariantInit(&prop);

			IWICMetadataQueryReader* reader = nullptr;
			if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader)
			{
				if (SUCCEEDED(reader->GetMetadataByName(L"/grctlext/Delay", &prop)))
				{
					if (prop.vt == VT_UI2 && prop.uiVal > 0)
						delay = static_cast<int>(prop.uiVal) * 10;
				}
				PropVariantClear(&prop);
				reader->Release();
			}

			// Mesma regra dos navegadores: delay abaixo de 2 centesimos vira 100 ms.
			if (delay < 20)
				delay = 100;
			return delay;
		}

		int meta_uint(IWICMetadataQueryReader* reader, const wchar_t* name, int fallback)
		{
			if (!reader)
				return fallback;
			PROPVARIANT prop;
			PropVariantInit(&prop);
			int value = fallback;
			if (SUCCEEDED(reader->GetMetadataByName(name, &prop)))
			{
				if (prop.vt == VT_UI1) value = static_cast<int>(prop.bVal);
				else if (prop.vt == VT_UI2) value = static_cast<int>(prop.uiVal);
				else if (prop.vt == VT_UI4) value = static_cast<int>(prop.ulVal);
				else if (prop.vt == VT_I2) value = static_cast<int>(prop.iVal);
				else if (prop.vt == VT_I4) value = static_cast<int>(prop.lVal);
			}
			PropVariantClear(&prop);
			return value;
		}

		bool decode(const std::string& path)
		{
			if (!g_device)
				return false;

			const int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
			if (wlen <= 0)
				return false;

			std::wstring wpath(static_cast<size_t>(wlen), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);

			IWICImagingFactory* factory = nullptr;
			HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
			if (FAILED(hr) || !factory)
				return false;

			IWICBitmapDecoder* decoder = nullptr;
			hr = factory->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
			if (FAILED(hr) || !decoder)
			{
				factory->Release();
				return false;
			}

			UINT count = 1;
			decoder->GetFrameCount(&count);
			if (count == 0)
				count = 1;

			// O canvas do GIF e o tamanho logico (frame 0). Os frames seguintes sao
			// retangulos parciais posicionados por /imgdesc/Left e /imgdesc/Top.
			UINT src_w = 0, src_h = 0;
			{
				IWICBitmapFrameDecode* first = nullptr;
				if (FAILED(decoder->GetFrame(0, &first)) || !first)
				{
					decoder->Release();
					factory->Release();
					return false;
				}
				first->GetSize(&src_w, &src_h);
				first->Release();
			}

			if (src_w == 0 || src_h == 0 || src_w > 8192 || src_h > 8192)
			{
				decoder->Release();
				factory->Release();
				return false;
			}

			const int max_frames = static_cast<int>(std::min<UINT>(count, static_cast<UINT>(k_max_frames)));

			int tw = static_cast<int>(src_w);
			int th = static_cast<int>(src_h);
			{
				const int dim_cap = (count > 1) ? k_max_anim_dim : k_max_dim;
				const int long_edge = std::max(tw, th);
				if (long_edge > dim_cap)
				{
					const float s = static_cast<float>(dim_cap) / static_cast<float>(long_edge);
					tw = std::max(1, static_cast<int>(static_cast<float>(tw) * s));
					th = std::max(1, static_cast<int>(static_cast<float>(th) * s));
				}

				const double bytes = static_cast<double>(max_frames) * tw * th * 4.0;
				if (bytes > static_cast<double>(k_max_bytes))
				{
					float s = static_cast<float>(std::sqrt(static_cast<double>(k_max_bytes) / bytes));
					s = std::max(k_min_scale, s);
					tw = std::max(1, static_cast<int>(static_cast<float>(tw) * s));
					th = std::max(1, static_cast<int>(static_cast<float>(th) * s));
				}
			}
			const bool need_scale = (tw != static_cast<int>(src_w) || th != static_cast<int>(src_h));

			const size_t canvas_px = static_cast<size_t>(src_w) * static_cast<size_t>(src_h);
			const UINT   native_stride = src_w * 4;
			const UINT   native_bytes = native_stride * src_h;
			std::vector<unsigned char> canvas(canvas_px * 4, 0);   // BGRA straight, canvas acumulado
			std::vector<unsigned char> saved;                      // disposal 3 (restore to previous)
			std::vector<unsigned char> frame_px;                   // pixels crus do frame atual
			std::vector<frame_t> out;
			out.reserve(static_cast<size_t>(max_frames));

			bool scale_failed = false;

			for (UINT i = 0; i < count && static_cast<int>(out.size()) < max_frames; ++i)
			{
				IWICBitmapFrameDecode* frame = nullptr;
				if (FAILED(decoder->GetFrame(i, &frame)) || !frame)
					continue;

				UINT fw = 0, fh = 0;
				frame->GetSize(&fw, &fh);
				if (fw == 0 || fh == 0 || fw > 8192 || fh > 8192)
				{
					frame->Release();
					continue;
				}

				int left = 0, top = 0, disposal = 0;
				IWICMetadataQueryReader* reader = nullptr;
				if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader)
				{
					left = meta_uint(reader, L"/imgdesc/Left", 0);
					top = meta_uint(reader, L"/imgdesc/Top", 0);
					disposal = meta_uint(reader, L"/grctlext/Disposal", 0);
					reader->Release();
				}
				const int delay_ms = frame_delay_ms(frame);

				// O format converter guarda o source: reutilizar o mesmo objeto
				// devolve WINCODEC_ERR_WRONGSTATE do segundo frame em diante (so o
				// frame 0 saia decodificado). Um converter novo por frame.
				frame_px.resize(static_cast<size_t>(fw) * fh * 4);
				IWICFormatConverter* converter = nullptr;
				hr = factory->CreateFormatConverter(&converter);
				if (SUCCEEDED(hr) && converter)
					hr = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
						WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut);
				else
					hr = E_FAIL;
				if (SUCCEEDED(hr))
					hr = converter->CopyPixels(nullptr, fw * 4, static_cast<UINT>(frame_px.size()), frame_px.data());
				if (converter) converter->Release();
				frame->Release();
				if (FAILED(hr))
					continue;

				if (disposal == 3)
					saved = canvas;

				// Desenha o retangulo do frame sobre o canvas acumulado; pixels
				// transparentes deixam o que ja estava la (composicao source-over).
				for (UINT y = 0; y < fh; ++y)
				{
					const int cy = top + static_cast<int>(y);
					if (cy < 0 || cy >= static_cast<int>(src_h))
						continue;
					const unsigned char* src_row = frame_px.data() + static_cast<size_t>(y) * fw * 4;
					for (UINT x = 0; x < fw; ++x)
					{
						const unsigned int a = src_row[x * 4 + 3];
						if (a == 0u)
							continue;
						const int cx = left + static_cast<int>(x);
						if (cx < 0 || cx >= static_cast<int>(src_w))
							continue;
						unsigned char* d = canvas.data() + (static_cast<size_t>(cy) * src_w + static_cast<size_t>(cx)) * 4;
						if (a == 255u)
						{
							d[0] = src_row[x * 4 + 0];
							d[1] = src_row[x * 4 + 1];
							d[2] = src_row[x * 4 + 2];
							d[3] = 255u;
						}
						else
						{
							const unsigned int ia = 255u - a;
							d[0] = static_cast<unsigned char>((src_row[x * 4 + 0] * a + d[0] * ia) / 255u);
							d[1] = static_cast<unsigned char>((src_row[x * 4 + 1] * a + d[1] * ia) / 255u);
							d[2] = static_cast<unsigned char>((src_row[x * 4 + 2] * a + d[2] * ia) / 255u);
							const unsigned int da = a + d[3] * ia / 255u;
							d[3] = static_cast<unsigned char>(std::min<unsigned int>(255u, da));
						}
					}
				}

				frame_t f;
				f.delay_ms = delay_ms;
				if (need_scale)
				{
					f.px.resize(static_cast<size_t>(tw) * th * 4);
					IWICBitmap* src_bitmap = nullptr;
					IWICBitmapScaler* scaler = nullptr;
					HRESULT shr = factory->CreateBitmapFromMemory(src_w, src_h, GUID_WICPixelFormat32bppBGRA,
						native_stride, native_bytes, canvas.data(), &src_bitmap);
					if (SUCCEEDED(shr) && src_bitmap)
						shr = factory->CreateBitmapScaler(&scaler);
					if (SUCCEEDED(shr) && scaler)
						shr = scaler->Initialize(src_bitmap, static_cast<UINT>(tw), static_cast<UINT>(th), WICBitmapInterpolationModeFant);
					if (SUCCEEDED(shr) && scaler)
						shr = scaler->CopyPixels(nullptr, static_cast<UINT>(tw) * 4, static_cast<UINT>(f.px.size()), f.px.data());
					if (scaler) scaler->Release();
					if (src_bitmap) src_bitmap->Release();
					if (FAILED(shr))
					{
						scale_failed = true;
						break;
					}
				}
				else
				{
					f.px = canvas;
				}
				out.push_back(std::move(f));

				// Disposal: 2 limpa o retangulo recem-desenhado; 3 restaura o canvas anterior.
				if (disposal == 2)
				{
					for (UINT y = 0; y < fh; ++y)
					{
						const int cy = top + static_cast<int>(y);
						if (cy < 0 || cy >= static_cast<int>(src_h))
							continue;
						for (UINT x = 0; x < fw; ++x)
						{
							const int cx = left + static_cast<int>(x);
							if (cx < 0 || cx >= static_cast<int>(src_w))
								continue;
							unsigned char* d = canvas.data() + (static_cast<size_t>(cy) * src_w + static_cast<size_t>(cx)) * 4;
							d[0] = d[1] = d[2] = d[3] = 0;
						}
					}
				}
				else if (disposal == 3 && !saved.empty())
				{
					canvas.swap(saved);
					saved.clear();
				}
			}

			decoder->Release();
			factory->Release();

			if (scale_failed || out.empty())
				return false;

			release_gpu();

			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = static_cast<UINT>(tw);
			desc.Height = static_cast<UINT>(th);
			desc.MipLevels = 1;
			desc.ArraySize = 1;
			desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.SampleDesc.Quality = 0;
			desc.Usage = D3D11_USAGE_DYNAMIC;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

			hr = g_device->CreateTexture2D(&desc, nullptr, &g_tex);
			if (FAILED(hr) || !g_tex)
			{
				release_gpu();
				return false;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
			srv.Format = desc.Format;
			srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			srv.Texture2D.MipLevels = 1;

			hr = g_device->CreateShaderResourceView(g_tex, &srv, &g_srv);
			if (FAILED(hr) || !g_srv)
			{
				release_gpu();
				return false;
			}

			g_frames = std::move(out);
			g_w = tw;
			g_h = th;
			g_index = 0;
			g_uploaded = -1;
			g_acc_ms = 0.f;
			return true;
		}

		void upload(int index)
		{
			if (!g_context || !g_tex || index < 0 || index >= static_cast<int>(g_frames.size()))
				return;
			if (index == g_uploaded)
				return;

			const auto& px = g_frames[static_cast<size_t>(index)].px;
			const size_t row = static_cast<size_t>(g_w) * 4;

			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(g_context->Map(g_tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
				return;

			for (int y = 0; y < g_h; ++y)
			{
				std::memcpy(static_cast<unsigned char*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
					px.data() + static_cast<size_t>(y) * row, row);
			}
			g_context->Unmap(g_tex, 0);
			g_uploaded = index;
		}

		void load_now()
		{
			g_dirty = false;
			release_all();
			g_failed = false;
			g_mtime = 0;
			g_next_poll = GetTickCount64() + k_mtime_poll_ms;

			if (g_path.empty() || !g_device)
			{
				std::snprintf(g_status, sizeof(g_status), "sem fundo");
				return;
			}

			g_mtime = file_mtime(g_path.c_str());
			if (g_mtime == 0)
			{
				g_failed = true;
				std::snprintf(g_status, sizeof(g_status), "arquivo nao encontrado");
				g_next_retry = GetTickCount64() + k_retry_ms;
				return;
			}

			if (!decode(g_path))
			{
				g_failed = true;
				std::snprintf(g_status, sizeof(g_status), "falha ao decodificar");
				g_next_retry = GetTickCount64() + k_retry_ms;
				return;
			}

			if (g_frames.size() > 1)
				std::snprintf(g_status, sizeof(g_status), "%dx%d - %d frames", g_w, g_h, static_cast<int>(g_frames.size()));
			else
				std::snprintf(g_status, sizeof(g_status), "%dx%d - imagem", g_w, g_h);

			upload(0);
		}
	}

	void init(ID3D11Device* device, ID3D11DeviceContext* context)
	{
		g_device = device;
		g_context = context;
		g_dirty = true;
		g_next_poll = 0;
	}

	void shutdown()
	{
		release_all();
		g_path.clear();
		g_want.clear();
		g_device = nullptr;
		g_context = nullptr;
		g_dirty = true;
		g_failed = false;
		g_mtime = 0;
		std::snprintf(g_status, sizeof(g_status), "sem fundo");
	}

	void set_source(const char* path)
	{
		std::string want = path ? path : "";
		if (want == g_want)
			return;

		g_want = std::move(want);
		g_path = g_want;
		g_dirty = true;
	}

	void update(float dt, float speed)
	{
		if (!g_device)
			return;

		const unsigned long long now = GetTickCount64();

		if (!g_path.empty() && now >= g_next_poll)
		{
			g_next_poll = now + k_mtime_poll_ms;
			const unsigned long long m = file_mtime(g_path.c_str());
			if (m != g_mtime)
				g_dirty = true;
		}

		if (g_failed && now >= g_next_retry)
			g_dirty = true;

		if (g_dirty)
			load_now();

		if (g_frames.empty())
			return;

		if (g_frames.size() > 1 && speed > 0.f)
		{
			g_acc_ms += dt * 1000.f * speed;
			int guard = 0;
			while (g_acc_ms >= static_cast<float>(g_frames[static_cast<size_t>(g_index)].delay_ms) && guard++ < 240)
			{
				g_acc_ms -= static_cast<float>(g_frames[static_cast<size_t>(g_index)].delay_ms);
				g_index = (g_index + 1) % static_cast<int>(g_frames.size());
			}
		}

		upload(g_index);
	}

	ID3D11ShaderResourceView* texture() { return g_srv; }
	int  width() { return g_w; }
	int  height() { return g_h; }
	int  frame_count() { return static_cast<int>(g_frames.size()); }
	int  current_frame() { return g_index; }
	bool animated() { return g_frames.size() > 1; }
	bool failed() { return g_failed; }
	const char* status() { return g_status; }
}

namespace avatar_image
{
	static ID3D11Device* g_device = nullptr;
	static ID3D11DeviceContext* g_context = nullptr;
	static ID3D11Texture2D* g_tex = nullptr;
	static ID3D11ShaderResourceView* g_srv = nullptr;
	static int g_w = 0;
	static int g_h = 0;

	static void release()
	{
		if (g_srv) { g_srv->Release(); g_srv = nullptr; }
		if (g_tex) { g_tex->Release(); g_tex = nullptr; }
		g_w = g_h = 0;
	}

	static std::wstring widen(const char* path)
	{
		if (!path || !path[0]) return {};
		int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
		if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, path, -1, nullptr, 0);
		std::wstring w(n > 0 ? n - 1 : 0, L'\0');
		if (n > 0) MultiByteToWideChar(CP_UTF8, 0, path, -1, w.data(), n);
		return w;
	}

	void init(ID3D11Device* device, ID3D11DeviceContext* context)
	{
		g_device = device;
		g_context = context;
	}

	void shutdown() { release(); g_device = nullptr; g_context = nullptr; }

	bool load(const char* path)
	{
		release();
		if (!g_device || !path || !path[0]) return false;

		IWICImagingFactory* factory = nullptr;
		HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
		if (FAILED(hr) || !factory) return false;

		std::wstring wpath = widen(path);
		IWICBitmapDecoder* decoder = nullptr;
		hr = factory->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
		if (FAILED(hr) || !decoder) { factory->Release(); return false; }

		IWICBitmapFrameDecode* frame = nullptr;
		hr = decoder->GetFrame(0, &frame);
		if (FAILED(hr) || !frame) { decoder->Release(); factory->Release(); return false; }

		UINT w = 0, h = 0;
		frame->GetSize(&w, &h);
		if (w == 0 || h == 0) { frame->Release(); decoder->Release(); factory->Release(); return false; }

		IWICFormatConverter* converter = nullptr;
		hr = factory->CreateFormatConverter(&converter);
		if (FAILED(hr) || !converter) { frame->Release(); decoder->Release(); factory->Release(); return false; }

		hr = converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
		if (FAILED(hr)) { converter->Release(); frame->Release(); decoder->Release(); factory->Release(); return false; }

		std::vector<uint8_t> pixels((size_t)w * (size_t)h * 4);
		hr = converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data());

		converter->Release();
		frame->Release();
		decoder->Release();
		factory->Release();

		if (FAILED(hr)) return false;

		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = w;
		desc.Height = h;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		D3D11_SUBRESOURCE_DATA sub = {};
		sub.pSysMem = pixels.data();
		sub.SysMemPitch = w * 4;

		hr = g_device->CreateTexture2D(&desc, &sub, &g_tex);
		if (FAILED(hr) || !g_tex) return false;

		D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
		srv.Format = desc.Format;
		srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srv.Texture2D.MipLevels = 1;
		hr = g_device->CreateShaderResourceView(g_tex, &srv, &g_srv);
		if (FAILED(hr) || !g_srv) { release(); return false; }

		g_w = (int)w;
		g_h = (int)h;
		return true;
	}

	ID3D11ShaderResourceView* texture() { return g_srv; }
	int width() { return g_w; }
	int height() { return g_h; }
}
