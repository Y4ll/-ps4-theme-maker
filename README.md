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

## App de la PS4: Theme Studio
Carpeta `app/` (OpenOrbis, compilada con GitHub Actions, base: McStore). La v1 muestra un menu minimalista,
lista los temas de `temas.json` (los que crea el generador) y baja el PKG a `/data/pkg`.
El menu "Temas animados" muestra solo los temas animados (los creados con `kind = animated` en Actions).
Aun NO convierte fotos dentro de la PS4: las opciones "Foto desde iPhone" y "Buscar fondos" son marcadores.

### Actualizacion automatica (igual que McStore)
- `VERSION` (raiz) se pasa al Makefile como `APP_VERSION`. Sube el numero para publicar una version nueva.
- Al cambiar `app/**` o `VERSION`, el workflow "Build app PKG" compila y publica `ThemeStudio.pkg` y `app_update.json` en el repo.
- En la PS4: **L3** busca version nueva; **L3** otra vez baja `ThemeStudio-<version>.pkg` a `/data/pkg`. Se instala a mano desde Package Installer (no se instala sola).
- Al abrir, la app borra los `ThemeStudio-*.pkg` viejos ya instalados.
