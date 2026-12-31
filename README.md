# ⚠️ Project has moved
To decrease the activity of AI bot scraping, I'm moving the project to https://gitgud.io/Loxo/indexbourne.  
This repository will still be accessible here, but it won't receive any sort of activity. Please check the link above.

## IndexBourne
IndexBourne is an image editor that is aimed at editing indexed images using an 8-bit palette.
The primary goal for this project is to be an easy way to make/edit graphics to be used in GBA developement.

### Disclaimer
This project is still in early alpha and some features may be unstable (for example undo/redo), please back up your progress regularly!

### Features
- Easy palette management with non destructive color index swapping*
- Shared palette: multiple projects can share the same palette file, no need to adjust the colors for every image that needs it
- Quick export to [GRIT](https://github.com/devkitPro/grit) with a GUI to select the export options (GRIT must be installed)
- Basic layer support, IB projects can open in some other editors too!
- Animation support with spritesheet export

(*) For technical reasons, non destructive palette index swapping does not work correctly when using a shared palette

### Planned features
- More palette editing and generation tools
- More brushes
- More painting tools
- More format support, right now only R5G5B5 is supported
- Automatic palette generation when importing an image

### Building
See [BUILDING.md](./BUILDING.md)

IndexBourne is proudly 100% AI-free
