// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) 2007, 2008 Karsten Wiese <fzu@wemgehoertderstaat.de>
 */

#include <linux/usb.h>
#include <linux/slab.h>
#include <linux/delay.h>

#include "usb_stream.h"

/*                             setup                                  */

/* During clock acquisition OUT carries silence at the nominal rate. Once
 * capture is stable, the actual IN lengths pace OUT, including fractional rates. */
static void playback_prep_freqn(struct usb_stream_kernel *sk, struct urb *urb)
{
	unsigned int ticks = sk->dev->speed == USB_SPEED_HIGH ? 8000 : 1000;
	unsigned int p, used = 0;

	urb->number_of_packets = sk->n_o_ps;
	for (p = 0; p < sk->n_o_ps; p++) {
		struct usb_iso_packet_descriptor *packet = &urb->iso_frame_desc[p];

		sk->out_phase += sk->sample_rate;
		packet->offset = used;
		packet->length = (sk->out_phase / ticks) * sk->frame_size;
		sk->out_phase %= ticks;
		used += packet->length;
	}
	urb->transfer_buffer_length = used;
}

static int alloc_pipe(struct usb_stream_kernel *sk, struct urb **urbs,
		      unsigned int pipe, unsigned int maxpacket)
{
	int i, p;

	for (i = 0; i < USB_STREAM_NURBS; i++) {
		struct urb *urb = usb_alloc_urb(sk->n_o_ps, GFP_KERNEL);

		if (!urb)
			return -ENOMEM;
		urbs[i] = urb;
		urb->dev = sk->dev;
		urb->pipe = pipe;
		urb->interval = 1;
		urb->context = sk;
		urb->number_of_packets = sk->n_o_ps;
		urb->transfer_buffer_length = maxpacket * sk->n_o_ps;
		urb->transfer_buffer = kzalloc(urb->transfer_buffer_length, GFP_KERNEL);
		if (!urb->transfer_buffer)
			return -ENOMEM;
		urb->transfer_flags = URB_FREE_BUFFER;
		if (usb_urb_ep_type_check(urb))
			return -EINVAL;
		for (p = 0; p < sk->n_o_ps; p++) {
			urb->iso_frame_desc[p].offset = p * maxpacket;
			urb->iso_frame_desc[p].length = maxpacket;
		}
	}
	return 0;
}

void usb_stream_free(struct usb_stream_kernel *sk)
{
	unsigned int u;

	for (u = 0; u < USB_STREAM_NURBS; ++u) {
		usb_free_urb(sk->inurb[u]);
		sk->inurb[u] = NULL;
		usb_free_urb(sk->outurb[u]);
		sk->outurb[u] = NULL;
	}
}

int usb_stream_new(struct usb_stream_kernel *sk, unsigned int rate,
		   unsigned int maxpacket, unsigned int period_frames, unsigned int frame_size)
{
	unsigned int ticks = sk->dev->speed == USB_SPEED_HIGH ? 8000 : 1000;
	int err;

	sk->n_o_ps = period_frames * ticks / rate;
	if (sk->dev->speed == USB_SPEED_HIGH)
		sk->n_o_ps = max(8U, sk->n_o_ps & ~7U);
	sk->sample_rate = rate;
	sk->frame_size = frame_size;
	sk->state = usb_stream_stopped;
	err = alloc_pipe(sk, sk->inurb, usb_rcvisocpipe(sk->dev, 1), maxpacket);
	if (!err)
		err = alloc_pipe(sk, sk->outurb, usb_sndisocpipe(sk->dev, 2), maxpacket);
	if (err)
		usb_stream_free(sk);
	return err;
}

/*                             start                                  */

static void subs_set_complete(struct urb **urbs, void (*complete)(struct urb *))
{
	int u;

	for (u = 0; u < USB_STREAM_NURBS; u++) {
		struct urb *urb = urbs[u];

		urb->complete = complete;
	}
}

