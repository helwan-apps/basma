# Basma

A lightweight image viewer written in C with SDL2: colour adjustments, auto enhance, crop, resize, batch processing, thumbnails, EXIF info and undo/redo.

## Build on Arch / Helwan Linux

    git clone https://github.com/helwan-apps/basma.git
    cd basma/packaging
    makepkg -si

To try the local source without packaging:

    make && ./basma photo.jpg

## Shortcuts

| Key | Action |
|---|---|
| Left / Right | Previous / next image |
| + - f 1 F11 | Zoom in, zoom out, fit, actual size, fullscreen |
| a b c s g | Auto enhance, brightness, contrast, saturation, gamma (Shift to decrease) |
| m i p 0 | Grayscale, invert, sepia, reset adjustments |
| x t Enter | Crop, change ratio, apply |
| r R h v | Rotate right / left, flip horizontal / vertical |
| l k | Resize, batch process |
| e d n | Sliders, image info, thumbnails |
| Tab (hold) | Compare with original |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+C / Ctrl+V | Copy / paste |
| w o q | Save as, open, quit |
| Delete | Move to trash |
| Space [ ] | Slideshow, change its speed |
| F1 | Help |
| Esc | Close the open panel or mode, then quit |

## License

Basma is free software under the GNU General Public License, version 3 or (at your option) any later version (GPL-3.0-or-later). See [LICENSE](LICENSE).
