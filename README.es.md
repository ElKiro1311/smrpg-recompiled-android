# SMRPG Recomp para Android

[English](README.md) · **Español**

Port no oficial de **Super Mario RPG** (Nintendo Switch, 2023, versión 1.0.0) a **Android** por recompilación estática:
el programa del juego se traduce a C, se compila para el procesador del móvil o la consola portátil y corre sobre el
runtime de [LASRecomp](https://github.com/peiikai/LASRecomp) (servicios del sistema, kernel y NVN → Vulkan).

El port de Windows está en su propio repositorio:
[**smrpg-recompiled**](https://github.com/ElKiro1311/smrpg-recompiled).

> **Aviso legal.** Proyecto de aficionados, sin ánimo de lucro, **sin relación con Nintendo ni con Square Enix** y sin
> su respaldo. *Super Mario RPG* y *Mario* son marcas de Nintendo; el juego es © Nintendo / SQUARE ENIX. Ni este
> repositorio ni sus releases contienen archivos, código, gráficos, música o textos del juego. Para jugar hacen falta
> los archivos de **tu propia copia** del juego, ya extraídos (las carpetas `exefs` y `romfs` de la versión 1.0.0); no
> se dan instrucciones para obtenerlos. No compartas tu instalación, el código del juego compilado (`lasgame.so`) ni las
> texturas que vuelque el juego: son del juego.

## Estado

Alfa. Va a 60 FPS en una consola con Snapdragon 8 Gen 2 (AYN Thor, Adreno 740): vídeos, título, menús, exploración,
combates, guardar y cargar, en todo lo probado. Pide **Android 13 o más nuevo, un aparato ARM de 64 bits y Vulkan 1.3**;
en otras GPU no está probado. No hace falta un PC: la app compila el código del juego en el propio aparato la
primera vez.

Qué tiene: resolución interna desde 720p, escalado con Snapdragon GSR 1 y GSR 2 y con AMD FSR 1, generación de
fotogramas de Lossless Scaling (con **tu** copia), sombras más nítidas, combates a más de 60 FPS (experimental), texturas
HD, botones a tu gusto, los PS, el ataque y el ataque mágico de los enemigos ajustables del 50% al 300% (Trucos >
Dificultad), aceptar con el botón de abajo en los menús del propio juego (Controles > «Aceptar en los menús del
juego»), partidas en la nube compartidas con el PC con RecompLauncher, pausa en segundo plano y menús en inglés y en
español. Lo que cambia en cada versión, en inglés: [`CHANGELOG-ANDROID.txt`](CHANGELOG-ANDROID.txt).

## Mando táctil

Sin mando físico, un mando en la pantalla hace su trabajo: el stick y una cruceta a la izquierda, A B X Y a la derecha
con las letras de la consola, L y ZL, R y ZR y + y − arriba, y un botón pequeño de ajustes en la esquina inferior
izquierda que abre el menú de ajustes (como Atrás). Acepta varios dedos a la vez, cada uno con su control, y un toque
que empieza en otro sitio llega al juego como siempre. En Automático se aparta mientras se use un mando, y un toque en
la pantalla lo devuelve.

**Ajustes > Controles** tiene una sección para él: **Mostrar** (Automático, Siempre, Nunca), **Opacidad**, **Tamaño**,
**Editar la disposición** (mueve un control con un dedo, cambia su tamaño con dos y dale a «Listo» en el centro de la
pantalla al acabar) y **Reiniciar la disposición**. Se guardan con los demás ajustes, y el mando se queda fuera del
recorte de la cámara y de las esquinas redondeadas.

## Dos pantallas

En una consola portátil con dos pantallas propias, como la AYN Thor, la app pregunta la primera vez si quieres jugar en
una o en las dos. Con las dos, el juego se queda en la de arriba y la otra enseña el grupo, los enemigos en combate, los
objetos, los objetos clave, el diario de viaje y algunas opciones. Puedes cambiarlo cuando quieras en **Ajustes >
Controles > Segunda pantalla**. No es para televisores ni monitores.

## Instalar

Todo se hace en el aparato; no hace falta un PC.

1. Descarga `smrpg-recomp-android-<versión>.apk` de la
   [última release](https://github.com/ElKiro1311/smrpg-recompiled-android/releases) e instálalo.
2. Pon tu juego extraído en el aparato (memoria interna o tarjeta SD): una carpeta con las carpetas `exefs` y `romfs`
   de la versión 1.0.0, el juego base sin actualizaciones.
3. Abre la app y elige esa carpeta cuando te la pida (también busca hasta 4 niveles más abajo). Comprueba la versión y
   copia los archivos a su propia carpeta (unos 6,5 GB: deja **al menos 10 GB libres**).
4. Después compila el código del juego para tu aparato, una sola vez: una media hora en una AYN Thor
   (Snapdragon 8 Gen 2). El aparato se calienta, y la compilación va más despacio sola para bajar la temperatura.
   Mientras tanto puedes salir de la app: sigue trabajando. Si se cierra, la próxima vez sigue por donde iba.
5. Al terminar arranca el juego. La carpeta que elegiste se puede borrar después: la app guarda su propia copia.

El APK no lleva nada del juego: el código del juego sale de tus archivos, en tu aparato. En vez del paso 3 puedes
copiar tú `exefs/` y `romfs/` a `Android/data/org.smrpgrecomp.android/files/extracted/`.

El menú de ajustes se abre con el botón Atrás (o con Home en un mando), y sale en español si el idioma del juego es el
español (de España o de Latinoamérica: Vídeo > Idioma del juego). La generación de fotogramas usa el
`Lossless.dll` de tu copia de Lossless Scaling (de pago, en Steam), que copias a
`Android/data/org.smrpgrecomp.android/files/`: ni el repositorio ni el APK lo llevan ni lo descargan.

## Compilar

En Windows, con MSYS2 UCRT64. Hace falta el SDK de Android con `ndk;29.0.14206865`, `build-tools;36.0.0`,
`platforms;android-36` y `cmake;4.1.2`, y un JDK 17 o más nuevo, con sus rutas en un `local.env`, que git no sube (ver
[`local.env.example`](local.env.example)).

1. `tools/android/deps.sh arm64-v8a`: SDL3, FFmpeg (LGPL), Opus y shaderc, en `../deps/arm64-v8a`; y
   `tools/android/gen_deps.sh`: las herramientas que compilan el código del juego en el aparato (Python para Android,
   Capstone, Unicorn, LZ4 y Zig), en `../deps/arm64-v8a/gen`;
2. `make -j8 PLATFORM=android ABI=arm64-v8a`: `libmain.so`, en `build/android-arm64-v8a/`;
3. `tools/android/apk.sh arm64-v8a`: el APK, en `build/apk/`; se instala con `adb install`.

Para compilar el código del juego en el PC (para desarrollar), con tu juego extraído en `extracted/`,
`make gen PLATFORM=android ABI=arm64-v8a` antes del paso 2 compila también `lasgame.so`. `tools/hot_functions.txt`, las
funciones que el aparato compila con optimizaciones, sale de partidas de la versión de Windows: `tools/hot_list.py`
explica cómo.

## Fallos y sugerencias

En las [issues de este repositorio](https://github.com/ElKiro1311/smrpg-recompiled-android/issues), con
`lasrecomp.log` de la carpeta de datos del juego. No en las de LASRecomp: este port no es cosa suya.

## Créditos y licencias

- [LASRecomp](https://github.com/peiikai/LASRecomp), de Peiikai y colaboradores (MIT): el recompilador, el runtime y el
  renderizador. Su README original está en [`docs/README-LASRecomp.md`](docs/README-LASRecomp.md).
- [LASRecompAndroid](https://github.com/mamcjr/LASRecompAndroid), de mamcjr y colaboradores (MIT): cómo compilar el
  código del juego en el aparato (las herramientas del compilador, las funciones calientes y frías).
- [nxnative](https://github.com/seedds/nxnative): referencia de cómo se comporta este juego.
- [Snapdragon GSR](https://github.com/SnapdragonStudios/snapdragon-gsr) de Qualcomm, AMD FSR 1,
  [lsfg-vk-android](https://github.com/GameNative/lsfg-vk-android) (la generación de Lossless Scaling), Vulkan Memory
  Allocator, Dear ImGui, SMAA, SDL3, FFmpeg (LGPL), Opus, shaderc, y para el compilador Python, Capstone, Unicorn
  (GPL 2.0: su código fuente va en cada release), LZ4, Zig y musl, cada uno con su licencia, en `third_party/` y dentro
  del APK (`assets/licenses`).
- La puerta de partidas de [RecompLauncher](https://github.com/elripalda/RecompLauncher), de elripalda (GPL 3.0,
  [su licencia](tools/android/app/java/com/recomplauncher/savedoor/LICENSE)), sin cambios: deja que RecompLauncher, y
  ninguna otra app, lea y escriba la carpeta de partidas del juego, para las partidas en la nube compartidas con el PC.
- El código de LASRecomp y el de este port van con la licencia MIT de [`LICENSE`](LICENSE). La puerta de partidas va
  con la GPL 3.0 y forma parte de la app, así que **el APK entero se reparte bajo la GPL 3.0**; el código propio del
  port sigue siendo MIT, y todo el código está en este repositorio. Ninguna de estas licencias cubre Super Mario RPG ni
  nada de Nintendo, y lo de `third_party/` conserva su propia licencia.