static void playback_from_capture(struct usb_stream_kernel *sk, struct urb *inurb)
{
	struct urb *out = sk->idle_outurb;
	unsigned int p, used = 0;

	out->number_of_packets = inurb->number_of_packets;
	for (p = 0; p < inurb->number_of_packets; p++) {
		struct usb_iso_packet_descriptor *dst = &out->iso_frame_desc[p];

		dst->offset = used;
		dst->length = inurb->iso_frame_desc[p].actual_length;
		used += dst->length;
	}
	out->transfer_buffer_length = used;
}

static void prepare_inurb(int number_of_packets, struct urb *iu)
{
	struct usb_iso_packet_descriptor *id;
	int p;

	iu->number_of_packets = number_of_packets;
	id = iu->iso_frame_desc;
	id->offset = 0;
	for (p = 0; p < iu->number_of_packets - 1; ++p)
		id[p + 1].offset = id[p].offset + id[p].length;

	iu->transfer_buffer_length =
		id[0].length * iu->number_of_packets;
}

static int submit_urbs(struct usb_stream_kernel *sk,
		       struct urb *inurb, struct urb *outurb)
{
	int err;

	prepare_inurb(sk->idle_outurb->number_of_packets, sk->idle_inurb);
	err = usb_submit_urb(sk->idle_inurb, GFP_ATOMIC);
	if (err < 0)
		goto report_failure;

	sk->idle_inurb = sk->completed_inurb;
	sk->completed_inurb = inurb;
	err = usb_submit_urb(sk->idle_outurb, GFP_ATOMIC);
	if (err < 0)
		goto report_failure;

	sk->idle_outurb = sk->completed_outurb;
	sk->completed_outurb = outurb;
	return 0;

report_failure:
	dev_err(&sk->dev->dev, "%s error: %i\n", __func__, err);
	return err;
}

/* Completion order across the two endpoints can differ. Match the actual
 * input/output URB pair before advancing the four-slot submission ring. */
static void stream_complete(struct urb *urb)
{
	struct usb_stream_kernel *sk = urb->context;
	bool input = usb_pipein(urb->pipe);
	struct urb **queue = input ? sk->inurb : sk->outurb;
	unsigned long flags;
	unsigned int i;

	spin_lock_irqsave(&sk->lock, flags);
	if (!sk->accept || sk->state == usb_stream_xrun)
		goto unlock;
	if (urb->status || urb->error_count)
		goto fault;
	for (i = 0; i < USB_STREAM_NURBS; i++)
		if (queue[i] == urb)
			break;
	if (WARN_ON_ONCE(i == USB_STREAM_NURBS))
		goto fault;
	if (input)
		sk->input_done |= BIT(i);
	else
		sk->output_done |= BIT(i);

	while ((sk->input_done & sk->output_done) & BIT(sk->next_pair)) {
		unsigned int slot = sk->next_pair;
		struct urb *in = sk->inurb[slot], *out = sk->outurb[slot];
		bool empty = false;
		int p;

		sk->input_done &= ~BIT(slot);
		sk->output_done &= ~BIT(slot);
		sk->next_pair = (slot + 1) % USB_STREAM_NURBS;
		for (p = 0; p < in->number_of_packets; p++) {
			struct usb_iso_packet_descriptor *packet = &in->iso_frame_desc[p];

			if (packet->status || packet->actual_length > packet->length ||
			    packet->actual_length % sk->frame_size)
				goto fault;
			if (!packet->actual_length)
				empty = true;
		}
		if (empty) {
			if (sk->state == usb_stream_ready)
				goto fault;
			sk->sync_bytes = 0;
			playback_prep_freqn(sk, sk->idle_outurb);
		} else {
			playback_from_capture(sk, in);
			if (sk->state == usb_stream_ready) {
				sk->transfer(sk, in, sk->idle_outurb);
			} else {
				/* Retain the initial clock-settling window of snd-usb-us122l. */
				sk->sync_bytes += sk->idle_outurb->transfer_buffer_length;
				if (sk->sync_bytes > 360000) {
					sk->state = usb_stream_ready;
					wake_up_all(&sk->sleep);
				}
			}
		}
		if (submit_urbs(sk, in, out))
			goto fault;
	}
	goto unlock;
fault:
	sk->state = usb_stream_xrun;
	sk->xrun(sk);
	wake_up_all(&sk->sleep);
unlock:
	spin_unlock_irqrestore(&sk->lock, flags);
}

