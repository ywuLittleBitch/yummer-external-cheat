# DESIGN.md — yummer hub

Sistema visual do hub. Tudo que aparece na tela passa por dois canais e só por dois.

| canal | o que é | quem escreve |
|-|-|-|
| `clr->*` | paleta `ImColor` que os widgets custom pintam | `c_theme::apply()` |
| `var->style` | tabela `colors[style_col_*]` + escalares de geometria | `c_theme::apply()` |

Se um widget precisa de uma cor, ele pega uma rung da rampa. Se ele inventa um fill
próprio, o painel passa a parecer colado — é o bug visual número um daqui.

---

## 1. Rampas

### Superfícies — ordem é back-to-front, não é papel

```
surface_root  <  surface_panel  <  surface_inset  <  surface_raised  <  surface_hover  <  surface_active
```

`overlay` (popup/dropdown/tooltip) flutua acima de tudo e é a única superfície que pode
ter alpha alto sem virar lama. Regra: nada desenhado em cima de outra coisa pode estar
numa rung mais baixa que ela.

Passo de luminância entre rungs: **6 a 12 pontos**. Mais que isso e os painéis param de
ler como camadas de um corpo só e começam a ler como janelas separadas.

### Texto — três tiers, mais o desligado

| token | uso |
|-|-|
| `text_high` | título, valor, label ativo |
| `text_mid` | corpo, descrição de feature |
| `text_low` | caption, metadata, hint |
| `text_disabled` | linha indisponível |

Piso de contraste: `text_mid` sobre `surface_panel` nunca abaixo de **4.5:1**;
`text_low` nunca abaixo de **3:1**. Texto é a única coisa que não pode ser "estilosa"
às custas de leitura.

### Acento

| token | uso |
|-|-|
| `accent` | ação primária, estado selecionado, fill de slider/checkbox |
| `accent_hover` | acento sob o cursor |
| `accent_ink` | texto/glifo em cima de acento sólido |
| `accent_glow` | acento em alpha baixo — tint de linha selecionada, header |

`accent_glow` fica **abaixo de 20% alpha**. Acima disso ele vira fill e compete com o
acento sólido, e aí nada mais parece selecionado.

### Semânticas

`ok` / `warn` / `err` — só em notify, status de linha e ícone de título. Nunca como
cor de destaque decorativa.

---

## 2. Geometria

Cada skin carrega `ui_skin_metrics`:

```cpp
struct ui_skin_metrics
{
    float window_rounding;     // chanfro da janela principal
    float panel_rounding;      // section / group body
    float control_rounding;    // checkbox, botão, frame
    float border_size;         // 1px é o padrão; 0 = flat total
    float row_gap;             // respiro vertical entre linhas
    float scrollbar_rounding;
    float shadow_size;         // 0 desliga a sombra (window.cpp checa alpha)
    float window_alpha;        // 0.93 translúcido · 1.00 sólido
    bool  glass_sidebar;
};
```

Escala de raio: `control < panel < window`. Inverter isso faz o controle parecer maior
que o container e o olho perde a hierarquia na hora.

---

## 3. Skins

| # | nome | corpo | acento | raio | nota |
|-|-|-|-|-|-|
| 0 | Lumin | grafite frio | lavanda `#B0B4FF` | 12 | casa, identidade atual |
| 1 | Obsidian | preto OLED | Nothing red `#D71921` | 6 | contraste máximo, dot accent |
| 2 | Graphite | preto/preto | branco | 4 | mono, zero cor, tipo Vercel |
| 3 | Aurora | violeta vidro | `#B282FF` | 14 | único com alpha de corpo |
| 4 | Ember | marrom-preto | âmbar `#FFA348` | 12 | quente, bordas macias |
| 5 | Frost | slate frio | `#88C0D0` | 10 | mais calmo, menos screenshot |
| 6 | Terminal | quase-preto | fósforo `#33FF66` | 2 | cantos retos, sem sombra |

Troca em runtime: Database & Theme → **UI Skin**. `theme->apply(index)` reescreve os dois
canais inteiros, inclusive `ImGui::GetStyle()`, então popup nativo e resize grip acompanham.

O color picker de acento sobrescreve **só** `clr->accent` — o resto do skin fica. É o caminho
pra tirar variação sem perder a geometria.

---

## 4. Adicionar um skin

Um bloco na tabela `g_skins` em `framework/settings/theme.cpp`. Ordem dos 21 tokens:

```
root · panel · inset · raised · hover · active · overlay
border_soft · border_strong · shadow
text_high · text_mid · text_low · text_disabled
accent · accent_hover · accent_ink · accent_glow
ok · warn · err
```

Nada mais precisa ser tocado — nem widget, nem tab, nem ini. Se um skin novo exigir
mexer em widget, o token que faltou é o bug, não o widget.

---

## 5. O que não fazer

- **Não** pintar com `ImGuiCol_*` cru. O caminho é `style_col_*` / `clr->*`.
- **Não** usar branco puro como texto de corpo em skin OLED — `text_mid` existe pra isso.
- **Não** empilhar alpha. Dois fills translúcidos viram uma terceira cor que não está em
  rampa nenhuma e some quando o fundo muda.
- **Não** misturar raio de controle com raio de painel.
- **Não** deixar `border_size` 1 com raio 2 — a borda engole o chanfro e o canto vira sujeira.

---

## 6. Biblioteca de referência

`_refs/` na raiz do projeto. Extraído dos pacotes de GUI entregues:

| pasta | conteúdo |
|-|-|
| `gui` | kit de UI em C++ (anim, background, checkbox, …) |
| `nameplace` | place/name generator + UI |
| `imgui-menu-22` | coleção grande de menus ImGui |
| `imgui-menus-main` | menus ImGui, variante |
| `neko-remake` | menu remake |
| `loader-2` | loader CS2 com assets e fontes |
| `clarity` | UI clarity |
| `calamari` | UI calamari |

