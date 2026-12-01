# Transporte de la US-122MKII

El INF x64 de TASCAM 2.5.4.0 asigna `0644:8021` a la US-122MKII y `0644:8020` a la US-144MKII. Con REA, el SHA-256 del controlador de bus x64 `tascusb2.sys` es `fa6755a1668faee7f03672d2f711c5547e86269b09d69f9279bca91f6406cdc0`. Importa funciones USBD para analizar los descriptores y seleccionar la configuración. El INF MIDI declara `MI_00` para el dispositivo expuesto por Windows y el binario `tscusb2m.sys` registra puertos a través de PortCls. Estos datos por sí solos no describen los paquetes en el cable.

Linux 6.18 incluye el ID **US122MKII** en la tabla de `snd-usb-us122l`. Su ruta de inicialización selecciona la interfaz 1, ajuste alternativo 1, envía dos peticiones de fabricante (petición 0x49 con valores 0x11 y 0x10) y programa la frecuencia con tres bytes little-endian a 0x81. El motor sincroniza la salida con el tamaño de los paquetes recibidos. En USB high-speed admite 44,1, 48, 88,2 y 96 kHz. A full-speed admite 44,1 y 48 kHz. [Fuente del transporte](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us122l.c) · [Identificadores](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us122l.h) · [Motor USB](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/usb_stream.c)

| Función | Endpoint del controlador Linux | Formato implementado |
| --- | --- | --- |
| Entrada de audio | 0x81 | Estéreo, 6 bytes por trama |
| Salida de audio | 0x02 | Estéreo, 6 bytes por trama |
| MIDI IN | 0x83 | Paquetes de 9 bytes. El decodificador toma los primeros 8 y elimina el relleno 0xFD del final |
| MIDI OUT | 0x04 | Hasta 1 byte MIDI por transferencia a high-speed o 2 a full-speed y relleno 0xFD |

La ruta MIDI del kernel usa `QUIRK_MIDI_US122L` en la interfaz 1. El complemento ALSA `usb_stream` abre el dispositivo hwdep y proporciona PCM estéreo `S24_3LE`, acceso mmap y dos periodos. Los formatos anteriores proceden de código fuente. Aún falta capturar tráfico y verificar la señal en una US-122MKII física. [Protocolo MIDI](https://github.com/torvalds/linux/blob/v6.18/sound/usb/midi.c) · [Complemento ALSA](https://github.com/alsa-project/alsa-plugins/blob/v1.2.12/usb_stream/pcm_usb_stream.c)

También existe una entrada de reproducción estéreo para este ID en `snd-usb-audio`. El controlador comunitario independiente registra captura y reproducción; su autor comunica pruebas dúplex con JACK. Para comparar modelos, en la US-144MKII el endpoint 0x81 sirve para realimentación y 0x86 para captura. [Tabla ALSA](https://github.com/torvalds/linux/blob/v6.18/sound/usb/quirks-table.h) · [Pruebas del autor](https://github.com/serifpersia/us144mkii/issues/10#issuecomment-3729456272) · [Código comunitario para la 122](https://github.com/serifpersia/us144mkii/blob/e7ba4364166fa7a0afb80afe1cf98a95881fa815/us122mkii.c) · [Definiciones para la 144](https://github.com/torvalds/linux/blob/v6.18/sound/usb/usx2y/us144mkii.h)
