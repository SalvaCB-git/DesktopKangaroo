<p align="center"><img src="docs/logo.png" width="160" alt="DesktopKangaroo"></p>

# DesktopKangaroo

*[Read in English](README.md)*

Un escritorio de Windows 11 vacío, con todo lo que tenía en un cajón: lleva el ratón al borde superior de la pantalla y bajan
tus carpetas, archivos y accesos directos, igual que aparece abajo la barra de tareas cuando se oculta sola.

<p align="center"><img src="docs/demo.gif" width="800" alt="El ratón va al borde superior y se abre un cajón de cristal, con los iconos, lo que tiene una carpeta, una imagen en grande, las últimas descargas y la canción que suena"></p>

**Tus archivos no se mueven, ni se renombran, ni se borran nunca.** Windows oculta los iconos con su propia opción, y el cajón
es la vista del escritorio del propio Explorador: abrir, arrastrar, el menú del botón derecho, renombrar, copiar y eliminar
funcionan como siempre. Al cerrar la aplicación, el escritorio queda como estaba, con cada icono en su sitio.

Es un programa nativo pequeño (C++ y Win32, sin dependencias) que duerme hasta que hace falta:

| Cajón | Memoria privada | CPU |
|---|---|---|
| Cerrado | 3 MB | 0 % |
| Abierto | 7 MB | solo mientras algo cambia |

<sub>Conjunto de trabajo privado de sus dos procesos (memoria comprometida con el cajón cerrado: 11 MB con un monitor, 25 con dos de distinta escala), en Windows 11 25H2 con un i5-12600KF. Se abre en menos de 10 ms.</sub>

## Requisitos

- Windows 11 24H2 o posterior, de 64 bits (x64).
- **Solo se ha probado en 25H2 (compilación 26200).** Debería funcionar en 24H2, pero nadie lo ha comprobado.

## Descarga

