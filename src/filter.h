#pragma once

// Bildfilter über dem fertigen Weltbild: weiche Texturen und das grobe Bild mit 256 Farben der DOS-Fassung.
// Alle brauchen 32 Bit Farbtiefe und ein Bild, aus dem sich zügig lesen lässt.
namespace filter
{
    void Smooth();      // Weltbild fertig, vor der Kippkamera: Texturen und Sprites weich zeichnen
    void Pixelate();    // nach der Kippkamera, vor dem HUD: grobe Pixel
    void Reduce();      // nach dem HUD des Spiels, vor den Anzeigen der Mod: auf die 8-Bit-Palette

    bool Available();
}
