# TASCAM US-122MKII y US-144MKII en Linux

Proyecto independiente para documentar y probar audio y MIDI en ambas interfaces. La validación con hardware está pendiente.

| Modelo | ID USB | Punto de partida |
| --- | --- | --- |
| US-144MKII | `0644:8020` | Linux 6.18 incluye un controlador ALSA dedicado. La distribución debe habilitar `CONFIG_SND_USB_US144MKII`. |
| US-122MKII | `0644:8021` | La rama comunitaria `us122mkii` documenta reproducción y grabación. MIDI figura como pendiente. |

Fuentes del proyecto original de Šerif Rami y del kernel. [Controlador en Linux 6.18](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us144mkii.c) · [Rama US-122MKII](https://github.com/serifpersia/us144mkii/tree/us122mkii)

El INF x64 de TASCAM, versión 2.5.4.0, confirma la correspondencia entre modelos e identificadores. El paquete de Windows se usa como referencia local.

## Primera comprobación en Linux

Conecta una interfaz y ejecuta los siguientes comandos como usuario normal. Necesitas las herramientas de USB y ALSA de tu distribución (en Debian y Ubuntu, `usbutils` y `alsa-utils`).

```sh
uname -r
lsusb -d 0644:
lsusb -t
cat /proc/asound/cards
aplay -l
arecord -l
amidi -l
```

Anota el modelo, la distribución, el kernel y qué puertos aparecen para reproducción, captura y MIDI. Para la US-144MKII, si aparece por USB pero falta en ALSA, comprueba si la distribución proporciona el módulo con `modinfo snd-usb-us144mkii`. Un controlador integrado directamente en el kernel también puede estar activo. La enumeración por sí sola deja pendiente comprobar reproducción, grabación y MIDI con señales reales.
