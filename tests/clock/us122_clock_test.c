// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the production completion handler with real kernel URB structures.
 * Only the handoff to the host controller is replaced for this test module. */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/usb.h>

static int fake_submit(struct urb *urb, gfp_t flags)
{
	return 0;
}

#define usb_submit_urb fake_submit
#include "../../kernel/usb_stream.c"
#undef usb_submit_urb

struct fixture {
	struct usb_stream_kernel sk;
	struct usb_device dev;
	struct usb_host_endpoint in, out;
	unsigned int callbacks, faults;
	int err;
};

static void check_data(struct usb_stream_kernel *sk, struct urb *in, struct urb *out)
{
	struct fixture *f = container_of(sk, struct fixture, sk);
	unsigned int slot = f->callbacks++ % USB_STREAM_NURBS;
	int p;

	if (in != sk->inurb[slot] || out != sk->outurb[(slot + 2) % USB_STREAM_NURBS] ||
	    out->number_of_packets != in->number_of_packets)
		f->err = -EINVAL;
	for (p = 0; p < out->number_of_packets; p++)
		if (out->iso_frame_desc[p].length != in->iso_frame_desc[p].actual_length)
			f->err = -EINVAL;
}

static void note_fault(struct usb_stream_kernel *sk)
{
	container_of(sk, struct fixture, sk)->faults++;
}

static int exercise(struct fixture *f, unsigned int rate, enum usb_device_speed speed)
{
	struct usb_stream_kernel *sk = &f->sk;
	unsigned int frames = speed == USB_SPEED_HIGH ? 120 : 144;
	unsigned int packet = rate / (speed == USB_SPEED_HIGH ? 8000 : 1000) * 6;
	unsigned int round, first, second;
	int slot, p;

	f->dev.speed = speed;
	f->dev.ep_in[1] = &f->in;
	f->dev.ep_out[2] = &f->out;
	f->in.desc.bEndpointAddress = 0x81;
	f->out.desc.bEndpointAddress = 2;
	f->in.desc.bmAttributes = f->out.desc.bmAttributes = USB_ENDPOINT_XFER_ISOC;
	f->in.desc.wMaxPacketSize = f->out.desc.wMaxPacketSize = cpu_to_le16(packet);
	sk->dev = &f->dev;
	sk->transfer = check_data;
	sk->xrun = note_fault;
	spin_lock_init(&sk->lock);
	init_waitqueue_head(&sk->sleep);
	if (!usb_stream_new(sk, &f->dev, 1, 2, rate, packet, frames, 6))
		return -ENOMEM;
	sk->accept = true;
	sk->s->state = usb_stream_ready;
	sk->completed_inurb = sk->inurb[3];
	sk->completed_outurb = sk->outurb[3];
	sk->idle_inurb = sk->inurb[2];
	sk->idle_outurb = sk->outurb[2];
	for (slot = 0; slot < 4; slot++) {
		sk->inurb[slot]->number_of_packets = frames * 6 / packet;
		for (p = 0; p < sk->inurb[slot]->number_of_packets; p++)
			sk->inurb[slot]->iso_frame_desc[p].actual_length = packet;
	}
	for (round = 0; round < 16; round++) {
		first = (2 * round) % 4;
		second = first + 1;
		if (round % 2) {
			stream_complete(sk->outurb[first]);
			stream_complete(sk->outurb[second]);
			stream_complete(sk->inurb[first]);
			stream_complete(sk->inurb[second]);
		} else {
			stream_complete(sk->inurb[first]);
			stream_complete(sk->inurb[second]);
			stream_complete(sk->outurb[first]);
			stream_complete(sk->outurb[second]);
		}
	}
	if (f->callbacks != 32 || f->faults)
		f->err = -EINVAL;
	sk->inurb[0]->status = -ESHUTDOWN;
	stream_complete(sk->inurb[0]);
	stream_complete(sk->outurb[0]);
	if (f->faults != 1 || f->callbacks != 32)
		f->err = -EINVAL;
	usb_stream_free(sk);
	return f->err;
}

static int __init clock_test_init(void)
{
	static const unsigned int rates[] = { 48000, 96000, 48000 };
	int i, err;

	for (i = 0; i < ARRAY_SIZE(rates); i++) {
		struct fixture *f = kzalloc(sizeof(*f), GFP_KERNEL);

		if (!f)
			return -ENOMEM;
		err = exercise(f, rates[i], i == 2 ? USB_SPEED_FULL : USB_SPEED_HIGH);
		kfree(f);
		if (err)
			return err;
	}
	return 0;
}

static void __exit clock_test_exit(void) {}
module_init(clock_test_init);
module_exit(clock_test_exit);
MODULE_LICENSE("GPL");
