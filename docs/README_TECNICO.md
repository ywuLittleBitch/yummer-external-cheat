# README técnico — como implementar um overlay externo (Win32 + DX11 + ImGui + leitura de memória)

Este documento explica, com base no código real deste repositório, como um programa desse tipo é montado. É um mapa de implementação: arquitetura, fluxo de dados, decisões e pontos de atenção. O alvo de exemplo no código é um processo de jogo (camada `roblox/`), mas a arquitetura é a mesma para qualquer alvo: **attach → ler estado → transformar em snapshot → renderizar overlay**.

## 1. Visão geral da arquitetura

```text
┌──────────────────────────────┐
│ main.cpp (loop)              │
│  - janela Win32              │
│  - D3D11 device/swapchain    │
│  - ImGui frame               │
│  - chama engine.tick/render  │
└──────────────┬───────────────┘
               │
    ┌──────────▼──────────┐
    │ roblox/features.*   │  (engine: config + lógica + render ESP/aim/etc)
    │  - g_cfg            │
    │  - g_features       │
    └───┬───────────┬─────┘
        │           │
┌───────▼──────┐ ┌──▼────────────┐
│ roblox/sdk.* │ │ framework/gui  │  (snapshot do mundo) / (painel ImGui)
│  leitura de  │ │ + widgets/tema │
│  entidades   │ └───────────────┘
└───────┬──────┘
        │
┌───────▼──────────┐
│ roblox/memory.*  │  (attach + ReadProcessMemory/WriteProcessMemory)
└───────┬──────────┘
        │
┌───────▼──────────┐
│ roblox/offsets.* │  (tabela nomeada + JSON + resolver por assinatura/RVA)
└──────────────────┘
```

Separação importante (e usada no código):
- `memory` sabe falar com o processo (bytes). Não sabe o que é “player”.
- `offsets` sabe os deslocamentos nomeados. Não lê lógica de jogo.
- `sdk` sabe interpretar estruturas do alvo (instance/player/character/camera) usando offsets + memory.
- `features` consome `WorldSnapshot` e produz ações/desenho.
- `framework/gui` só mexe em `g_cfg` e chama ações (attach/save/load). Não conhece endereços.

## 2. Ponto de entrada e loop (`main.cpp`)

O `main.cpp` faz quatro coisas:

1. **Janela Win32** (`CreateWindowW`) com classe própria e `WndProc`.
   - `WndProc` encaminha mensagens para `ImGui_ImplWin32_WndProcHandler` primeiro.
   - trata `WM_SIZE` (resize do swapchain), `WM_DPICHANGED` (DPI), `WM_DESTROY`.
2. **Device D3D11**: cria `IDXGISwapChain` + `ID3D11Device` + `ID3D11DeviceContext` + `ID3D11RenderTargetView`.
   - no resize: solta RTV, `SwapChain->ResizeBuffers`, recria RTV. Esse caminho é obrigatório; sem ele o overlay quebra ao redimensionar.
3. **ImGui**: cria contexto, carrega fontes (`framework/data/fonts.cpp`), inicializa backends `ImGui_ImplWin32_Init` + `ImGui_ImplDX11_Init`.
4. **Loop**:
   - drena mensagens (`PeekMessage`/`DispatchMessage`), sai no `WM_QUIT`;
   - começa frame (`ImGui_ImplDX11_NewFrame`, `ImGui_ImplWin32_NewFrame`, `ImGui::NewFrame`);
   - tick de input/config (hotkeys: menu toggle / panic);
   - chama `rbx::g_features.Tick()` (atualiza snapshot, aplica lógica) e `rbx::g_features.RenderOverlay(draw_list)` (desenha ESP/radar no draw list do background);
   - desenha o painel (`gui::Render()`);
   - `ImGui::Render()` + `OMSetRenderTargets` + `ClearRenderTargetView` + `ImGui_ImplDX11_RenderDrawData` + `Present`.

Ponto de engenharia: overlay e lógica são desacoplados do frame rate do jogo alvo porque o processo é externo. O tick lê memória no ritmo do próprio loop; leituras caras devem ser rate-limitadas.

## 3. Anexar e ler memória (`roblox/memory.hpp/.cpp`)

Padrão usado (externo, read-only por padrão):

- **Encontrar processo**: snapshot de processos (`CreateToolhelp32Snapshot` + `Process32First/Next`) por nome (`RobloxPlayerBeta.exe` no exemplo).
- **Abrir handle**: `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid)`.
  - `writable_` é calculado a partir do acesso real obtido; o código trata leitura parcial/sem write como estado explícito (`status_`).