Referência é referência: geometria, espaçamento e movimento se copiam; cor se re-deriva
da rampa daqui.

---

## 7. ESP Preview (janela 3D)

O preview não é desenho procedural: é o modelo `Mio` (glTF assado em `mio.blob`) renderizado
com o **mesmo device D3D11 do overlay**, dentro de uma janela ImGui separada.

| peça | arquivo | papel |
|-|-|-|
| renderer + overlay | `framework/preview/esp_model.cpp` | parse do blob, skinning CPU, shaders, câmera, ESP |
| contrato público | `framework/preview/esp_model.h` | `draw()`, `draw_window()`, `ready()` |
| asset | `framework/preview/mio.blob` | 10.7 MB, RCDATA id 1 |
| script de recurso | `framework/preview/mio.rc` | `1 RCDATA "mio.blob"` |

**Como abre.** O botão *Open Preview* na aba Visuals (e na aba Appearance) alterna
`rbx::g_cfg.preview_window`. A janela é arrastável pelo header, redimensionável, e o `X`
fecha. Nada de viewport embutido no hub — o hub fica em 900 de largura e o preview vive
fora dele.

**Pipeline.** Header `MIO1` (vert, index, node, joint, prim, chan, tex, duration), vértices de
52 bytes, índices u32, tabela de TRS por nó, mapa joint→node com inverse bind matrices,
prims com material, canais de animação e PNGs embutidos decodificados por WIC. Pose em `t`
com slerp nos tracks de quatérnio, matrizes de mundo resolvidas pai-antes-do-filho, skin =
mundo × IBM. Câmera enquadrada uma vez nos limites dos joints em `t=0` (fov 28°, aspecto
corrigido) e mantida.

**Desenho.** `ImDrawList::AddCallback` com save/restore completo do estado D3D — shaders,
constant buffers, input layout, VB/IB, topologia, rasterizer, blend, depth, SRVs, sampler,
viewport e scissor. O depth target é recriado quando o back buffer muda de tamanho. Ordem
por prim: blend ? depth-write off : depth on; `cull_none` por material.

**Overlay.** A geometria ESP lê direto de `rbx::g_cfg` — box (Full 2D, Corner, OBB 3D), fill,
outline, espessura, cores (enemy/team/friend/priority), skeleton com joints, head circle,
health bar + texto, nome, distância, snaplines e pulso de prioridade. O que se configura em
Visuals é o que a figura mostra, no mesmo frame.

**Regras de tema.** O preview não usa `clr->accent` nem alpha de painel: com `cust_enabled` o
acento pode ir a zero e o alpha do `clr->child` dobra, o que apagaria texto e vazaria o
fundo. As cores de ESP vêm do próprio `g_cfg`; o bed da janela é mistura opaca de
`clr->child`/`clr->layout`.

**Persistência.** `preview_window`, `preview_follow`, `preview_health` e `preview_distance`
entram no `lumin_roblox.cfg`. Com *Follow Selection* ligado o alvo vem do jogador escolhido
na aba Players; desligado, o sandbox usa os dois sliders da aba Appearance.

**Compatibilidade.** O código de texto usa `ImFont::FontSize` + `gui->text_size`, porque este
build é ImGui 1.91 (sem `ImFontBaked`). Se o atlas ainda não tem o tamanho pedido,
`font->get()` devolve nulo e o desenho cai em `ImGui::GetFont()`.


## 8. Fundo personalizado (imagem / GIF)

`framework/background/` substitui o loader antigo, que tinha dois defeitos fatais: só
decodificava o frame 0 do GIF e multiplicava a imagem pela cor do tema (`cust_window`). Em
tema escuro esse multiplicador caía para ~0.02 e o wallpaper virava um retângulo preto
cobrindo o hub inteiro — o menu "sumia".

**Decode.** WIC abre o arquivo, `GetFrameCount` dá o número de frames, cada frame passa por
`IWICBitmapScaler` (só quando precisa reduzir) e `IWICFormatConverter` para
`32bppPBGRA`. Frames parciais do GIF são compostos source-over num canvas acumulado, e o
delay vem de `/grctlext/Delay` (centésimos; abaixo de 2 vira 100 ms, como nos navegadores).

**Memória.** Orçamento de 640 MB e 600 frames. GIF acima de 1600 px no lado maior é reduzido
por Fant; se ainda estourar o orçamento, a escala cai até 0.20. Imagem estática aceita até
4096 px. Um único `Texture2D` dinâmico (`D3D11_USAGE_DYNAMIC`) recebe o frame atual por
`Map(WRITE_DISCARD)` — sem uma textura por frame.

**Desenho.** `AddImageRounded` no draw list da janela, com UV em *cover* (preserva a
proporção e corta o excesso) e cantos arredondados iguais aos do hub. A cor vem de
`bg_img_tint` (branco por padrão), com `bg_img_gamma` e `bg_img_bright` por cima. Um
scrim preto (`bg_img_scrim`, 35% por padrão) mantém o texto legível sobre wallpaper claro.

**Reload.** O caminho é comparado a cada frame; o `mtime` é conferido a cada 1 s; falha de
decode tenta de novo a cada 2 s. O seletor de arquivo roda numa thread própria — antes ele
era modal dentro do loop de render e congelava o overlay enquanto a janela estava aberta.

**Persistência.** `bg_img_enabled`, `bg_img_path`, `bg_img_opacity`, `bg_img_speed`,
`bg_img_gamma`, `bg_img_bright`, `bg_img_tint_x/y/z` e `bg_img_scrim`.
