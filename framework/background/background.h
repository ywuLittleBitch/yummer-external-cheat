#pragma once

// ---------------------------------------------------------------------------
// bg_image - fundo personalizado do hub (PNG / JPG / BMP / GIF animado)
// ---------------------------------------------------------------------------
//
// O loader antigo decodificava apenas o frame 0 do GIF e usava a cor do tema
// (cust_window) como multiplicador da imagem: em tema escuro o wallpaper virava
// um retangulo preto por cima do menu inteiro. Este modulo separa as duas
// coisas, decodifica todos os frames do GIF, respeita o delay de cada frame e
// sobe um unico texture2D dinamico por frame.
//
// Ciclo de vida:
//   init(device, ctx)  -> depois de CreateDeviceD3D
//   set_source(path)   -> quando o caminho muda (nullptr desliga)
//   update(dt, speed)  -> uma vez por frame, antes de ImGui::NewFrame
//   texture()          -> SRV do frame atual (nullptr se nada carregado)
//   shutdown()         -> antes de soltar o device

#include <d3d11.h>

namespace bg_image
{
	void init(ID3D11Device* device, ID3D11DeviceContext* context);
	void shutdown();

	// Recarrega sozinho quando o caminho muda ou quando o arquivo e reescrito.
	void set_source(const char* path);

	// Avanca a animacao e envia o frame atual para a GPU. speed 0 congela.
	void update(float dt, float speed);

	ID3D11ShaderResourceView* texture();

	int  width();
	int  height();
	int  frame_count();
	int  current_frame();
	bool animated();
	bool failed();

	// Linha curta para a UI: "1280x720 - 84 frames" / "falhou" / "sem fundo".
	const char* status();
}

namespace avatar_image
{
	void init(ID3D11Device* device, ID3D11DeviceContext* context);
	void shutdown();
	bool load(const char* path);
	ID3D11ShaderResourceView* texture();
	int width();
	int height();
}
