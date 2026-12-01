/* SPDX-License-Identifier: GPL-2.0-only */
/* RawMIDI transport following Linux sound/usb/midi.c, QUIRK_MIDI_US122L. */
#include <linux/slab.h>
#include "us122mkii.h"

static bool available(struct us122 *chip)
{
	return !READ_ONCE(chip->offline) && !READ_ONCE(chip->suspended);
}

static void receive_complete(struct urb *urb)
{
	struct us122 *chip = urb->context;
	u8 *bytes = urb->transfer_buffer;
	int n = 8;
	int err;

	if (!available(chip) || urb->status == -ESHUTDOWN ||
	    urb->status == -ENOENT || urb->status == -ECONNRESET)
		return;
	if (!urb->status && urb->actual_length == 9 && READ_ONCE(chip->midi.receive)) {
		while (n && bytes[n - 1] == 0xfd)
			--n;
		if (n)
			snd_rawmidi_receive(chip->midi.input, bytes, n);
	}
	if (urb->status == -EPIPE) {
		dev_err_ratelimited(&chip->intf->dev, "MIDI input stalled; reopen the port\n");
		return;
	}
	err = usb_submit_urb(urb, GFP_ATOMIC);
	if (err && available(chip))
		dev_err_ratelimited(&chip->intf->dev, "MIDI input submit: %d\n", err);
}

static void send_work(struct work_struct *work)
{
	struct us122_midi *m = container_of(work, struct us122_midi, output_work);
	struct us122 *chip = container_of(m, struct us122, midi);
	struct usb_device *dev = chip->clock.dev;
	int limit = dev->speed == USB_SPEED_HIGH ? 1 : 2;
	int count, actual, err;

	while (available(chip) && READ_ONCE(m->transmit)) {
		memset(m->out_buffer, 0xfd, m->out_size);
		count = snd_rawmidi_transmit_peek(m->output, m->out_buffer,
						  min_t(unsigned int, limit, m->out_size));
		if (count <= 0)
			return;
		if (usb_pipeint(m->out_pipe))
			err = usb_interrupt_msg(dev, m->out_pipe, m->out_buffer, m->out_size,
						&actual, 500);
		else
			err = usb_bulk_msg(dev, m->out_pipe, m->out_buffer, m->out_size,
					   &actual, 500);
		if (err || actual != m->out_size) {
			dev_err_ratelimited(&chip->intf->dev, "MIDI output transfer: %d\n",
					    err ? err : -EIO);
			return;
		}
		snd_rawmidi_transmit_ack(m->output, count);
		cond_resched();
	}
}

static int midi_open(struct snd_rawmidi_substream *sub)
{
	struct us122 *chip = sub->rmidi->private_data;
	int err = 0;

	mutex_lock(&chip->config);
	if (!available(chip)) {
		err = -ENODEV;
	} else if (sub->stream == SNDRV_RAWMIDI_STREAM_INPUT) {
		chip->midi.input = sub;
		err = usb_submit_urb(chip->midi.in_urb, GFP_KERNEL);
		if (err)
			chip->midi.input = NULL;
	} else {
		chip->midi.output = sub;
	}
	mutex_unlock(&chip->config);
	return err;
}

static int midi_close(struct snd_rawmidi_substream *sub)
{
	struct us122 *chip = sub->rmidi->private_data;

	mutex_lock(&chip->config);
	if (sub->stream == SNDRV_RAWMIDI_STREAM_INPUT) {
		WRITE_ONCE(chip->midi.receive, false);
		usb_kill_urb(chip->midi.in_urb);
		chip->midi.input = NULL;
	} else {
		WRITE_ONCE(chip->midi.transmit, false);
		cancel_work_sync(&chip->midi.output_work);
		chip->midi.output = NULL;
	}
	mutex_unlock(&chip->config);
	return 0;
}

static void midi_trigger(struct snd_rawmidi_substream *sub, int up)
{
	struct us122 *chip = sub->rmidi->private_data;

	if (sub->stream == SNDRV_RAWMIDI_STREAM_INPUT) {
		WRITE_ONCE(chip->midi.receive, up != 0);
	} else {
		WRITE_ONCE(chip->midi.transmit, up != 0);
		if (up && available(chip))
			schedule_work(&chip->midi.output_work);
	}
}

