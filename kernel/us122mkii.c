/* SPDX-License-Identifier: GPL-2.0-only */
/* ALSA PCM and RawMIDI frontend for USB 0644:8021. */
#include <linux/module.h>
#include <sound/pcm_params.h>
#include "us122mkii.h"

#define CLOCK_PERIOD 128
#define FRAME US122_FRAME_BYTES

static void set_fault(struct usb_stream_kernel *clock)
{
	struct us122 *chip = container_of(clock, struct us122, clock);

	WRITE_ONCE(chip->fault, true);
	schedule_work(&chip->xrun_work);
}

static void stop_xrun(struct work_struct *work)
{
	struct us122 *chip = container_of(work, struct us122, xrun_work);
	int dir;

	for (dir = 0; dir < 2; dir++)
		snd_pcm_stop_xrun(chip->pcm->streams[dir].substream);
}

/* PCM position and active state are protected by the ALSA stream lock. */
static void copy_frames(struct us122 *chip, int dir, u8 *usb, unsigned int bytes)
{
	struct snd_pcm_runtime *rt = chip->pcm->streams[dir].substream->runtime;
	snd_pcm_uframes_t frames = bytes / FRAME;

	while (frames) {
		snd_pcm_uframes_t pos = chip->position[dir];
		snd_pcm_uframes_t chunk = min(frames, rt->buffer_size - pos);
		u8 *ring = rt->dma_area + pos * FRAME;

		if (dir == SNDRV_PCM_STREAM_CAPTURE)
			memcpy(ring, usb, chunk * FRAME);
		else
			memcpy(usb, ring, chunk * FRAME);
		pos += chunk;
		chip->position[dir] = pos == rt->buffer_size ? 0 : pos;
		chip->period_progress[dir] += chunk;
		usb += chunk * FRAME;
		frames -= chunk;
	}
}

static void transfer_direction(struct us122 *chip, int dir, struct urb *urb)
{
	struct snd_pcm_substream *sub = chip->pcm->streams[dir].substream;
	unsigned long flags;
	int p;

	snd_pcm_stream_lock_irqsave(sub, flags);
	if (chip->active[dir]) {
		if (dir == SNDRV_PCM_STREAM_CAPTURE) {
			for (p = 0; p < urb->number_of_packets; p++)
				copy_frames(chip, dir, urb->transfer_buffer + urb->iso_frame_desc[p].offset,
					    urb->iso_frame_desc[p].actual_length);
		} else {
			copy_frames(chip, dir, urb->transfer_buffer, urb->transfer_buffer_length);
		}
		if (chip->period_progress[dir] >= sub->runtime->period_size) {
			chip->period_progress[dir] %= sub->runtime->period_size;
			snd_pcm_period_elapsed_under_stream_lock(sub);
		}
	} else if (dir == SNDRV_PCM_STREAM_PLAYBACK) {
		memset(urb->transfer_buffer, 0, urb->transfer_buffer_length);
	}
	snd_pcm_stream_unlock_irqrestore(sub, flags);
}

static void transfer(struct usb_stream_kernel *clock, struct urb *in, struct urb *out)
{
	struct us122 *chip = container_of(clock, struct us122, clock);

	transfer_direction(chip, SNDRV_PCM_STREAM_CAPTURE, in);
	transfer_direction(chip, SNDRV_PCM_STREAM_PLAYBACK, out);
}

static void stop_clock(struct us122 *chip)
{
	usb_stream_stop(&chip->clock);
	usb_stream_free(&chip->clock);
	cancel_work_sync(&chip->xrun_work);
}

/* Caller serializes start/stop with config. Clock stays alive between PCM
 * opens so DIN MIDI and capture-only applications have an active bus clock. */
static int start_clock(struct us122 *chip, unsigned int rate)
{
	struct usb_device *dev = chip->clock.dev;
	unsigned int size, ticks = dev->speed == USB_SPEED_HIGH ? 8000 : 1000;
	u8 freq[] = { rate, rate >> 8, rate >> 16 };
	int err;

	if (chip->clock.inurb[0] && rate == chip->rate && !READ_ONCE(chip->fault))
		return 0;
	stop_clock(chip);
	size = min(usb_maxpacket(dev, usb_rcvisocpipe(dev, 1)),
		   usb_maxpacket(dev, usb_sndisocpipe(dev, 2)));
	if (DIV_ROUND_UP(rate, ticks) * FRAME > size)
		return -EINVAL;
	err = usb_control_msg_send(dev, 0, 1, USB_TYPE_CLASS | USB_RECIP_ENDPOINT,
				   0x0100, 0x81, freq, sizeof(freq), 1000, GFP_KERNEL);
	if (err)
		return err;
	err = usb_stream_new(&chip->clock, rate, size, CLOCK_PERIOD, FRAME);
	if (err)
		return err;
	WRITE_ONCE(chip->fault, false);
	err = usb_stream_start(&chip->clock);
	if (err) {
		stop_clock(chip);
		return err;
	}
	chip->rate = rate;
	return 0;
}

