# TASCAM US-122MKII en Linux

Paquete experimental de audio estéreo dúplex y MIDI IN/OUT para la TASCAM **US-122MKII** (`0644:8021`). Utiliza el módulo ALSA `snd-usb-us122l` incluido en Linux y el complemento PCM `usb_stream`. El instalador configura la selección del controlador para esta interfaz y entrega pruebas de ida y vuelta. La validación con hardware físico sigue pendiente. [Protocolo y fuentes](docs/protocolo.md)

## Instalación en Debian o Ubuntu

Descarga el [paquete instalable](dist/tascam-us122mkii_0.1.0_all.deb) y abre una terminal en la carpeta de descarga. Comprueba primero que el kernel de tu distribución incluye el módulo:

```sh
modinfo snd-usb-us122l
sudo apt install ./tascam-us122mkii_0.1.0_all.deb
```

Si `modinfo` falla, consulta si el kernel tiene `CONFIG_SND_USB_US122L=y` (integrado) o `=m` (módulo). En Ubuntu, algunos kernels distribuyen módulos de sonido en `linux-modules-extra-$(uname -r)`. Necesitas un kernel con esta opción habilitada y los módulos de esa misma versión.

Conecta la US-122MKII después de instalar. Con udev y systemd la selección es automática. Si la tarjeta ya estaba conectada, cierra las aplicaciones que la usan y ejecuta:

```sh
sudo us122mkii activate
us122mkii status
```

Si tienes varias US-122MKII, usa el puerto que muestra `status`, por ejemplo `us122mkii pcm --device 1-2.3`. La herramienta solo cambia las interfaces del dispositivo elegido y trata de restaurar el controlador anterior si la activación falla.

## Audio y MIDI

Para JACK, selecciona ALSA, usa como dispositivo el valor que imprime `us122mkii pcm` y empieza a 48 kHz, con dos periodos de 256 tramas. Por ejemplo, con JACK instalado:

```sh
jackd -d alsa -d "$(us122mkii pcm)" -r 48000 -p 256 -n 2
```

La ruta de audio usa el dispositivo hwdep de ALSA. `aplay -l` enumera los PCM del kernel; utiliza el nombre devuelto por `us122mkii pcm` para abrir este PCM de usuario. El puerto MIDI aparece en `amidi -l` y `us122mkii midi` imprime su dirección. Los mandos físicos de ganancia, monitorización directa, alimentación phantom y volumen se ajustan en la interfaz.

## Pruebas con cables

Detén JACK y las aplicaciones que estén usando la tarjeta. Para la prueba de audio, baja el volumen, desactiva la alimentación phantom y conecta ambas salidas de línea a las **entradas de línea** correspondientes. Ajusta MON MIX hacia COMPUTER para evitar realimentar la entrada a la salida. Sube gradualmente el nivel de línea. La prueba reproduce dos tonos a −30 dBFS y busca cada frecuencia en su canal de captura. Un resultado positivo requiere señal de retorno en ambos canales.

```sh
us122mkii-test audio --rate 48000
```

Para MIDI, conecta MIDI OUT a MIDI IN con un cable DIN de cinco pines y ejecuta `us122mkii-test midi`. La prueba envía una nota con su mensaje de apagado y comprueba los bytes recibidos. Para las otras frecuencias usa `--rate 44100`, `88200` o `96000`; las dos últimas requieren USB high-speed. Si hay un fallo, conserva `uname -r`, `us122mkii status`, `lsusb -v -d 0644:8021` y los mensajes del kernel al conectar la interfaz.

## Desinstalación y construcción

```sh
sudo apt purge tascam-us122mkii
```

Desconecta y vuelve a conectar la tarjeta para recuperar la selección habitual del kernel. Para construir el mismo instalador desde las fuentes, ejecuta `python3 packaging/build.py` en la raíz del repositorio. La carpeta Windows del fabricante queda fuera del paquete.