static const struct snd_rawmidi_ops midi_ops = {
	.open = midi_open,
	.close = midi_close,
	.trigger = midi_trigger,
};

int us122_midi_new(struct us122 *chip)
{
	struct usb_device *dev = chip->clock.dev;
	struct usb_host_endpoint *in = dev->ep_in[3];
	struct usb_host_endpoint *out = dev->ep_out[4];
	struct snd_rawmidi *rmidi;
	struct urb *urb;
	u8 *buffer;
	int size, err;

	INIT_WORK(&chip->midi.output_work, send_work);
	/* The stock MKII quirk registers MIDI on interface 1, alternate 1.
	 * Check ownership here before submitting traffic to these addresses. */
	if (!us122_owns_endpoint(chip->intf, in) || !us122_owns_endpoint(chip->intf, out))
		return -ENXIO;
	if (!in || !out ||
	    !(usb_endpoint_is_bulk_in(&in->desc) || usb_endpoint_is_int_in(&in->desc)) ||
	    !(usb_endpoint_is_bulk_out(&out->desc) || usb_endpoint_is_int_out(&out->desc)))
		return -ENXIO;
	size = usb_endpoint_maxp(&in->desc);
	chip->midi.out_size = usb_endpoint_maxp(&out->desc);
	if (size < 9 || !chip->midi.out_size)
		return -EINVAL;
	urb = usb_alloc_urb(0, GFP_KERNEL);
	if (!urb)
		return -ENOMEM;
	chip->midi.in_urb = urb;
	buffer = kmalloc(size, GFP_KERNEL);
	if (!buffer)
		return -ENOMEM;
	if (usb_endpoint_is_int_in(&in->desc))
		usb_fill_int_urb(urb, dev, usb_rcvintpipe(dev, 3), buffer, size,
				 receive_complete, chip, in->desc.bInterval);
	else
		usb_fill_bulk_urb(urb, dev, usb_rcvbulkpipe(dev, 3), buffer, size,
				  receive_complete, chip);
	urb->transfer_flags |= URB_FREE_BUFFER;
	chip->midi.out_buffer = kmalloc(chip->midi.out_size, GFP_KERNEL);
	if (!chip->midi.out_buffer)
		return -ENOMEM;
	chip->midi.out_pipe = usb_endpoint_is_int_out(&out->desc) ?
		usb_sndintpipe(dev, 4) : usb_sndbulkpipe(dev, 4);
	err = snd_rawmidi_new(chip->card, "US122MKII MIDI", 0, 1, 1, &rmidi);
	if (err)
		return err;
	rmidi->info_flags = SNDRV_RAWMIDI_INFO_OUTPUT | SNDRV_RAWMIDI_INFO_INPUT |
			    SNDRV_RAWMIDI_INFO_DUPLEX;
	rmidi->private_data = chip;
	strscpy(rmidi->name, "TASCAM US-122MKII MIDI", sizeof(rmidi->name));
	snd_rawmidi_set_ops(rmidi, SNDRV_RAWMIDI_STREAM_INPUT, &midi_ops);
	snd_rawmidi_set_ops(rmidi, SNDRV_RAWMIDI_STREAM_OUTPUT, &midi_ops);
	return 0;
}

void us122_midi_quiesce(struct us122 *chip)
{
	usb_kill_urb(chip->midi.in_urb);
	cancel_work_sync(&chip->midi.output_work);
}

int us122_midi_resume(struct us122 *chip)
{
	int err = 0;

	if (chip->midi.input)
		err = usb_submit_urb(chip->midi.in_urb, GFP_KERNEL);
	if (!err && chip->midi.output && READ_ONCE(chip->midi.transmit))
		schedule_work(&chip->midi.output_work);
	return err;
}

void us122_midi_free(struct us122 *chip)
{
	usb_free_urb(chip->midi.in_urb);
	kfree(chip->midi.out_buffer);
}
