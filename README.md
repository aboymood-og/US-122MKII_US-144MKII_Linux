# TASCAM US-122MKII en Linux

Controlador experimental para la TASCAM **US-122MKII** (`0644:8021`). El módulo nativo `snd-usb-tascam122` registra reproducción y captura ALSA estéreo de 24 bits y un puerto MIDI en cada dirección. El programa de instalación permite seleccionar también el transporte `snd-usb-us122l` del kernel. Falta validar el comportamiento con una unidad física. [Protocolo y fuentes](docs/protocolo.md)

## Instalación en Debian o Ubuntu

Descarga [las herramientas de la versión 0.2.0](dist/tascam-us122mkii_0.2.0_all.deb) y [el controlador DKMS 0.2.0](dist/tascam-us122mkii-dkms_0.2.0_all.deb). Desde la carpeta de descarga:

```sh
sudo apt install "linux-headers-$(uname -r)" ./tascam-us122mkii_0.2.0_all.deb ./tascam-us122mkii-dkms_0.2.0_all.deb
dkms status -m tascam-us122mkii
modinfo snd-usb-tascam122
```

DKMS compila el módulo para el kernel instalado. Si usas Secure Boot y Linux indica que rechazó la clave al cargarlo, completa la inscripción de la clave de DKMS mediante el procedimiento de tu distribución.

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

Con el módulo nativo, `aplay -l` y `arecord -l` deben mostrar la tarjeta y el escritorio puede abrir el PCM mediante PipeWire. Para contrastar un problema con el controlador incluido en Linux, ejecuta `sudo us122mkii activate --backend stock`; requiere `snd-usb-us122l` y expone el PCM de usuario `us122mkii:CARD=N`. Para regresar al módulo de este proyecto usa `sudo us122mkii activate --backend native`. El puerto MIDI aparece en `amidi -l` y `us122mkii midi` imprime su dirección. Los mandos físicos de ganancia, monitorización directa, alimentación phantom y volumen se ajustan en la interfaz.

## Pruebas con cables

Detén JACK y las aplicaciones que estén usando la tarjeta. Para la prueba de audio, baja el volumen, desactiva la alimentación phantom y conecta ambas salidas de línea a las **entradas de línea** correspondientes. Ajusta MON MIX hacia COMPUTER para evitar realimentar la entrada a la salida. Sube gradualmente el nivel de línea. La prueba reproduce dos tonos a −30 dBFS y busca cada frecuencia en su canal de captura. Un resultado positivo requiere señal de retorno en ambos canales.

```sh
us122mkii-test audio --rate 48000
```

Para MIDI, conecta MIDI OUT a MIDI IN con un cable DIN de cinco pines y ejecuta `us122mkii-test midi`. La prueba envía una nota con su mensaje de apagado y comprueba los bytes recibidos. Para las otras frecuencias usa `--rate 44100`, `88200` o `96000`; las dos últimas requieren USB high-speed. Si hay un fallo, conserva `uname -r`, `us122mkii status`, `lsusb -v -d 0644:8021` y los mensajes del kernel al conectar la interfaz.

## Desinstalación y construcción

```sh
sudo apt purge tascam-us122mkii-dkms tascam-us122mkii
```

Desconecta y vuelve a conectar la tarjeta para recuperar la selección habitual del kernel. Para construir ambos paquetes en `dist/` desde las fuentes, ejecuta `python3 packaging/build.py` en la raíz del repositorio. La carpeta Windows del fabricante queda fuera del paquete.