static const struct snd_pcm_hardware pcm_hw = {
	.info = SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_MMAP |
		SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_BLOCK_TRANSFER |
		SNDRV_PCM_INFO_JOINT_DUPLEX,
	.formats = SNDRV_PCM_FMTBIT_S24_3LE,
	.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 |
		 SNDRV_PCM_RATE_88200 | SNDRV_PCM_RATE_96000,
	.rate_min = 44100, .rate_max = 96000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 512 * 1024,
	.period_bytes_min = CLOCK_PERIOD * FRAME,
	.period_bytes_max = 128 * 1024,
	.periods_min = 2, .periods_max = 256,
};

static int pcm_open(struct snd_pcm_substream *sub)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);

	sub->runtime->hw = pcm_hw;
	if (chip->clock.dev->speed != USB_SPEED_HIGH) {
		sub->runtime->hw.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000;
		sub->runtime->hw.rate_max = 48000;
	}
	return snd_pcm_hw_constraint_integer(sub->runtime, SNDRV_PCM_HW_PARAM_PERIODS);
}

static int pcm_hw_params(struct snd_pcm_substream *sub, struct snd_pcm_hw_params *params)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);
	unsigned int rate = params_rate(params);
	int err = 0;

	mutex_lock(&chip->config);
	if (chip->offline || chip->suspended)
		err = -ENODEV;
	else if (chip->configured[1 - sub->stream] &&
		 chip->configured[1 - sub->stream] != rate)
		err = -EBUSY;
	else
		chip->configured[sub->stream] = rate;
	mutex_unlock(&chip->config);
	return err;
}

static int pcm_hw_free(struct snd_pcm_substream *sub)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);

	mutex_lock(&chip->config);
	chip->configured[sub->stream] = 0;
	mutex_unlock(&chip->config);
	return 0;
}

static int pcm_prepare(struct snd_pcm_substream *sub)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);
	int err;

	mutex_lock(&chip->config);
	err = chip->offline || chip->suspended ? -ENODEV : start_clock(chip, sub->runtime->rate);
	if (!err) {
		chip->position[sub->stream] = 0;
		chip->period_progress[sub->stream] = 0;
	}
	mutex_unlock(&chip->config);
	return err;
}

static int pcm_trigger(struct snd_pcm_substream *sub, int cmd)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		if (READ_ONCE(chip->fault) || READ_ONCE(chip->offline) || READ_ONCE(chip->suspended))
			return -EIO;
		chip->active[sub->stream] = true;
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		chip->active[sub->stream] = false;
		return 0;
	default:
		return -EINVAL;
	}
}

static snd_pcm_uframes_t pcm_pointer(struct snd_pcm_substream *sub)
{
	struct us122 *chip = snd_pcm_substream_chip(sub);

	return READ_ONCE(chip->fault) ? SNDRV_PCM_POS_XRUN : chip->position[sub->stream];
}

static const struct snd_pcm_ops pcm_ops = {
	.open = pcm_open,
	.close = pcm_hw_free,
	.ioctl = snd_pcm_lib_ioctl,
	.hw_params = pcm_hw_params,
	.hw_free = pcm_hw_free,
	.prepare = pcm_prepare,
	.trigger = pcm_trigger,
	.pointer = pcm_pointer,
};

static int configure_usb(struct us122 *chip)
{
	struct usb_device *dev = chip->clock.dev;
	struct usb_host_endpoint *in, *out;
	int i, err;
	static const u16 values[] = { 0x11, 0x10 };

	err = usb_set_interface(dev, 1, 1);
	if (err)
		return err;
	in = dev->ep_in[1];
	out = dev->ep_out[2];
	if (!us122_owns_endpoint(chip->intf, in) || !us122_owns_endpoint(chip->intf, out) ||
	    !usb_endpoint_is_isoc_in(&in->desc) ||
	    !usb_endpoint_is_isoc_out(&out->desc) ||
	    in->desc.bInterval != 1 || out->desc.bInterval != 1)
		return -ENXIO;
	for (i = 0; i < ARRAY_SIZE(values); i++) {
		err = usb_control_msg_send(dev, 0, 0x49, USB_TYPE_VENDOR | USB_RECIP_DEVICE,
					   values[i], 0, NULL, 0, 1000, GFP_KERNEL);
		if (err && err != -EPIPE)
			return err;
	}
	return 0;
}

static void release_card(struct snd_card *card)
{
	struct us122 *chip = card->private_data;

	us122_midi_free(chip);
	usb_put_dev(chip->clock.dev);
}

