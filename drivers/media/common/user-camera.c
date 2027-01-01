// SPDX-License-Identifier: GPL-2.0-only
/*
 * Camera with pictures from a program
 *
 * Some cameras only give raw pictures, and applications can do nothing with
 * them. A program can develop them and hand over the results here, and the
 * applications find an ordinary camera.
 *
 * The program opens /dev/user-camera, writes a name for the camera and tells
 * with VIDIOC_S_PARM and VIDIOC_S_FMT what its pictures are like. The camera
 * shows up then. Once somebody wants pictures, poll() reports EPOLLOUT, and
 * VIDIOC_QBUF with a user pointer hands over one. It gets lost when nobody has
 * a buffer for it, like with any other camera. Each open file is one camera,
 * it is gone when the file is closed.
 */

#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fh.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>

/* Programs like to read a few bytes too far in their fastest loops */
#define USER_CAMERA_ROOM	64

struct user_camera_buf {
	struct vb2_v4l2_buffer vb;
	struct list_head list;
};

struct user_camera {
	struct v4l2_device v4l2_dev;
	struct video_device vdev;
	struct vb2_queue queue;
	struct mutex lock;		/* all below, and the queue */
	struct list_head bufs;
	wait_queue_head_t wait;
	struct v4l2_pix_format pix;
	struct v4l2_fract interval;
	char name[32];
	bool registered;
};

/* The queue of the applications */

static int user_camera_queue_setup(struct vb2_queue *q, unsigned int *num_bufs,
				   unsigned int *num_planes,
				   unsigned int sizes[],
				   struct device *alloc_devs[])
{
	struct user_camera *cam = vb2_get_drv_priv(q);

	if (*num_planes)
		return sizes[0] < cam->pix.sizeimage ? -EINVAL : 0;

	*num_planes = 1;
	sizes[0] = cam->pix.sizeimage + USER_CAMERA_ROOM;

	return 0;
}

static int user_camera_buf_prepare(struct vb2_buffer *vb)
{
	struct user_camera *cam = vb2_get_drv_priv(vb->vb2_queue);

	if (vb2_plane_size(vb, 0) < cam->pix.sizeimage)
		return -EINVAL;
	vb2_set_plane_payload(vb, 0, cam->pix.sizeimage);

	return 0;
}

static struct user_camera_buf *to_user_camera_buf(struct vb2_buffer *vb)
{
	return container_of(to_vb2_v4l2_buffer(vb), struct user_camera_buf, vb);
}

static void user_camera_buf_queue(struct vb2_buffer *vb)
{
	struct user_camera *cam = vb2_get_drv_priv(vb->vb2_queue);

	list_add_tail(&to_user_camera_buf(vb)->list, &cam->bufs);
}

static void user_camera_return_bufs(struct user_camera *cam,
				    enum vb2_buffer_state state)
{
	struct user_camera_buf *buf, *tmp;

	list_for_each_entry_safe(buf, tmp, &cam->bufs, list) {
		list_del(&buf->list);
		vb2_buffer_done(&buf->vb.vb2_buf, state);
	}
}

static int user_camera_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct user_camera *cam = vb2_get_drv_priv(q);

	wake_up_interruptible(&cam->wait);

	return 0;
}

