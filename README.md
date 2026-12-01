# TASCAM US-122MKII en Linux

El objetivo es reproducir y grabar audio y utilizar MIDI IN/OUT en la US-122MKII. La implementación comunitaria de audio para esta interfaz es el punto de partida. La US-144MKII sirve de referencia para comparar el protocolo USB. La validación con una US-122MKII física está pendiente.

| Modelo | ID USB | Punto de partida |
| --- | --- | --- |
| US-144MKII | `0644:8020` | Linux 6.18 incluye un controlador ALSA dedicado. La distribución debe habilitar `CONFIG_SND_USB_US144MKII`. |
| US-122MKII | `0644:8021` | La rama comunitaria `us122mkii` documenta reproducción y grabación. MIDI figura como pendiente. |

Fuentes del proyecto original de Šerif Rami y del kernel. [Controlador en Linux 6.18](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us144mkii.c) · [Rama US-122MKII](https://github.com/serifpersia/us144mkii/tree/us122mkii)

El INF x64 de TASCAM, versión 2.5.4.0, confirma la correspondencia entre modelos e identificadores. El paquete de Windows se usa como referencia local.

## Audio de la US-122MKII

Linux 6.18 ya declara reproducción para `0644:8021` en `snd-usb-audio`. Su tabla configura la interfaz 1, ajuste alternativo 1, con salida isócrona `0x02`, dos canales de 24 bits empaquetados (`S24_3LE`) y cuatro frecuencias de muestreo (44,1, 48, 88,2 y 96 kHz). La misma entrada omite la interfaz 0 y solo registra reproducción. Este es el punto de partida para probar la salida con el kernel de la distribución. [Tabla de dispositivos ALSA en Linux 6.18](https://github.com/torvalds/linux/blob/v6.18/sound/usb/quirks-table.h)

Para grabación, el módulo comunitario selecciona la interfaz 1 y registra un flujo PCM en cada dirección. Define `0x81` como endpoint de captura. Hay una diferencia importante con la US-144MKII: su controlador de Linux 6.18 usa `0x81` para la realimentación de reproducción y `0x86` para captura. Conviene verificar la función de cada endpoint con el modelo exacto antes de reutilizar código. [Fuente de la US-122MKII, revisión e7ba436](https://github.com/serifpersia/us144mkii/blob/e7ba4364166fa7a0afb80afe1cf98a95881fa815/us122mkii.c) · [Definiciones de la US-144MKII en Linux 6.18](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us144mkii.h)

## Investigación de MIDI en la US-122MKII

El archivo `x64/tscusb2m.inf` de Windows asocia el identificador `USB\VID_0644&PID_8021&MI_00` con la sección `MIDIDEVICE122L_MK2` y el nombre «TASCAM US-122 MKII MIDI». Esto identifica la interfaz USB 0 como punto de partida para investigar MIDI. Para implementar el transporte aún hay que determinar los endpoints, el formato de los mensajes y la secuencia de inicialización de este modelo.

REA identifica en `x64/tscusb2m.sys` las importaciones `PcNewPort` y `PcRegisterSubdevice` de `portcls.sys`. Corresponden al registro del puerto en Windows. Para identificar el protocolo USB, la siguiente evidencia sería un volcado de descriptores de `0644:8021` y una captura USB de una nota MIDI conocida en cada dirección. Los descriptores permitirían identificar direcciones y tipos de transferencia. La captura permitiría contrastar qué bytes transportan la nota y cómo se delimitan los mensajes.

## Primera comprobación de la US-122MKII en Linux

Conecta una interfaz y ejecuta los siguientes comandos como usuario normal. Necesitas las herramientas de USB y ALSA de tu distribución (en Debian y Ubuntu, `usbutils` y `alsa-utils`).

```sh
uname -r
lsusb -d 0644:8021
lsusb -v -d 0644:8021
lsusb -t
cat /proc/asound/cards
aplay -l
arecord -l
amidi -l
```

Anota la distribución, el kernel, qué controlador aparece en `lsusb -t` y qué puertos enumera ALSA. Conserva los descriptores de la interfaz 0 para contrastar los endpoints con el driver de Windows. La prueba de audio requiere reproducir y grabar simultáneamente. Para validar MIDI IN/OUT, conecta la salida MIDI a la entrada con un cable y comprueba que los mensajes enviados regresan por el puerto de entrada.