Está en [Releases](https://github.com/SalvaCB-git/DesktopKangaroo/releases):

- **`DesktopKangaroo-x.y.z-setup.exe`**: instalador. No pide permisos de administrador, arranca con Windows y se quita desde
  *Configuración > Aplicaciones > Aplicaciones instaladas*.
- **`DesktopKangaroo-x.y.z-portable.zip`**: descomprímelo donde quieras y abre `DesktopKangaroo.exe`. Solo arranca con
  Windows si marcas la casilla en sus ajustes.

Los archivos no llevan firma digital, así que SmartScreen mostrará *«Windows protegió su PC»* la primera vez. Si confías en
este proyecto, pulsa *Más información > Ejecutar de todas formas*. Si no, puedes [compilarlo tú](#compilar).

## Cómo se usa

- **Se abre** con el ratón en el borde superior de cualquier monitor, donde se vea el propio escritorio. Sobre una ventana el
  borde no hace nada, así que nunca estorba a las pestañas ni a las barras de título. **Win + Mayús + D** lo abre en cualquier
  sitio, también encima de una ventana. Y el borde también, mientras arrastras un archivo.
- **También sobre las ventanas**, si eliges *Siempre* en los ajustes: entonces el borde lo abre también encima de una ventana
  maximizada o de un vídeo a pantalla completa. Ahí espera a que el ratón lleve un cuarto de segundo quieto en el borde, y los
  clics llegan a la ventana, así que puedes seguir usando sus pestañas y botones. No se abre mientras un juego se queda el ratón.
- **Se cierra** al sacar el ratón, con Esc y después de abrir algo. Nunca durante un menú, un cambio de nombre o un arrastre.
- **Orden**: arrastra los iconos para ordenarlos, sin huecos, como los de la barra de tareas. Lo nuevo va al final.
- **Mirar dentro de una carpeta**: deja el ratón un momento encima y baja una lista con lo que tiene. Un clic abre lo que
  quieras, o entra en otra carpeta.
- **Vista rápida**: elige una imagen y pulsa Espacio para verla en grande. Espacio o Esc la cierran.
- **Fijar** (lado derecho): el cajón se queda en el escritorio, detrás de las ventanas. Si lo habías sacado encima de una
  ventana, se queda por encima de todo hasta que vuelvas a pulsar el atajo.
- **Descargas** (lado izquierdo): lo último que ha llegado a esa carpeta. Un clic lo abre, se puede arrastrar a cualquier
  sitio, y hay un botón para ver cinco más. Escribe sin más para buscar un nombre. Suelta un archivo en el botón para moverlo
  allí. Un punto azul avisa de que ha llegado algo nuevo.
- **Capturas de pantalla** (lado izquierdo): las últimas, en miniatura.
- **Lo que suena**: una franja debajo del cajón con la canción o el vídeo de cualquier programa que se lo cuente a Windows,
  como Spotify o un navegador: anterior, pausa, siguiente, posición y el volumen solo de ese programa, y aleatorio y
  repetir si los permite. Un clic en el título te lleva a él. Con el botón derecho en la franja, ese programa deja de salir.

## Ajustes

Pulsa la rueda dentada del cajón o el icono del área de notificación. Todo se aplica al momento.

| Ajuste | Qué hace |
|---|---|
| Arrancar con Windows | Se abre al iniciar sesión |
| Con el ratón, en el borde superior del escritorio | Quítalo para usar solo el atajo |
| También sobre las ventanas, al arrastrar un archivo | El borde abre el cajón encima de cualquier ventana, solo durante ese arrastre |
| Siempre, también con ventanas o a pantalla completa | Viene quitado. El borde abre el cajón haya lo que haya delante, salvo en los juegos que esconden el ratón o se lo quedan |
| Atajo | Haz clic y pulsa otra combinación con Win, Ctrl o Alt |
| Iconos, Cristal, Color | El tamaño de los iconos y el aspecto del cajón |
| Mostrar los nombres | Sin ellos el cajón es mucho más pequeño, y el nombre sale al dejar el ratón encima de un icono |
| Mostrar las flechas de los accesos directos | Viene desactivado. Solo afecta al cajón |
| Mostrar lo que hay en una carpeta al parar el ratón en ella | La lista de debajo de la carpeta |
| Mostrar debajo lo que está sonando | La franja de debajo del cajón |
| En Spotify, mover su propia barra de volumen | Spotify tiene un volumen que Windows no conoce. Esto mueve ese, de 10 en 10 y con cerca de un segundo de retraso. Si lo quitas, o si no se encuentra la barra, se usa el mezclador de volumen de Windows |
| Programas que no se muestran | Los que has quitado de la franja. Elige uno para volver a verlo |

La aplicación sale en español o en inglés, según el idioma de Windows.

## Si algo falla

La aplicación son dos programas que se vigilan: si se cae el cajón, se abre otro; si se cae el otro, el cajón muestra los iconos en
el escritorio y se cierra. Si se cayeran los dos a la vez, los iconos volverían la próxima vez que inicies sesión, o en cuanto los
recuperes tú: botón derecho en el escritorio, *Ver > Mostrar iconos del escritorio*.

## Actualizar y desinstalar

Instala la versión nueva encima de la anterior; se conservan tus ajustes y tu orden. Con la versión portátil, elige *Salir y
mostrar los iconos del escritorio* en el menú del icono y descomprime los archivos nuevos sobre los viejos.

Para quitarla, usa *Configuración > Aplicaciones > Aplicaciones instaladas*. Con la versión portátil, desmarca *Arrancar con
Windows*, sal y borra la carpeta.

## Límites conocidos

- El borde solo lo abre en los monitores que no tienen otro encima: con un monitor sobre otro, usa el atajo en el de abajo.
  Los programas que mueven el puntero por su cuenta no lo abren.
- Con *Siempre*, una ventana que ocupa toda la pantalla y se pone por encima de todo cuando ya estaba delante puede tapar el borde
  hasta que cambies de ventana.
- Caben dos filas de iconos; el resto se desplaza.
- Si cambias el nombre de un archivo desde otro programa mientras cambian muchos más, su icono puede pasar al último sitio.
- Si tu escritorio está en una carpeta de red que no está disponible cuando arranca la aplicación, se puede perder el orden.
- No la ejecutes como administrador: lo que abras desde el cajón también se ejecutaría como administrador.
- La búsqueda solo mira los nombres de la propia carpeta de descargas, no los de las carpetas que tenga dentro.
- Las imágenes se ven en miniatura, o con Espacio, solo si Windows sabe hacer su miniatura.
- La franja solo enseña lo que los programas le cuentan a Windows. Todas las pestañas de un navegador comparten un volumen, y
  el volumen aparece cuando el programa ya ha sonado.
- Si la ventana de Spotify no se ha visto desde que arrancó, puede que su barra no se encuentre hasta que la abras una vez.
- El menú del botón derecho carga extensiones de otros programas, como hace el Explorador. Una defectuosa puede cerrar el
  cajón, que vuelve a abrirse solo.

## Privacidad

No se conecta nunca a Internet. El orden de tus iconos, por su nombre, y los ajustes están en `HKCU\Software\DesktopKangaroo`,
y al desinstalar se borran. La versión portátil deja esa clave: bórrala si no vas a volver.

## Compilar

Con MinGW-w64 de [MSYS2](https://www.msys2.org/) (`pacman -S mingw-w64-x86_64-gcc`):

```bat
build.bat
```

`build.bat package` hace también el ZIP y, con [Inno Setup 6](https://jrsoftware.org/isinfo.php), el instalador. Al subir una
etiqueta `v1.2.3`, GitHub Actions compila los dos y publica la versión; la etiqueta debe coincidir con `src/version.h`.

| Archivo | Contenido |
|---|---|
| `src/main.cpp` | El residente: el borde, el atajo, el icono y mantener vivo el cajón |
| `src/drawer.cpp` | El cajón: aloja la vista del escritorio del Explorador, guarda el orden y oculta los iconos |
| `src/downloads.cpp` | La lista de las descargas, de las capturas y de lo que tiene una carpeta |
| `src/pictures.cpp` | Las miniaturas y la vista rápida |
| `src/player.cpp`, `src/playing.cpp` | La franja de lo que suena, y lo que Windows cuenta de ello |
| `src/settings.cpp` | La ventana de ajustes, un programa aparte para que no ocupe memoria al cerrarla |
| `src/common.h` | Los nombres, mensajes y ajustes que comparten |
| `installer/setup.iss` | Instalador |

`DesktopKangaroo.exe --exit` lo cierra todo y vuelve a mostrar los iconos.

## Licencia

[MIT](LICENSE)
