#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Die 256-Farben-Grafik des Originals. Neben jeder styleNNN.g24 (24 Bit) liegt eine styleNNN.gry, die Grafik für die
// 8-Bit-Fassung unter DOS: eine gemeinsame Palette und in den drei US-Städten eigene, schlichtere Kacheln.
namespace lowcolor
{
    // Beim Levelstart mit der Style-Datei, die das Spiel öffnen will. Ist die 8-Bit-Grafik eingeschaltet, entsteht
    // aus der .gry eine Datei im Aufbau der .g24, und ihr Pfad kommt zurück; sonst (oder wenn die Dateien nicht
    // zusammenpassen, wie in London) der unveränderte Pfad.
    std::wstring StyleToLoad(const std::wstring& g24);

    // Das Level läuft mit anderer Grafik als jetzt eingestellt (wirkt erst beim nächsten Levelstart)
    bool NeedsNewLevel();

    // Die Palette der 8-Bit-Fassung als 0x00RRGGBB; nullptr, wenn es keine .gry gibt
    const uint32_t* Palette();
}
