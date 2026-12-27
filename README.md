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
La PS4 no convierte imagenes: la app manda el pedido a GitHub y Actions crea el .pkg (ver "Crear temas desde la app").

### Actualizacion automatica (igual que McStore)
- `VERSION` (raiz) se pasa al Makefile como `APP_VERSION`. Sube el numero para publicar una version nueva.
- Al cambiar `app/**` o `VERSION`, el workflow "Build app PKG" compila y publica `ThemeStudio.pkg` y `app_update.json` en el repo.
- En la PS4: **L3** busca version nueva; **L3** otra vez baja `ThemeStudio-<version>.pkg` a `/data/pkg`. Se instala a mano desde Package Installer (no se instala sola).
- Al abrir, la app borra los `ThemeStudio-*.pkg` viejos ya instalados.

### Crear temas desde la app (v1.03)
Menu **Crear tema** (tambien "Foto desde iPhone" y "Buscar fondos"):
1. **Fondo**: en Safari abre `http://IP-de-la-PS4:8080` y sube una foto, GIF o video (hasta 25 MB), o pega la URL https de una imagen. O usa **Buscar fondos** (Wallhaven, por categoria; sin vista previa).
2. **Opciones** (Izq/Der): Modo Normal/Animado, Velocidad, Oscurecer, Desenfoque y Color de seleccion (Azul, Dorado, Blanco, Rojo). El modo Animado necesita un GIF o video.
3. **CREAR TEMA**: la app sube el archivo a `inputs/subidas/` y escribe `inputs/pedido.json` en el repo. Ese push lanza el workflow, que crea el .pkg (3 a 6 min). La app espera a que aparezca en `temas.json` y lo baja a `/data/pkg`.
4. Instala el PKG con Package Installer y aplicalo en Ajustes > Temas (es fpkg: hay que reaplicarlo tras reiniciar).

Token (una sola vez): crea un token de GitHub *fine-grained* solo para este repo con **Contents: Read and write**, y pegalo en la pagina de la PS4 (seccion "Token de GitHub"). Se guarda en `/data/themestudio/github_token.txt`.
El workflow tambien se puede lanzar a mano (Actions > Build PS4 theme) con los mismos ajustes.

## v1.04: los temas se crean dentro de la PS4 (sin GitHub ni token)

"Crear tema" lee la foto (JPG/PNG) o el GIF en la propia consola, la ajusta (oscurecer, desenfoque, color), genera las imagenes / la escena animada
y construye el .pkg firmado en `/data/pkg` (codigo: `app/src/imgdec.h`, `imgtheme.h`, `pkgbuild.h`). Se instala con Package Installer y se aplica a mano
en Ajustes > Temas > Personalizado. Animado: GIF o video (maximo 48 cuadros, 6 MB de escena). Velocidad "60 fps" = 0.0167 s por cuadro (con 48 cuadros el bucle dura 0.8 s).
Fotos HEIC/WebP: el iPhone las convierte a JPG antes de subirlas. Video: el iPhone (Safari) saca 48 cuadros del video (max 10 s) y los sube como JPG; la PS4 arma el tema. No soporta JPG progresivo ni WebP.

## v1.09 - videos leidos dentro de la PS4
Sube un video MP4/MOV (H.264) desde el iPhone y la PS4 lo lee con su propio decodificador (`app/src/h264.h`, `video.h`): saca 48 cuadros repartidos por todo el video (cualquier duracion) y arma el tema animado. Con "Como el original" el tema dura lo mismo que el video.
- No lee HEVC/H.265 (formato por defecto del iPhone): Ajustes > Camara > Formatos > "Mas compatible", o el boton "convertirlo en el iPhone".
- Son 48 cuadros como maximo: un video largo se ve como pase de diapositivas.
- Probado en el sandbox contra ffmpeg (identico bit a bit en los videos de prueba); aun sin probar en la PS4.

## v1.10 - modo "Animado MAXIMO"
Nuevo modo en Crear tema: 128 cuadros de 384x216 (en vez de 48 de 640x360). Mas fluido pero mas borroso. EXPERIMENTAL: otros proyectos dicen que la PS4 solo acepta 48 cuadros (CE-38196-7 al aplicar); eso no esta verificado. Si falla, usa "Animado (48 cuadros)".

## v1.11
Crear tema corre en un hilo con pila de 16 MB, el decodificador de video va en el heap y cualquier error interno se muestra como mensaje en vez de cerrar la app (CE-34878-0).

## v1.12
- Lee MP4 fragmentados (moof/trun), comunes en videos bajados de internet.
- Si el video es HEVC (iPhone), la pagina de Safari lo convierte sola a cuadros (la PS4 no decodifica HEVC) y se pulsa CREAR TEMA otra vez.

## v1.13 - calidad
- Compresor DXT1 mejorado (eje principal + minimos cuadrados): +1.6 dB de calidad en la misma escena.
- Nuevo modo "Animado CALIDAD": 24 cuadros de 960x540 (casi el limite de 6 MB). Experimental: no se sabe si la PS4 acepta 960x540.
- Calidad nativa 1280x720 = solo 13 cuadros por escena (460 KB cada uno), por el limite de tamano.

