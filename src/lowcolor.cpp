#include "lowcolor.h"
#include "config.h"
#include "gta1.h"
#include "log.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cstring>

namespace lowcolor
{
    namespace
    {
        using Bytes = std::vector<uint8_t>;
        using Clut = std::array<uint32_t, 256>;   // Farbtabelle wie in der .g24: B, G, R, 0

        // Kopf der .gry (Version 325) und der .g24 (Version 336), lauter uint32. Danach kommen die Teile in dieser
        // Reihenfolge; die Kacheln sind auf 16 KB aufgerundet, die Farbtabellen der .g24 auf 64 KB.
        enum GryHead { GVersion, GSide, GLid, GAux, GAnim, GPalette, GRemap, GRemapIndex, GObject, GCar, GSpriteInfo,
                       GSpriteGfx, GNumbers, GryHeadCount };
        enum G24Head { HVersion, HSide, HLid, HAux, HAnim, HClut, HTileClut, HSpriteClut, HCarClut, HFontClut,
                       HPalIndex, HObject, HCar, HSpriteInfo, HSpriteGfx, HNumbers, G24HeadCount };

        constexpr size_t kPage = 65536;
        constexpr int kPedRemaps = 64;
        constexpr int kCarRemaps = 12;
        constexpr int kSpriteKinds = 21;

        // Seitenflächen hat die .g24 in vier Helligkeiten (1,0 / 0,5 / 0,84 / 0,7); die Tabellen der .gry, die dem
        // entsprechen
        const uint8_t kSideTables[4] = { 0, 1, 11, 9 };

        // Tabelle der .gry je Farbvariante einer Figur (verglichen: ergibt dieselben Farben wie in der .g24)
        uint8_t PedTable(int remap)
        {
            static const uint8_t kFirst[7] = { 4, 3, 5, 14, 39, 40, 41 };
            if (remap < 7)
                return kFirst[remap];
            if (remap < 17)
                return (uint8_t)(131 + remap - 7);
            if (remap < 63)
                return (uint8_t)(142 + remap - 17);
            return 33;
        }

        bool s_levelLow = false;     // Grafik des laufenden Levels: ist sie die der 8-Bit-Fassung?
        bool s_levelKnown = false;

        bool ReadFile(const std::wstring& path, Bytes& out)
        {
            HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (f == INVALID_HANDLE_VALUE)
                return false;
            const DWORD size = GetFileSize(f, nullptr);
            DWORD got = 0;
            bool ok = size != INVALID_FILE_SIZE && size > 0;
            if (ok)
            {
                out.resize(size);
                ok = ::ReadFile(f, out.data(), size, &got, nullptr) && got == size;
            }
            CloseHandle(f);
            return ok;
        }

        bool WriteFile(const std::wstring& path, const Bytes& data)
        {
            HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f == INVALID_HANDLE_VALUE)
                return false;
            DWORD done = 0;
            const bool ok = ::WriteFile(f, data.data(), (DWORD)data.size(), &done, nullptr) && done == data.size();
            CloseHandle(f);
            return ok;
        }

        size_t RoundUp(size_t n, size_t step) { return (n + step - 1) / step * step; }
        uint16_t U16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
        void PutU16(uint8_t* p, int v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }

        struct Gry
        {
            uint32_t h[GryHeadCount];
            const uint8_t *tiles, *anim, *palette, *remap, *remapIndex, *object, *car, *spriteInfo, *spriteGfx;
            uint16_t numbers[kSpriteKinds];
            Clut colors;

            bool Open(const Bytes& d)
            {
                if (d.size() < sizeof(h))
                    return false;
                memcpy(h, d.data(), sizeof(h));
                if (h[GVersion] != 325 || h[GPalette] != 768 || h[GRemap] != 65536 || h[GRemapIndex] != 1024 ||
                    h[GNumbers] != kSpriteKinds * 2)
                    return false;
                for (uint32_t n : h)
                    if (n > 0x1000000)
                        return false;
                size_t o = sizeof(h);
                const auto take = [&](size_t n) { const uint8_t* p = d.data() + o; o += n; return p; };
                tiles = take(RoundUp(size_t(h[GSide]) + h[GLid] + h[GAux], 0x4000));
                anim = take(h[GAnim]);
                palette = take(h[GPalette]);
                remap = take(h[GRemap]);
                remapIndex = take(h[GRemapIndex]);
                object = take(h[GObject]);
                car = take(h[GCar]);
                spriteInfo = take(h[GSpriteInfo]);
                spriteGfx = take(h[GSpriteGfx]);
                const uint8_t* nums = take(h[GNumbers]);
                if (o > d.size())
                    return false;
                memcpy(numbers, nums, sizeof(numbers));
                // Palette wie für den Grafikchip: 6 Bit je Farbkanal
                for (int i = 0; i < 256; ++i)
                {
                    const auto full = [&](int c) { return uint32_t((std::min<int>(palette[i * 3 + c], 63) * 255 + 31) / 63); };
                    colors[i] = (full(0) << 16) | (full(1) << 8) | full(2);
                }
                return true;
            }