- **Base do módulo**: `EnumProcessModulesEx` / toolhelp de módulos para obter `base_address_` do `.exe` alvo.
- **Janela do alvo**: enumeração de janelas para achar `HWND` do PID (usado para checar foco / coordenadas).
- **Leitura**:
  - `ReadProcessMemory(handle_, (LPCVOID)addr, buffer, size, &bytesRead)`; retorna sucesso só se `bytesRead == size` (leitura parcial é falha).
  - wrappers tipados `read<T>(addr)` retornam `std::optional<T>`/valor default seguro.
  - `read_string` lê bytes com limite e corta no terminador nulo.
- **Escrita** (quando a feature pede): `WriteProcessMemory`; protegida por verificação de `writable_`.
- **Validação de ponteiro**: antes de desreferenciar, o código confere se o endereço é não-nulo e plausível (alinhamento/canonical em x64, e dentro de range esperado). `VirtualQueryEx` é a checagem de fronteira correta quando se quer garantir `MEM_COMMIT`.
- **Lifetime**: handle/estado protegidos por `std::mutex`; `detach()` fecha handle e zera estado. O tick trata “processo saiu” como desconexão (re-attach no próximo ciclo).

Regras que o código segue e que você deve manter em um projeto desse tipo:
- um handle por alvo;
- nunca assumir leitura completa;
- nunca usar ponteiro lido sem validar;
- tratar `pid` morto / janela fechada como caminho normal, não crash.

## 4. Offsets (`roblox/offsets.hpp/.cpp`)

Offsets são dados de versão, não constantes mágicas espalhadas. O projeto centraliza em `struct Offsets` (`namespace rbx::g_offsets`) com campos nomeados:

```cpp
uintptr_t DataModel_PlaceId = 0x...;
uintptr_t VisualEngine_ToDataModel = 0x720;
// ...
```

Características do sistema:
- **Nomeação por significado** (`Humanoid_Health`, `Camera_CFrame`, `VisualEngine_ViewMatrix`) — não por “0x1D0”.
- **Metadados de versão**: `version`, `updated_at`, `game` para saber de qual build os valores vieram.
- **Bloco de resolução de funções (`fn::`)**: RVAs para funções internas do alvo (ex.: `world_to_screen_rva`, `print_rva`), resolvidas contra `base_address_`.
- **Carregamento/override por JSON** (`offsets.json`): permite atualizar offsets sem recompilar. O loader valida tipos/campos.
- **Offsets voláteis** (comentário `// volatile:` no código): candidatos a assinatura/AOB quando mudam por patch.

Como portar para outro alvo:
1. Defina a struct de offsets com nomes do domínio.
2. Carregue de JSON (ou gere header) a partir de dump/cheat engine/ReClass.
3. No código, só acesse `g_offsets.Campo`. Zero literal de offset fora da struct.
4. Para campos que quebram todo patch, troque constante por *signature scan* (AOB) + offset relativo.

## 5. SDK / snapshot do mundo (`roblox/sdk.hpp/.cpp`)

O SDK converte memória bruta em tipos úteis.

### Tipos base
- `Vec2/Vec3/Matrix4` com operações mínimas (`Dot`, distância, `WorldToScreen`).
- Matrizes/ângulos declarados no formato que o alvo usa (row/column major, handedness) — isso precisa bater com a câmera real; erro aqui = ESP torto/espelhado.

### Snapshot
```cpp
struct WorldSnapshot {
    bool valid = false;
    std::uint64_t frame_id = 0;
    float delta_seconds = 0.f;
    CameraData camera;
    LocalPlayerData local_player;
    std::vector<PlayerData> players;
    std::string status_text;
};
```

O `capture_world()` (chamado pelo engine) monta um snapshot por frame:
- lê ponteiro de `VisualEngine`/`DataModel` (cadeia de ponteiros a partir da base do módulo + offsets);
- lê câmera (`view matrix`, posição, FOV, dimensões);
- resolve player local e lista de players (walk na lista de instâncias/children conforme a engine do alvo);
- para cada entidade: posição, health, nome, time, etc., com validação de ponteiro a cada passo;
- calcula `WorldToScreen` para pontos que o ESP vai usar.

Pontos críticos implementados:
- **cadeia de ponteiros com validação por nível**: se um nó é nulo/inválido, aborta aquela entidade, não o processo.
- **limite de iterações** em loops de lista (evita loop infinito por memória corrompida).
- **snapshot é imutável durante o render**: o render só lê o snapshot pronto; isso evita race entre leitura e desenho.

## 6. Engine de features (`roblox/features.hpp/.cpp`)

### Config
`CheatConfig g_cfg` contém todo o estado togglável (ESP, aim, triggerbot, movement, world, UI, hotkeys). Valores padrão definidos em um lugar; GUI altera `g_cfg`; engine lê `g_cfg`.

### Tick
`FeatureEngine::Tick()`:
- mede delta time;
- confirma attach (`g_memory.attach()`/estado) — reanexa se o processo apareceu;
- chama `sdk::capture_world()` para obter `WorldSnapshot`;
- roda features que precisam agir (aim/triggerbot/movement) antes ou depois do snapshot conforme dependência;
- aplica “pânico” (`End` desliga tudo).

