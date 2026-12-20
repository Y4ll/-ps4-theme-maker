# PS4 Theme Maker

Crea temas de PS4 (estaticos y animados) desde tu propia foto, GIF o video.
El generador corre en GitHub Actions; no necesitas PC.

## Uso desde el iPhone
1. En GitHub (Safari) sube tu foto/GIF/video a la carpeta `inputs/`.
2. Actions > "Build PS4 theme" > Run workflow. Pon la ruta (`inputs/foto.jpg`), el nombre y `static` o `animated`.
3. Cuando termine, descarga el artefacto `tema-ps4` y saca el `.pkg`.
4. Instalalo en la PS4 (GoldHEN > Package Installer) y aplica el tema en Ajustes > Temas.

## Notas
- Fotos: se recortan a 1920x1080 automaticamente.
- Animado: usa el sample de tema dinamico, reemplaza sus cuadros .dds con tu video (640x360, limite 6 MiB / 48 cuadros) y ajusta la velocidad.
- Es fpkg: el tema no sobrevive a un reinicio, hay que reaplicarlo.
- Cada build genera un Content ID nuevo automaticamente.