            Clut Table(int table) const
            {
                Clut c;
                for (int i = 0; i < 256; ++i)
                    c[i] = colors[remap[table * 256 + i]];
                return c;
            }
        };

        struct G24
        {
            uint32_t h[G24HeadCount];
            const uint8_t *clut, *palIndex, *object, *car, *spriteInfo, *spriteGfx;
            size_t clutBytes;
            uint16_t numbers[kSpriteKinds];

            bool Open(const Bytes& d)
            {
                if (d.size() < sizeof(h))
                    return false;
                memcpy(h, d.data(), sizeof(h));
                if (h[HVersion] != 336 || h[HNumbers] != kSpriteKinds * 2)
                    return false;
                for (uint32_t n : h)
                    if (n > 0x1000000)
                        return false;
                size_t o = sizeof(h) + RoundUp(size_t(h[HSide]) + h[HLid] + h[HAux], 0x4000) + h[HAnim];
                const auto take = [&](size_t n) { const uint8_t* p = d.data() + o; o += n; return p; };
                clutBytes = RoundUp(h[HClut], kPage);
                clut = take(clutBytes);
                palIndex = take(h[HPalIndex]);
                object = take(h[HObject]);
                car = take(h[HCar]);
                spriteInfo = take(h[HSpriteInfo]);
                spriteGfx = take(h[HSpriteGfx]);
                const uint8_t* nums = take(h[HNumbers]);
                if (o > d.size())
                    return false;
                memcpy(numbers, nums, sizeof(numbers));
                return true;
            }

            // Farbtabelle nach ihrer Nummer im Palettenindex (Kacheln, Sprites, Autos und Figuren, Schriften)
            bool Table(size_t index, Clut& out) const
            {
                if (index * 2 + 2 > h[HPalIndex])
                    return false;
                const size_t c = U16(palIndex + index * 2);
                if ((c / 64 + 1) * kPage > clutBytes)
                    return false;
                for (int i = 0; i < 256; ++i)
                    memcpy(&out[i], clut + c / 64 * kPage + i * 256 + (c % 64) * 4, 4);
                return true;
            }
        };

        // Sammelt die Farbtabellen der neuen Datei; gleiche teilen sich einen Platz
        struct Tables
        {
            std::vector<Clut> cluts;
            std::vector<uint16_t> index;

            void Add(const Clut& c)
            {
                size_t i = 0;
                while (i < cluts.size() && cluts[i] != c)
                    ++i;
                if (i == cluts.size())
                    cluts.push_back(c);
                index.push_back((uint16_t)i);
            }
        };

