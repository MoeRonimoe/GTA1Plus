#pragma once

// Fahndung, die sich von selbst abbaut ([Gameplay] WantedDecay), wie in GTA 2 bei einem Stern
namespace wanted
{
    // Einmal je Bild vor dem Zeichnen (Spiel-Thread)
    void Tick();
}
