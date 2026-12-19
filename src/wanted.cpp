#include "wanted.h"

#include "config.h"
#include "gta1.h"
#include "overlay.h"

#include <windows.h>
#include <algorithm>

// Im Spiel bleibt eine Fahndung, bis man umlackiert, bestochen hat oder verhaftet wird. Hier fällt sie nach einer
// Weile ohne neue Straftat um eine Stufe. Solange ein verfolgender Wagen in der Nähe ist, steht die Zeit still: man
// muss die Polizei erst abschütteln.
namespace wanted
{
    namespace
    {
        constexpr float kNear = 6.0f;   // Blöcke, etwa bis zum Bildrand

        DWORD g_last = 0, g_waited = 0;
        int g_level = 0, g_points = 0;
    }

    void Tick()
    {
        const DWORD now = GetTickCount(), dt = std::min<DWORD>(now - g_last, 100);
        g_last = now;
        int level = 0, points = 0;
        if (!g_cfg.wantedDecay || !gta1::IsSinglePlayer() || !gta1::GetWanted(level, points))
        {
            g_waited = 0;
            return;
        }
        if (gta1::RunState() != 1 || overlay::MenuActive())
            return;
        // Jede Straftat bringt Punkte und lässt die Zeit neu beginnen
        if (level != g_level || points > g_points)
            g_waited = 0;
        g_level = level;
        g_points = points;
        if (level < 1 || (g_cfg.wantedDecay == 1 && level > 1) || gta1::ChasedWithin(kNear))
            return;
        g_waited += dt;
        if (g_waited >= (DWORD)g_cfg.wantedDecaySeconds * 1000)
        {
            g_waited = 0;
            gta1::LowerWanted();
        }
    }
}
