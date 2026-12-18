#pragma once
// B2 stealth audit - headless (sem imgui aqui; o desenho fica no gui.cpp).
//
// O que cada check responde: um scanner usermode externo (ou o proprio Hyperion lendo
// o EPROCESS/handles do nosso PID) consegue ver isto? Todos os checks sao leitura local,
// nenhum deles escreve no processo do Roblox.
#include <cstdint>
#include <string>
#include <vector>

namespace audit
{
    enum class Level
    {
        ok = 0,
        info = 1,
        warn = 2,
        bad = 3
    };

    struct Check
    {
        std::string name;    // tecnico, ingles
        std::string detail;  // leitura para o operador, pt-br
        Level level = Level::info;
    };

    struct Report
    {
        bool ran = false;
        bool deep_ran = false;
        double stamp = 0.0;        // GetTickCount64 / 1000 no fim do scan
        double seconds = 0.0;
        int score = 0;             // 0 = limpo, 100 = exposto
        std::string verdict;
        std::vector<Check> checks;
    };

    // Dispara o scan numa thread propria. deep = true inclui a varredura de handles
    // (NtQuerySystemInformation) e a checagem de assinatura digital de cada modulo.
    void run(bool deep);

    // Chame uma vez por frame: colhe o resultado quando a thread termina.
    void tick();

    bool busy();
    const Report& report();
}
