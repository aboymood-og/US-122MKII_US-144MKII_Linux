/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __USB_STREAM_H
#define __USB_STREAM_H

enum us122_stream_state { usb_stream_stopped, usb_stream_ready, usb_stream_xrun };

#define USB_STREAM_NURBS 4

struct usb_stream_kernel {
	enum us122_stream_state state;
	unsigned int sample_rate, frame_size, sync_bytes;
	spinlock_t lock;
	bool accept;
	void (*transfer)(struct usb_stream_kernel *, struct urb *, struct urb *);
	void (*xrun)(struct usb_stream_kernel *);
	struct usb_device *dev;

	unsigned int n_o_ps;

	struct urb *inurb[USB_STREAM_NURBS];
	struct urb *idle_inurb;
	struct urb *completed_inurb;
	struct urb *outurb[USB_STREAM_NURBS];
	struct urb *idle_outurb;
	struct urb *completed_outurb;
	unsigned int input_done;
	unsigned int output_done;
	unsigned int next_pair;

	wait_queue_head_t sleep;

	unsigned int out_phase;
};

int usb_stream_new(struct usb_stream_kernel *sk, unsigned int rate,
		   unsigned int maxpacket, unsigned int period_frames, unsigned int frame_size);
void usb_stream_free(struct usb_stream_kernel *sk);
int usb_stream_start(struct usb_stream_kernel *sk);
void usb_stream_stop(struct usb_stream_kernel *sk);

#endif /* __USB_STREAM_H */
