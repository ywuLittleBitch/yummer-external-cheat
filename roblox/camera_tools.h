#pragma once
// Camera takeover: silent aim (CFrame write), freecam e wallpeek.
// Tudo aqui depende de Camera.CFrame (0xC0) e Camera.Position (0xE4) resolvidos no
// offsets.json. Sem eles a Camera e dirigida pelo engine (CameraType != Scriptable) e
// qualquer escrita volta no frame seguinte.
#include "sdk.hpp"

namespace rbx::camera_tools
{
    enum class Owner
    {
        None = 0,
        Aim,
        Wallpeek,
        Freecam
    };

    // Ownership do Camera.CFrame neste frame. O ultimo escritor vence; freecam sempre
    // escreve por ultimo para nao ser arrancado por um aim ativo.
    void init();
    void shutdown();

    // Le o estado atual (posicao/direcao) e assume a camera: CameraType = Scriptable,
    // guarda NearPlaneZ e o tipo original para restaurar depois.
    bool acquire(Owner who);

    // Devolve a camera ao engine (restaura CameraType e NearPlaneZ) se quem pediu
    // ainda for o dono. Chamar com o dono errado e no-op.
    void release(Owner who);

    // Escreve o CFrame (48 bytes) mirando de `eye` para `target`.
    bool aim_at(Owner who, const Vec3& eye, const Vec3& target);

    // Processa freecam e wallpeek (input + escrita). Chamar uma vez por frame, depois
    // do aimbot, para o freecam ter a ultima palavra.
    void tick(const WorldSnapshot& snap, float dt, bool menu_open);

    bool active();
    Owner owner();

    // Diagnostico para a UI.
    struct Status
    {
        bool  supported = false;   // Camera.CFrame/Position resolvidos
        bool  owned = false;
        Owner owner = Owner::None;
        float eye_x = 0.f, eye_y = 0.f, eye_z = 0.f;
        float speed = 0.f;
        float near_plane = 0.f;
        int   camera_type = -1;
    };
    Status status();
}
