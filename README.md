# Yummer External Overlay (Win32 + DirectX 11)

Overlay externo em C++20 para Windows, construído com Dear ImGui + DirectX 11 + Win32. O projeto é open source para estudo: mostra como montar uma janela overlay, renderizar um painel ImGui, ler estado de um processo alvo por memória e desenhar ESP/radar/HUD a partir de um snapshot.

> Build de referência incluída: `bin/YummerOverlay.exe` (x64, Windows). Código-fonte completo na árvore do repositório.

## Download rápido (zip)

1. Baixe o `.zip` da release/pasta `yummer-overlay-release`.
2. Extraia em uma pasta local (ex.: `C:\Tools\yummer-overlay`).
3. Rode `bin\YummerOverlay.exe`.
4. O programa abre um painel de controle (overlay). Sem o processo alvo, ele entra em modo preview/simulação conforme a config.

## O que vem no pacote

```text
yummer-overlay-release/
  bin/                      # executável pronto (x64)
  docs/
    HOW_IT_WORKS.md         # readme técnico: como o programa funciona por dentro
    DESIGN.md               # notas de design visual do hub
    BUILD_NOTES_DUAL_OFFSETS.md
    USAGE_legacy.txt
  framework/                # UI do hub (gui, widgets, tema, fontes, background)
  roblox/                   # camada de alvo: offsets, memória, SDK, features
  thirdparty/
    imgui/                  # Dear ImGui (fonte + backends dx11/win32 + freetype)
    freetype/               # headers + lib estática (Windows x64)
    stb/                    # stb_image
  main.cpp                  # ponto de entrada (overlay + loop)
  offsets.json              # offsets/config de runtime carregados pelo programa
  framework.sln             # solução Visual Studio
  example_win32_directx11.vcxproj
  README.md                 # este arquivo (uso)
  LICENSE / THIRD_PARTY_NOTICES.md
```

## Como usar

### Requisitos
- Windows 10/11 x64
- Para rodar o binário: runtime Visual C++ x64 (normalmente já presente; se faltar, instale o "Microsoft Visual C++ Redistributable x64").
- Para compilar: Visual Studio 2022 (Desktop development with C++), Windows SDK 10/11.

### Executando
- Abra `bin\YummerOverlay.exe`.
- Teclas padrão (definidas em `roblox/features.hpp`, `g_cfg`): `Insert` abre/fecha o menu, `End` pânico (desliga features).
- O painel tem abas: Aimbot, Visuals, World, Misc/Settings, Config. "ESP Preview" abre janela de preview.
- Configurações são salvas/carregadas por perfil (`offsets.json` / sistema de perfis do menu).

### Compilando do código-fonte
1. Abra `framework.sln` no Visual Studio 2022.
2. Selecione `Release | x64`.
3. Build > Build Solution.
4. Saída: `bin/` (configurada no vcxproj) ou a pasta de saída do projeto.

Linha de comando (Developer Command Prompt):
```bat
msbuild framework.sln /p:Configuration=Release /p:Platform=x64 /m
```

Notas de build:
- O projeto compila como Windows subsystem (`/SUBSYSTEM:WINDOWS`), entry `mainCRTStartup`.
- Dependências de link já declaradas: `d3d11.lib`, `d3dcompiler.lib`, `dxgi.lib`, `freetype.lib` (em `thirdparty/freetype/win64`).
- C++20 (`stdcpp20`).
- O código-fonte da UI usa includes relativos `../../framework/...` e `../../roblox/...` a partir do projeto de exemplo; a árvore deste pacote preserva esses caminhos.

## Estrutura do código (mapa rápido)
- `main.cpp` — cria janela Win32, device/swapchain D3D11, loop de mensagens, frame ImGui, tick de features, render overlay.
- `roblox/memory.hpp/.cpp` — anexar ao processo, ler/escrever bytes, ler strings, validar ponteiro.
- `roblox/offsets.hpp/.cpp` — tabela de offsets nomeados + load/save JSON + overrides.
- `roblox/sdk.hpp/.cpp` — tipos (Vec2/Vec3/Matrix), snapshot de mundo, leitura de entidades/câmera.
- `roblox/features.hpp/.cpp` — config (`g_cfg`), engine de features (ESP/aim/triggerbot/movement/world), render.
- `framework/gui/gui.cpp` + `framework/widgets/*` — painel, abas, widgets custom, tema.
- `framework/data/*` — fontes, tema, estado global.

## Segurança e uso responsável
Este repositório é publicado para estudo de engenharia de software: overlay Win32/DX11, arquitetura de UI ImGui, leitura de memória de processo, organização de offsets e pipeline de render. Use apenas em processos/jogos que você possui ou tem permissão explícita para testar. Você é responsável por cumprir os Termos de Serviço do software alvo e as leis locais.

## Licenças
- Código do projeto: ver `LICENSE`.
- Dear ImGui, FreeType, stb_image: ver `THIRD_PARTY_NOTICES.md` e licenças nos respectivos diretórios.