static void user_camera_stop_streaming(struct vb2_queue *q)
{
	struct user_camera *cam = vb2_get_drv_priv(q);

	user_camera_return_bufs(cam, VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops user_camera_vb2_ops = {
	.queue_setup = user_camera_queue_setup,
	.buf_prepare = user_camera_buf_prepare,
	.buf_queue = user_camera_buf_queue,
	.start_streaming = user_camera_start_streaming,
	.stop_streaming = user_camera_stop_streaming,
};

static int user_camera_querycap(struct file *file, void *priv,
				struct v4l2_capability *cap)
{
	struct user_camera *cam = video_drvdata(file);

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, cam->name, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:user-camera-%d",
		 cam->vdev.num);

	return 0;
}

static int user_camera_enum_fmt(struct file *file, void *priv,
				struct v4l2_fmtdesc *f)
{
	struct user_camera *cam = video_drvdata(file);

	if (f->index)
		return -EINVAL;
	f->pixelformat = cam->pix.pixelformat;

	return 0;
}

/* There is only one format, what the program makes */
static int user_camera_g_fmt(struct file *file, void *priv,
			     struct v4l2_format *f)
{
	struct user_camera *cam = video_drvdata(file);

	f->fmt.pix = cam->pix;

	return 0;
}

static int user_camera_s_fmt(struct file *file, void *priv,
			     struct v4l2_format *f)
{
	struct user_camera *cam = video_drvdata(file);

	if (vb2_is_busy(&cam->queue))
		return -EBUSY;

	return user_camera_g_fmt(file, priv, f);
}

static int user_camera_enum_framesizes(struct file *file, void *priv,
				       struct v4l2_frmsizeenum *s)
{
	struct user_camera *cam = video_drvdata(file);

	if (s->index || s->pixel_format != cam->pix.pixelformat)
		return -EINVAL;
	s->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	s->discrete.width = cam->pix.width;
	s->discrete.height = cam->pix.height;

	return 0;
}

static int user_camera_enum_frameintervals(struct file *file, void *priv,
					   struct v4l2_frmivalenum *i)
{
	struct user_camera *cam = video_drvdata(file);

	if (i->index || i->pixel_format != cam->pix.pixelformat ||
	    i->width != cam->pix.width || i->height != cam->pix.height)
		return -EINVAL;
	i->type = V4L2_FRMIVAL_TYPE_DISCRETE;
	i->discrete = cam->interval;

	return 0;
}

static int user_camera_g_parm(struct file *file, void *priv,
			      struct v4l2_streamparm *p)
{
	struct user_camera *cam = video_drvdata(file);

	if (p->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	p->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	p->parm.capture.timeperframe = cam->interval;
	p->parm.capture.readbuffers = 2;

	return 0;
}

static int user_camera_enum_input(struct file *file, void *priv,
				  struct v4l2_input *in)
{
	struct user_camera *cam = video_drvdata(file);

	if (in->index)
		return -EINVAL;
	in->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(in->name, cam->name, sizeof(in->name));

	return 0;
}

static int user_camera_g_input(struct file *file, void *priv, unsigned int *i)
{
	*i = 0;

	return 0;
}

static int user_camera_s_input(struct file *file, void *priv, unsigned int i)
{
	return i ? -EINVAL : 0;
}

static const struct v4l2_ioctl_ops user_camera_ioctl_ops = {
	.vidioc_querycap = user_camera_querycap,
	.vidioc_enum_fmt_vid_cap = user_camera_enum_fmt,
	.vidioc_g_fmt_vid_cap = user_camera_g_fmt,
	.vidioc_try_fmt_vid_cap = user_camera_g_fmt,
	.vidioc_s_fmt_vid_cap = user_camera_s_fmt,
	.vidioc_enum_framesizes = user_camera_enum_framesizes,
	.vidioc_enum_frameintervals = user_camera_enum_frameintervals,
	.vidioc_g_parm = user_camera_g_parm,
	.vidioc_s_parm = user_camera_g_parm,
	.vidioc_enum_input = user_camera_enum_input,
	.vidioc_g_input = user_camera_g_input,
	.vidioc_s_input = user_camera_s_input,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_create_bufs = vb2_ioctl_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
};

static const struct v4l2_file_operations user_camera_video_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.read = vb2_fop_read,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

static int user_camera_register(struct user_camera *cam)
{
	struct video_device *vdev = &cam->vdev;
	int ret;

	strscpy(vdev->name, cam->name, sizeof(vdev->name));
	vdev->v4l2_dev = &cam->v4l2_dev;
	vdev->fops = &user_camera_video_fops;
	vdev->ioctl_ops = &user_camera_ioctl_ops;
	vdev->release = video_device_release_empty;
	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING |
			    V4L2_CAP_READWRITE;
	vdev->queue = &cam->queue;
	vdev->lock = &cam->lock;
	video_set_drvdata(vdev, cam);
	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	cam->registered = !ret;

	return ret;
}

static void user_camera_free(struct v4l2_device *v4l2_dev)
{
	struct user_camera *cam = container_of(v4l2_dev, struct user_camera, v4l2_dev);

	mutex_destroy(&cam->lock);
	kfree(cam);
}

/* The side of the program */

static int user_camera_open(struct inode *inode, struct file *file)
{
	struct user_camera *cam;
	struct vb2_queue *q;
	int ret;

	cam = kzalloc_obj(*cam);
	if (!cam)
		return -ENOMEM;

	mutex_init(&cam->lock);
	INIT_LIST_HEAD(&cam->bufs);
	init_waitqueue_head(&cam->wait);
	cam->interval.numerator = 1;
	cam->interval.denominator = 30;
	strscpy(cam->name, "Camera", sizeof(cam->name));

	q = &cam->queue;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	q->io_modes = VB2_MMAP | VB2_DMABUF | VB2_READ;
	q->drv_priv = cam;
	q->buf_struct_size = sizeof(struct user_camera_buf);
	q->ops = &user_camera_vb2_ops;
	q->mem_ops = &vb2_vmalloc_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->min_queued_buffers = 1;
	q->lock = &cam->lock;
	ret = vb2_queue_init(q);
	if (ret)
		goto err_free;

	strscpy(cam->v4l2_dev.name, KBUILD_MODNAME, sizeof(cam->v4l2_dev.name));
	ret = v4l2_device_register(NULL, &cam->v4l2_dev);
	if (ret)
		goto err_free;
	cam->v4l2_dev.release = user_camera_free;
	file->private_data = cam;

	return 0;

err_free:
	mutex_destroy(&cam->lock);
	kfree(cam);

	return ret;
}

static int user_camera_release(struct inode *inode, struct file *file)
{
	struct user_camera *cam = file->private_data;

	if (cam->registered)
		vb2_video_unregister_device(&cam->vdev);
	v4l2_device_unregister(&cam->v4l2_dev);
	v4l2_device_put(&cam->v4l2_dev);

	return 0;
}

static ssize_t user_camera_write(struct file *file, const char __user *buf,
				 size_t len, loff_t *pos)
{
	struct user_camera *cam = file->private_data;

	guard(mutex)(&cam->lock);
	if (cam->registered)
		return -EBUSY;
	if (!len || len >= sizeof(cam->name))
		return -EINVAL;
	if (copy_from_user(cam->name, buf, len))
		return -EFAULT;
	cam->name[len] = '\0';

	return len;
}

static __poll_t user_camera_poll(struct file *file, poll_table *wait)
{
	struct user_camera *cam = file->private_data;

	poll_wait(file, &cam->wait, wait);

	guard(mutex)(&cam->lock);

	return vb2_is_streaming(&cam->queue) ? EPOLLOUT | EPOLLWRNORM : 0;
}

static int user_camera_set_fmt(struct user_camera *cam, void __user *arg)
{
	struct v4l2_pix_format *pix;
	struct v4l2_format f;

	if (copy_from_user(&f, arg, sizeof(f)))
		return -EFAULT;
	pix = &f.fmt.pix;
	if (f.type != V4L2_BUF_TYPE_VIDEO_OUTPUT || !pix->width ||
	    !pix->height || !pix->sizeimage || pix->sizeimage > SZ_256M)
		return -EINVAL;
	pix->field = V4L2_FIELD_NONE;
	pix->priv = 0;
	pix->flags = 0;
	if (cam->registered && !memcmp(pix, &cam->pix, sizeof(*pix)))
		return 0;
	if (vb2_is_busy(&cam->queue))
		return -EBUSY;
	cam->pix = *pix;

	return cam->registered ? 0 : user_camera_register(cam);
}

static int user_camera_set_parm(struct user_camera *cam, void __user *arg)
{
	struct v4l2_streamparm p;

	if (copy_from_user(&p, arg, sizeof(p)))
		return -EFAULT;
	if (p.type != V4L2_BUF_TYPE_VIDEO_OUTPUT ||
	    !p.parm.output.timeperframe.numerator ||
	    !p.parm.output.timeperframe.denominator)
		return -EINVAL;
	cam->interval = p.parm.output.timeperframe;

	return 0;
}

static int user_camera_picture(struct user_camera *cam, void __user *arg)
{
	struct user_camera_buf *buf;
	struct v4l2_buffer b;
	void *to;

	if (copy_from_user(&b, arg, sizeof(b)))
		return -EFAULT;
	if (b.type != V4L2_BUF_TYPE_VIDEO_OUTPUT ||
	    b.memory != V4L2_MEMORY_USERPTR ||
	    b.bytesused != cam->pix.sizeimage)
		return -EINVAL;
	if (!vb2_is_streaming(&cam->queue))
		return -EPIPE;

	buf = list_first_entry_or_null(&cam->bufs, struct user_camera_buf,
				       list);
	if (!buf)
		return 0;
	to = vb2_plane_vaddr(&buf->vb.vb2_buf, 0);
	if (!to || copy_from_user(to, (void __user *)b.m.userptr, b.bytesused))
		return -EFAULT;
	list_del(&buf->list);
	buf->vb.sequence = b.sequence;
	buf->vb.field = V4L2_FIELD_NONE;
	buf->vb.vb2_buf.timestamp = v4l2_buffer_get_timestamp(&b);
	vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_DONE);

	return 0;
}

static long user_camera_ioctl(struct file *file, unsigned int cmd,
			      unsigned long arg)
{
	struct user_camera *cam = file->private_data;
	void __user *p = (void __user *)arg;

	guard(mutex)(&cam->lock);
	switch (cmd) {
	case VIDIOC_S_FMT:
		return user_camera_set_fmt(cam, p);
	case VIDIOC_S_PARM:
		return user_camera_set_parm(cam, p);
	case VIDIOC_QBUF:
		return user_camera_picture(cam, p);
	}

	return -ENOTTY;
}

static const struct file_operations user_camera_fops = {
	.owner = THIS_MODULE,
	.open = user_camera_open,
	.release = user_camera_release,
	.write = user_camera_write,
	.poll = user_camera_poll,
	.unlocked_ioctl = user_camera_ioctl,
};

static struct miscdevice user_camera_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "user-camera",
	.fops = &user_camera_fops,
	.mode = 0600,
};
module_misc_device(user_camera_misc);

MODULE_DESCRIPTION("Camera with pictures from a program");
MODULE_LICENSE("GPL");
