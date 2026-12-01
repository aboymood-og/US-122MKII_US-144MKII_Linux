# TASCAM US-122MKII en Linux

El objetivo es reproducir y grabar audio y utilizar MIDI IN/OUT en la US-122MKII. La implementación comunitaria de audio para esta interfaz es el punto de partida. La US-144MKII sirve de referencia para comparar el protocolo USB. La validación con una US-122MKII física está pendiente.

| Modelo | ID USB | Punto de partida |
| --- | --- | --- |
| US-144MKII | `0644:8020` | Linux 6.18 incluye un controlador ALSA dedicado. La distribución debe habilitar `CONFIG_SND_USB_US144MKII`. |
| US-122MKII | `0644:8021` | La rama comunitaria `us122mkii` documenta reproducción y grabación. MIDI figura como pendiente. |

Fuentes del proyecto original de Šerif Rami y del kernel. [Controlador en Linux 6.18](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us144mkii.c) · [Rama US-122MKII](https://github.com/serifpersia/us144mkii/tree/us122mkii)

El INF x64 de TASCAM, versión 2.5.4.0, confirma la correspondencia entre modelos e identificadores. El paquete de Windows se usa como referencia local.

## Investigación de MIDI en la US-122MKII

El archivo `x64/tscusb2m.inf` de Windows asocia el identificador `USB\VID_0644&PID_8021&MI_00` con la sección `MIDIDEVICE122L_MK2` y el nombre «TASCAM US-122 MKII MIDI». Esto identifica la interfaz USB 0 como punto de partida para investigar MIDI. Para implementar el transporte aún hay que determinar los endpoints, el formato de los mensajes y la secuencia de inicialización de este modelo.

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