        // Aus der 8-Bit-Grafik eine Style-Datei im Aufbau der .g24. Sie unterscheidet sich im Wesentlichen darin, dass
        // jede Kachel und jedes Sprite auf eine eigene Farbtabelle verweist. Größen und Fahrwerte der Fahrzeuge sind
        // in beiden Dateien dieselben.
        const char* Convert(const Gry& g, const G24& t, Bytes& out)
        {
            if (g.h[GSide] != t.h[HSide] || g.h[GLid] != t.h[HLid])
                return "andere Kacheln";
            if (g.h[GObject] != t.h[HObject] || memcmp(g.object, t.object, g.h[GObject]) != 0 || g.h[GCar] != t.h[HCar] ||
                memcmp(g.car, t.car, g.h[GCar]) != 0)
                return "andere Fahrzeuge";
            // Die .g24 hat ein paar Anzeigen mehr (für hohe Auflösungen), am Ende der ersten Sprite-Art
            for (int k = 1; k < kSpriteKinds; ++k)
                if (g.numbers[k] != t.numbers[k])
                    return "andere Sprites";
            if (g.numbers[0] > t.numbers[0])
                return "andere Sprites";

            Tables tables;
            const Clut plain = g.Table(0);
            const int sides = g.h[GSide] / 4096, lids = g.h[GLid] / 4096, aux = g.h[GAux] / 4096;
            for (int i = 0; i < sides; ++i)
                for (uint8_t table : kSideTables)
                    tables.Add(g.Table(table));
            for (int i = 0; i < lids; ++i)
                for (int r = 0; r < 4; ++r)
                    tables.Add(i < 256 ? g.Table(g.remapIndex[i * 4 + r]) : plain);
            for (int i = 0; i < aux * 4; ++i)
                tables.Add(plain);
            const size_t tileTables = tables.index.size();

            // Sprites: alle mit der Grundpalette, nur die zusätzlichen Anzeigen behalten ihre eigene
            Bytes info, gfx(g.spriteGfx, g.spriteGfx + g.h[GSpriteGfx]);
            tables.Add(plain);
            size_t src = 0;
            const auto copySprites = [&](int count) {
                for (int i = 0; i < count; ++i)
                {
                    if (src + 10 > g.h[GSpriteInfo])
                        return false;
                    const uint8_t* s = g.spriteInfo + src;
                    const size_t deltas = size_t(s[2]) * 6;
                    if (src + 10 + deltas > g.h[GSpriteInfo])
                        return false;
                    // Breite, Höhe, Zahl der Änderungsbilder, Skalierung, Größe | Farbtabelle | Spalte, Zeile, Seite
                    info.insert(info.end(), s, s + 6);
                    info.insert(info.end(), 2, 0);
                    info.insert(info.end(), s + 6, s + 10 + deltas);
                    src += 10 + deltas;
                }
                return true;
            };
            if (!copySprites(g.numbers[0]))
                return "Sprite-Tabelle zu kurz";

            gfx.resize(RoundUp(gfx.size(), kPage));
            size_t page = gfx.size() / kPage;
            int x = 256, y = 256, rowHeight = 0;   // erzwingt beim ersten Sprite eine neue Seite
            size_t extra = 0;
            for (int i = 0; i < t.numbers[0]; ++i)
            {
                if (extra + 12 > t.h[HSpriteInfo])
                    return "Sprite-Tabelle zu kurz";
                const uint8_t* s = t.spriteInfo + extra;
                extra += 12 + size_t(s[2]) * 6;
                if (i < g.numbers[0])
                    continue;
                const int w = s[0], h = s[1];
                const size_t from = size_t(U16(s + 10)) * kPage + s[9] * 256 + s[8];
                Clut own;
                if (s[2] || !h || from + (h - 1) * 256 + w > t.h[HSpriteGfx] ||
                    !t.Table(t.h[HTileClut] / 1024 + U16(s + 6), own))
                    return "Anzeigen unlesbar";
                if (x + w > 256)
                {
                    x = 0;
                    y += rowHeight;
                    rowHeight = 0;
                }
                if (y + h > 256)
                {
                    page = gfx.size() / kPage;
                    gfx.resize(gfx.size() + kPage);
                    x = y = 0;
                    rowHeight = 0;
                }
                for (int j = 0; j < h; ++j)
                    memcpy(&gfx[page * kPage + (y + j) * 256 + x], t.spriteGfx + from + j * 256, w);
                uint8_t entry[12];
                memcpy(entry, s, sizeof(entry));
                PutU16(entry + 6, int(tables.index.size() - tileTables));
                entry[8] = (uint8_t)x;
                entry[9] = (uint8_t)y;
                PutU16(entry + 10, (int)page);
                info.insert(info.end(), entry, entry + sizeof(entry));
                tables.Add(own);
                x += w;
                rowHeight = std::max(rowHeight, h);
            }
            int rest = 0;
            for (int k = 1; k < kSpriteKinds; ++k)
                rest += g.numbers[k];
            if (!copySprites(rest))
                return "Sprite-Tabelle zu kurz";
            const size_t spriteTables = tables.index.size() - tileTables;

            // Farbvarianten der Fahrzeuge (ihre 12 Tabellen stehen in car_info bei +94), dann die der Figuren
            for (size_t o = 0; o + 174 <= g.h[GCar];)
            {
                for (int r = 0; r < kCarRemaps; ++r)
                    tables.Add(g.Table(g.car[o + 94 + r]));
                const int doors = U16(g.car + o + 172);
                if (doors > 10)
                    return "Fahrzeugtabelle unlesbar";
                o += 174 + size_t(doors) * 8;
            }
            for (int r = 0; r < kPedRemaps; ++r)
                tables.Add(g.Table(PedTable(r)));
            const size_t carTables = tables.index.size() - tileTables - spriteTables;
            if (carTables * 1024 != t.h[HCarClut])
                return "andere Farbvarianten";
            const size_t fontTables = t.h[HFontClut] / 1024;
            for (size_t i = 0; i < fontTables; ++i)
            {
                Clut own;
                if (!t.Table((size_t(t.h[HTileClut]) + t.h[HSpriteClut] + t.h[HCarClut]) / 1024 + i, own))
                    return "Schriftfarben unlesbar";
                tables.Add(own);
            }

            uint32_t h[G24HeadCount];
            h[HVersion] = 336;
            h[HSide] = g.h[GSide];
            h[HLid] = g.h[GLid];
            h[HAux] = g.h[GAux];
            h[HAnim] = g.h[GAnim];
            h[HClut] = uint32_t(tables.cluts.size() * 1024);
            h[HTileClut] = uint32_t(tileTables * 1024);
            h[HSpriteClut] = uint32_t(spriteTables * 1024);
            h[HCarClut] = uint32_t(carTables * 1024);
            h[HFontClut] = uint32_t(fontTables * 1024);
            h[HPalIndex] = uint32_t(tables.index.size() * 2);
            h[HObject] = t.h[HObject];
            h[HCar] = t.h[HCar];
            h[HSpriteInfo] = (uint32_t)info.size();
            h[HSpriteGfx] = (uint32_t)gfx.size();
            h[HNumbers] = t.h[HNumbers];

            Bytes cluts(RoundUp(h[HClut], kPage));
            for (size_t c = 0; c < tables.cluts.size(); ++c)
                for (int i = 0; i < 256; ++i)
                    memcpy(&cluts[c / 64 * kPage + i * 256 + (c % 64) * 4], &tables.cluts[c][i], 4);

            out.clear();
            const auto put = [&](const void* p, size_t n) {
                out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
            };
            put(h, sizeof(h));
            put(g.tiles, RoundUp(size_t(h[HSide]) + h[HLid] + h[HAux], 0x4000));
            put(g.anim, h[HAnim]);
            put(cluts.data(), cluts.size());
            put(tables.index.data(), h[HPalIndex]);
            put(t.object, h[HObject]);
            put(t.car, h[HCar]);
            put(info.data(), info.size());
            put(gfx.data(), gfx.size());
            put(t.numbers, sizeof(t.numbers));
            return nullptr;
        }