## v1.14 - Animado GRANDE
Un solo modo para calidad + fluidez: 128 cuadros de 640x360 (14.7 MB). Se apoya en la guia vieja de ConsoleMods (16 MB de cuadros, 34 cuadros 1280x720 = 15.6 MB), pero otros proyectos dicen que el limite real es 6 MiB (error CE-38196-7 al aplicar). Experimental: depende de tu PS4 (firmware 13.52). Si falla, usa "Animado (48 cuadros, seguro)". Se quitan los modos MAXIMO 384x216 y CALIDAD 960x540.

## v1.15 - un solo modo animado
Crear tema tiene solo Normal y Animado. Animado = 128 cuadros de 640x360 (hasta 16 MB) y siempre a la velocidad original del video/GIF. Ademas crea una copia segura `Tema-...-seguro.pkg` (48 cuadros, 6 MB) por si la PS4 rechaza la escena grande (CE-38196-7).

## v1.16 - prueba de limites
Modo "PRUEBA DE LIMITES": crea 6 temas del mismo video (P1 48 cuadros 640x360, P2 24 cuadros 960x540, P3 96 cuadros, P4 128 cuadros, P5 240 cuadros 480x272 = velocidad completa, P6 34 cuadros 1280x720) para averiguar que acepta la PS4 (CE-38196-7 = demasiado grande).

## v1.17 - limites reales
Segun las medidas hechas en consolas reales por otros proyectos (PS4-Ultimate-Theme-Creator, PS4ThemeTools): maximo 6 MiB de .dds Y maximo 48 cuadros (54 falla con CE-38196-7; 16 MB es falso). Por eso se quita el modo de 128 cuadros / 16 MB. Animado = 48 cuadros de 640x360 a la velocidad del video. PRUEBA DE LIMITES crea 5 temas (48, 53, 64, 96, 128 cuadros, todos < 6 MiB) para ver si el tope de cuadros se puede subir bajando la resolucion.

## v1.18 - duracion del tramo
El tema tiene como maximo 48 cuadros, asi que un video largo se veia a tirones (10 s = 5 cuadros/s). Nueva opcion "Duracion": usa solo los primeros 2, 3, 4, 6 o 10 s del video (24, 16, 12, 8 o 5 cuadros por segundo) o todo. Por defecto 4 s (12 cuadros/s). Solo para videos MP4/MOV.

## v1.19 - animacion con atlas
Probado en PS4 13.52: `<case>` puede cambiar `uv_offset`. El modo animado mete 64 cuadros de 480x272 en cada textura (8x8). "Animado" usa 1 atlas (64 cuadros); "Animado MAXIMO" hasta 4 (256 cuadros, 16 MB, sin probar en consola). No repite cuadros: si el video tiene menos, usa los suyos. Se quita la prueba de limites.

## v1.20 - icono nuevo
Icono de la app con la foto elegida.

## v1.21 - foto viva
Modo con la tecnica de los temas dinamicos de Sony: foto 1920x1080 con zoom y desplazamiento suaves (trans_time/trans_curve) y particulas de luz. Sin probar en consola.

## v1.22 - cuadros mas nitidos
Realce de bordes en los cuadros del modo animado (si no se pide desenfoque). Mismo peso y mismos cuadros.

## v1.23 - modo nitido
"Animado NITIDO": 125 cuadros de 672x384 (5 atlas de 5x5, unos 16 MB), hasta 5.2 s. "Animado LARGO": 256 cuadros de 480x272, hasta 10 s (probado en 13.52). Se quita el modo de 64.

## v1.24 - icono nuevo
Icono de la app con la foto elegida.

## v1.25 - un solo modo animado
960x544, 64 cuadros (2.7 s) que van y regresan. Se quitan "Foto viva", los otros modos animados y la opcion de duracion.

## v1.26 - color del menu
Opcion para el color de la pantalla de Ajustes (themecolor 0-7 y "casi negro") con ejemplo en la app. Sin probar en consola.

## v1.27 - mas colores de menu
Ocho colores mas con una capa sobre gris oscuro. Sin probar en consola.

## v1.28 - iconos propios
Desde la pagina del iPhone se pueden poner fotos propias en los iconos del menu (cuadros y barra de arriba). Sin probar en consola.

## v1.29 - hoja de iconos
Se puede subir una sola imagen con 18 iconos (4 columnas x 5 filas) y la pagina los recorta. Sin probar en consola.

## v1.30 - elegir iconos en la app
Fila "Iconos" en Crear tema: Mis iconos / Negros metal / Blancos / Los de la PS4, con vista previa. Sin probar en consola.

v1.30: color de menu "Blanco total" (sin probar).

## v1.31 - nombre del tema
Fila "Nombre" con teclado en pantalla. Sin probar en consola.

## v1.32 - teclado y raton USB
Menu > "Teclado y raton". Sin probar en consola.

## v1.33 - iconos nuevos
Iconos redibujados (planos, de linea). Sin probar en consola.

## v1.34 - iconos Angel dorado
Juego nuevo de iconos (simbolos de Phosphor, ver CREDITS.md). Sin probar en consola.

## v1.35 - Demonio y vista previa de fondos
Juego de iconos Demonio, 24 categorias de fondos y vista previa del tema al elegir fondo. Sin probar en consola.

## v1.36
La vista previa del tema sale en todas las filas al elegir fondo.