### Render
`FeatureEngine::RenderOverlay(draw_list)`:
- desenha no `ImGui::GetBackgroundDrawList()` (overlay acima do jogo/janela, independente do painel);
- para cada `PlayerData`: se `world_to_screen` válido e dentro da tela, desenha box/skeleton/name/health/tracer conforme `g_cfg`;
- radar/FOV circle/crosshair seguem a mesma lógica: ler cfg + snapshot, desenhar primitiva.

### Aimbot/triggerbot (padrão)
- seleciona alvo por menor distância ao crosshair dentro do FOV (`g_cfg.aim_fov`);
- calcula ângulo delta até o bone alvo;
- aplica smoothing (`alpha` por frame, clamp);
- só atua se hotkey ativa e janela do alvo em foco;
- triggerbot: checa ray/hover/crosshair sobre alvo válido + delay.

### Escrita em memória (features “World/Movement”)
Features como speed/jump/gravity escrevem valores em campos do objeto (ex.: `Humanoid.WalkSpeed`). O padrão seguro:
- checar `g_memory.writable()`;
- checar ponteiro do objeto;
- escrever tipo exato (`float`/`int`), nunca buffer maior;
- ler de volta quando a correção importa.

## 7. GUI / tema (`framework/`)

- `gui.cpp` monta o painel: sidebar, abas, widgets.
- `widgets/*` são componentes ImGui custom (checkbox, slider, keybind, color picker, dropdown, notifications).
- `data/theme.*` / `data/settings.*` definem paleta e persistência.
- `background/*` desenha fundo/imagem/efeito.

Regra de design do projeto (do `DESIGN.md`): cores vêm da rampa/tema (`clr->*` / `var->style`), não de fill avulso por widget — mantém consistência visual.

## 8. Build (Visual Studio / MSVC)

- `framework.sln` + `example_win32_directx11.vcxproj`.
- Configs: Debug/Release, Win32/x64 (o binário distribuído é Release|x64).
- Toolset: v143 (VS2022).
- Linguagem: C++20.
- Subsystem: Windows.
- Includes: `.` , `..\..\..` (raiz imgui), backends imgui, freetype include.
- Libs: `d3d11.lib;d3dcompiler.lib;dxgi.lib;freetype.lib`.
- Fontes compiladas: `main.cpp`, todos os `framework/*.cpp` necessários, `roblox/*.cpp`, imgui core + backends `imgui_impl_win32.cpp` + `imgui_impl_dx11.cpp` + `imgui_freetype.cpp`.

Para reproduzir do zero:
```bat
:: Developer Command Prompt for VS 2022
msbuild framework.sln /p:Configuration=Release /p:Platform=x64 /m
```

## 9. Checklist para implementar um projeto equivalente

1. **Decida externo vs interno.** Externo = processo separado, `ReadProcessMemory`, overlay próprio (mais simples/estável para leitura+overlay). Interno = DLL injetada, hooks/render direto (necessário para algumas features). Este projeto é externo.
2. **Crie o loop de overlay** (Win32 + DX11 + ImGui) e confirme que desenha um quadrado/FPS antes de qualquer memória.
3. **Implemente memory attach** com: achar PID, abrir handle, pegar base, ler um valor conhecido, tratar falha.
4. **Monte a tabela de offsets** nomeada + JSON. Nunca hardcode offset no meio da lógica.
5. **Defina o snapshot** (camera + entidades) e valide cada ponteiro.
6. **Implemente WorldToScreen** e teste com um ponto fixo antes do ESP completo.
7. **Desenhe ESP** por cima do snapshot (somente leitura).
8. **Adicione features de escrita/input** só depois do pipeline de leitura estar estável; gate por foco/tecla/writable.
9. **Trate resize, perda de device, processo fechando, ponteiro inválido, leitura parcial.**
10. **Separe config de lógica** (`g_cfg`) e exponha no GUI.

## 10. Limites e notas honestas

- Offsets e layouts são específicos de versão/build do alvo. O bloco em `offsets.hpp` carrega `version/updated_at`; quando o alvo atualiza, campos marcados `volatile` ou dependentes de layout precisam ser revalidados (dump, ReClass, assinatura, CE).
- Leitura externa depende de acesso ao processo; alvos com proteção kernel/anti-tamper podem bloquear `OpenProcess`/RPM — aí a arquitetura muda (driver, modo kernel, ou outro boundary), e isso não está implementado neste código.
- Recursos que escrevem memória (`WalkSpeed`, etc.) dependem de `writable_` e do layout correto do objeto remoto.
- O código é fornecido para estudo de engenharia de overlay/memória/UI; uso contra software de terceiros deve respeitar permissão e termos aplicáveis.