        std::wstring GryBeside(const std::wstring& g24)
        {
            const size_t dot = g24.find_last_of(L'.');
            return dot == std::wstring::npos ? std::wstring() : g24.substr(0, dot) + L".gry";
        }
    }

    std::wstring StyleToLoad(const std::wstring& g24)
    {
        s_levelKnown = true;
        s_levelLow = g_cfg.lowColor != 0;
        if (!s_levelLow || gta1::IsLondon())
            return g24;

        Bytes gryFile, g24File, made;
        Gry gry;
        G24 full;
        const char* why = nullptr;
        if (!ReadFile(GryBeside(g24), gryFile) || !gry.Open(gryFile))
            why = "keine lesbare .gry daneben";
        else if (!ReadFile(g24, g24File) || !full.Open(g24File))
            why = ".g24 unlesbar";
        else
            why = Convert(gry, full, made);
        if (why)
        {
            LOG("8-Bit-Grafik: %ls bleibt, nur die Farben werden reduziert (%s)", g24.c_str(), why);
            return g24;
        }

        wchar_t temp[MAX_PATH];
        const DWORD len = GetTempPathW(MAX_PATH, temp);
        if (!len || len >= MAX_PATH)
            return g24;
        const std::wstring dir = std::wstring(temp) + L"GTA1Plus";
        CreateDirectoryW(dir.c_str(), nullptr);
        const std::wstring path = dir + L"\\" + g24.substr(g24.find_last_of(L"\\/") + 1);
        if (!WriteFile(path, made))
        {
            LOG("8-Bit-Grafik: %ls lässt sich nicht schreiben", path.c_str());
            return g24;
        }
        LOG("8-Bit-Grafik: %ls aus der .gry erzeugt (%u KB)", path.c_str(), (unsigned)(made.size() / 1024));
        return path;
    }

    bool NeedsNewLevel()
    {
        // In London sind beide Fassungen gleich gezeichnet, dort genügt die Palette
        return s_levelKnown && s_levelLow != (g_cfg.lowColor != 0) && !gta1::IsLondon();
    }

    const uint32_t* Palette()
    {
        static Clut s_colors;
        static enum { Unread, Missing, Ready } s_state = Unread;
        if (s_state == Unread)
        {
            // In allen Städten und in London dieselbe Palette; Nummer 1 gibt es in jedem Ordner
            std::string map = gta1::MapFile();
            if (map.empty())
                return nullptr;
            map = map.substr(0, map.find_last_of("\\/") + 1) + "style001.gry";
            wchar_t path[MAX_PATH] = L"";
            MultiByteToWideChar(CP_ACP, 0, map.c_str(), -1, path, MAX_PATH);
            Bytes file;
            Gry gry;
            s_state = ReadFile(path, file) && gry.Open(file) ? Ready : Missing;
            if (s_state == Ready)
                s_colors = gry.colors;
            else
                LOG("8-Bit-Farben: %ls nicht lesbar", path);
        }
        return s_state == Ready ? s_colors.data() : nullptr;
    }
}