int usb_stream_start(struct usb_stream_kernel *sk)
{
	unsigned long flags;
	int u, err;
	int try = 0;

	if (sk->state != usb_stream_stopped)
		return -EAGAIN;

	subs_set_complete(sk->inurb, stream_complete);
	subs_set_complete(sk->outurb, stream_complete);
dotry:
	spin_lock_irqsave(&sk->lock, flags);
	sk->accept = true;
	sk->idle_inurb = sk->inurb[USB_STREAM_NURBS - 2];
	sk->idle_outurb = sk->outurb[USB_STREAM_NURBS - 2];
	sk->completed_inurb = sk->inurb[USB_STREAM_NURBS - 1];
	sk->completed_outurb = sk->outurb[USB_STREAM_NURBS - 1];

	sk->sync_bytes = 0;
	sk->out_phase = 0;
	sk->input_done = 0;
	sk->output_done = 0;
	sk->next_pair = 0;
	++try;
	for (u = 0; u < 2; u++) {
		struct urb *inurb = sk->inurb[u];
		struct urb *outurb = sk->outurb[u];

		playback_prep_freqn(sk, outurb);
		inurb->number_of_packets = outurb->number_of_packets;
		inurb->transfer_buffer_length =
			inurb->number_of_packets *
			inurb->iso_frame_desc[0].length;

		err = usb_submit_urb(inurb, GFP_ATOMIC);
		if (err < 0) {
			dev_err(&sk->dev->dev,
				"%s: usb_submit_urb(sk->inurb[%i]) returned %i\n",
				__func__, u, err);
			spin_unlock_irqrestore(&sk->lock, flags);
			return err;
		}
		outurb->start_frame = inurb->start_frame;
		err = usb_submit_urb(outurb, GFP_ATOMIC);
		if (err < 0) {
			dev_err(&sk->dev->dev,
				"%s: usb_submit_urb(sk->outurb[%i]) returned %i\n",
				__func__, u, err);
			spin_unlock_irqrestore(&sk->lock, flags);
			return err;
		}

		if (inurb->start_frame != outurb->start_frame) {
			dev_dbg(&sk->dev->dev,
				"%s: u[%i] start_frames differ in:%u out:%u\n",
				__func__, u, inurb->start_frame, outurb->start_frame);
			goto check_retry;
		}
	}
	try = 0;
check_retry:
	spin_unlock_irqrestore(&sk->lock, flags);
	if (try) {
		usb_stream_stop(sk);
		if (try < 5) {
			msleep(1500);
			dev_dbg(&sk->dev->dev, "goto dotry;\n");
			goto dotry;
		}
		dev_warn(&sk->dev->dev,
			 "%s: couldn't start all urbs on the same start_frame.\n",
			 __func__);
		return -EFAULT;
	}

	wait_event_timeout(sk->sleep, READ_ONCE(sk->state) == usb_stream_ready ||
			   READ_ONCE(sk->state) == usb_stream_xrun, msecs_to_jiffies(3000));
	return READ_ONCE(sk->state) == usb_stream_ready ? 0 : -EIO;
}


/*                             stop                                   */

void usb_stream_stop(struct usb_stream_kernel *sk)
{
	int u;

	unsigned long flags;

	if (!sk->inurb[0])
		return;
	spin_lock_irqsave(&sk->lock, flags);
	sk->accept = false;
	spin_unlock_irqrestore(&sk->lock, flags);
	for (u = 0; u < USB_STREAM_NURBS; ++u) {
		usb_kill_urb(sk->inurb[u]);
		usb_kill_urb(sk->outurb[u]);
	}
	sk->state = usb_stream_stopped;
	msleep(400);
}
