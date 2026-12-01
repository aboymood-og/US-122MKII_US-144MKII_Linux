/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TASCAM_US122MKII_H
#define TASCAM_US122MKII_H
#include <linux/usb.h>
#include <linux/workqueue.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/rawmidi.h>
#include "usb_stream.h"

#define US122_FRAME_BYTES 6

struct us122_midi {
	struct urb *in_urb;
	unsigned int out_pipe;
	unsigned int out_size;
	u8 *out_buffer;
	struct snd_rawmidi_substream *input;
	struct snd_rawmidi_substream *output;
	struct work_struct output_work;
	bool receive;
	bool transmit;
};

struct us122 {
	struct snd_card *card;
	struct snd_pcm *pcm;
	struct usb_interface *intf;
	struct usb_stream_kernel clock;
	struct us122_midi midi;
	struct mutex config;
	struct work_struct xrun_work;
	unsigned int rate;
	unsigned int configured[2];
	snd_pcm_uframes_t position[2];
	snd_pcm_uframes_t period_progress[2];
	bool active[2];
	bool fault;
	bool offline;
	bool suspended;
};

static inline bool us122_owns_endpoint(struct usb_interface *intf, struct usb_host_endpoint *ep)
{
	struct usb_host_interface *alt = intf->cur_altsetting;
	int i;

	for (i = 0; i < alt->desc.bNumEndpoints; i++)
		if (&alt->endpoint[i] == ep)
			return true;
	return false;
}

int us122_midi_new(struct us122 *chip);
void us122_midi_quiesce(struct us122 *chip);
int us122_midi_resume(struct us122 *chip);
void us122_midi_free(struct us122 *chip);
#endif