static int probe(struct usb_interface *intf, const struct usb_device_id *id)
{
	struct usb_device *dev = interface_to_usbdev(intf);
	struct snd_card *card;
	struct us122 *chip;
	int err;

	if (intf->cur_altsetting->desc.bInterfaceNumber == 0)
		return 0;
	if (intf->cur_altsetting->desc.bInterfaceNumber != 1 ||
	    (dev->speed != USB_SPEED_HIGH && dev->speed != USB_SPEED_FULL))
		return -ENODEV;
	err = snd_card_new(&intf->dev, -1, NULL, THIS_MODULE, sizeof(*chip), &card);
	if (err)
		return err;
	chip = card->private_data;
	chip->card = card;
	chip->intf = intf;
	chip->clock.dev = usb_get_dev(dev);
	chip->clock.transfer = transfer;
	chip->clock.xrun = set_fault;
	spin_lock_init(&chip->clock.lock);
	init_waitqueue_head(&chip->clock.sleep);
	mutex_init(&chip->config);
	INIT_WORK(&chip->xrun_work, stop_xrun);
	card->private_free = release_card;
	strscpy(card->driver, "US122MKII", sizeof(card->driver));
	strscpy(card->shortname, "TASCAM US-122MKII", sizeof(card->shortname));
	snprintf(card->longname, sizeof(card->longname), "%s at %s",
		 card->shortname, dev_name(&dev->dev));
	err = configure_usb(chip);
	if (err)
		goto fail;
	err = snd_pcm_new(card, "US122MKII", 0, 1, 1, &chip->pcm);
	if (err)
		goto fail;
	chip->pcm->private_data = chip;
	strscpy(chip->pcm->name, card->shortname, sizeof(chip->pcm->name));
	snd_pcm_set_ops(chip->pcm, SNDRV_PCM_STREAM_CAPTURE, &pcm_ops);
	snd_pcm_set_ops(chip->pcm, SNDRV_PCM_STREAM_PLAYBACK, &pcm_ops);
	err = snd_pcm_set_managed_buffer_all(chip->pcm, SNDRV_DMA_TYPE_VMALLOC, NULL, 0, 0);
	if (err)
		goto fail;
	err = us122_midi_new(chip);
	if (err)
		goto fail;
	err = start_clock(chip, 44100);
	if (err)
		goto fail;
	err = snd_card_register(card);
	if (err)
		goto fail;
	usb_set_intfdata(intf, card);
	return 0;
fail:
	dev_err(&intf->dev, "US-122MKII initialization failed: %d\n", err);
	stop_clock(chip);
	snd_card_free(card);
	return err;
}

static void disconnect(struct usb_interface *intf)
{
	struct snd_card *card = usb_get_intfdata(intf);
	struct us122 *chip;

	if (!card)
		return;
	usb_set_intfdata(intf, NULL);
	chip = card->private_data;
	WRITE_ONCE(chip->offline, true);
	snd_card_disconnect(card);
	mutex_lock(&chip->config);
	us122_midi_quiesce(chip);
	stop_clock(chip);
	mutex_unlock(&chip->config);
	snd_card_free_when_closed(card);
}

static int suspend(struct usb_interface *intf, pm_message_t message)
{
	struct snd_card *card = usb_get_intfdata(intf);
	struct us122 *chip;

	if (!card)
		return 0;
	chip = card->private_data;
	WRITE_ONCE(chip->suspended, true);
	snd_power_change_state(card, SNDRV_CTL_POWER_D3hot);
	snd_pcm_suspend_all(chip->pcm);
	mutex_lock(&chip->config);
	us122_midi_quiesce(chip);
	stop_clock(chip);
	mutex_unlock(&chip->config);
	return 0;
}

static int resume(struct usb_interface *intf)
{
	struct snd_card *card = usb_get_intfdata(intf);
	struct us122 *chip;
	int err;

	if (!card)
		return 0;
	chip = card->private_data;
	mutex_lock(&chip->config);
	err = configure_usb(chip);
	if (!err)
		err = start_clock(chip, chip->rate);
	if (!err) {
		WRITE_ONCE(chip->suspended, false);
		err = us122_midi_resume(chip);
	}
	if (err) {
		WRITE_ONCE(chip->suspended, true);
		stop_clock(chip);
	} else {
		snd_power_change_state(card, SNDRV_CTL_POWER_D0);
	}
	mutex_unlock(&chip->config);
	return err;
}

static const struct usb_device_id ids[] = {
	{ USB_DEVICE(0x0644, 0x8021) }, {}
};
MODULE_DEVICE_TABLE(usb, ids);
static struct usb_driver us122_driver = {
	.name = "snd-usb-tascam122",
	.id_table = ids,
	.probe = probe,
	.disconnect = disconnect,
	.suspend = suspend,
	.resume = resume,
	.reset_resume = resume,
};
module_usb_driver(us122_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TASCAM US-122MKII stereo duplex PCM and MIDI");
