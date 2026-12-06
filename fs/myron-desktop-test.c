// SPDX-License-Identifier: GPL-2.0-only
/*
 * Opt-in Android bring-up build. Temporarily bind two read-only data files
 * from the matching vendor_dlkm. Run once in init's mount namespace after
 * first-stage mounting, with normal VFS and security checks. No retry,
 * policy/credential changes, executable overlays or writes to a partition.
 */
#define pr_fmt(fmt) "MYRON25 " fmt

#include <crypto/sha2.h>
#include <linux/binfmts.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/sizes.h>
#include <linux/hex.h>
#include <linux/init.h>
#include <linux/magic.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/task_work.h>
#include <trace/events/sched.h>
#include <uapi/linux/mount.h>
#include "internal.h"

/* SHA-256 of the paired build.prop and the two pairs of config files. */
#define SHA_ORIGINAL_PROP \
	"8e18b30be5eed8a2c542f75c1bf1fae525f1b6f0744728887475b31cb573815e"
#define SHA_GL_PROP \
	"df2c9d14502ab1fe1e001e6a63cf866c268b7fb9b11e43c64bf9dab6e4aa2978"
#define SHA_NATIVE_PROP "bd4b8e4e9202534e90820f4c14cd00897fbed7b342832a3e7d24d3f8295e8fa2"
#define SHA_HARDWARE_PROP "6caf23155a01fb1c7a6eeafd1e548a9123bf9eccd06dd8950f8ba5882ba12ed0"
#define SHA_DESKTOP_AUDIO_PROP "39eaf14bfc9476d09e7db2784bd6da701806c619d2d334a4f6aa3d4eabd0d5a3"
#define SHA_AUDIO_XML \
	"6f48e7d7648c130b6049e8593f6329893e832a7bcb782d054bb5cc3145fbf6e5"
#define SHA_SENSORS_CONF \
	"25b7ef8c5e173a450ec362edd68ad368a785fde9dd2bcbb795cc9d626576d608"
#define SHA_ORIGINAL_XML \
	"d4135790975f357d5d49e1b171ab02b38a6764e3bd91250802c0d893a89c859c"
#define SHA_ORIGINAL_CONF \
	"b5d9615774eb270d695fab21081e9d69c619de85feb152203aa2832c93cd9aec"

static const char * const myron_audio =
	"/vendor/etc/audio/sku_canoe/audio_policy_configuration.xml";
static const char * const myron_sensors = "/vendor/etc/sensors/hals.conf";
static struct callback_head config_work;

/* Return a pinned path on success. Reject mutable or non-regular files. */
static int checked_data(const char *name, const char *expected,
			struct path *path, bool dlkm)
{
	struct inode *inode;
	struct file *file;
	loff_t size, pos = 0;
	u8 digest[SHA256_DIGEST_SIZE], want[SHA256_DIGEST_SIZE];
	u8 *buf;
	ssize_t nr;
	int ret;

	ret = kern_path(name, LOOKUP_NO_SYMLINKS, path);
	if (ret)
		return ret;
	inode = d_inode(path->dentry);
	size = i_size_read(inode);
	ret = -EINVAL;
	if (!S_ISREG(inode->i_mode) || (inode->i_mode & 0111) ||
	    !uid_eq(inode->i_uid, GLOBAL_ROOT_UID) ||
	    !__mnt_is_readonly(path->mnt) || !size || size > SZ_64K ||
	    (inode->i_sb->s_magic != EROFS_SUPER_MAGIC_V1 &&
	     (dlkm || inode->i_sb->s_magic != EXT4_SUPER_MAGIC)))
		goto out_path;
	ret = hex2bin(want, expected, sizeof(want));
	if (ret)
		goto out_path;

	buf = kmalloc(size, GFP_KERNEL);
	if (!buf) {
		ret = -ENOMEM;
		goto out_path;
	}
	file = dentry_open(path, O_RDONLY, current_cred());
	if (IS_ERR(file)) {
		ret = PTR_ERR(file);
		goto out_free;
	}
	nr = kernel_read(file, buf, size, &pos);
	fput(file);
	if (nr != size) {
		ret = nr < 0 ? nr : -EIO;
		goto out_free;
	}
	sha256(buf, size, digest);
	if (memcmp(want, digest, sizeof(want))) {
		/* Same partition and identity, plus two HWUI test settings. */
		if (dlkm && !strcmp(name, "/vendor_dlkm/etc/build.prop") &&
		    !strcmp(expected, SHA_ORIGINAL_PROP) &&
		    !hex2bin(want, SHA_GL_PROP, sizeof(want)) &&
		    !memcmp(want, digest, sizeof(want))) {
			pr_notice("MYRON27 matched GL test properties\n");
			goto out_free;
		}
		pr_notice("mismatch %s sha256=%*phN\n", name,
			  SHA256_DIGEST_SIZE, digest);
		ret = -EBADMSG;
	}
out_free:
	kfree(buf);
out_path:
	if (ret)
		path_put(path);
	return ret;
}

static int bind_data(const char *src, const char *src_hash,
		     const char *dst, const char *dst_hash)
{
	struct path upper, lower;
	int ret;

	ret = checked_data(src, src_hash, &upper, true);
	if (ret)
		return ret;
	ret = checked_data(dst, dst_hash, &lower, false);
	if (!ret) {
		ret = path_mount(src, &lower, NULL, MS_BIND, NULL);
		path_put(&lower);
	}
	path_put(&upper);
	return ret;
}

static void myron_exec(void *unused, struct task_struct *task,
		       pid_t old_pid, struct linux_binprm *bprm);

static void bind_test_configs(struct callback_head *unused)
{
	struct path prop;
	int ret, audio = 0, sensors;
	bool hardware;

	unregister_trace_sched_process_exec(myron_exec, NULL);
	/* A matching physical-sensor build uses both original vendor configs. */
	ret = checked_data("/vendor_dlkm/etc/build.prop", SHA_NATIVE_PROP, &prop, true);
	if (!ret) {
		path_put(&prop);
		pr_notice("using vendor audio and sensor HAL configurations\n");
		return;
	}
	if (ret == -EBADMSG) {
		ret = checked_data("/vendor_dlkm/etc/build.prop", SHA_DESKTOP_AUDIO_PROP, &prop, true);
		if (!ret) {
			path_put(&prop);
			audio = bind_data("/vendor_dlkm/etc/myron25_audio.xml", SHA_AUDIO_XML,
					  myron_audio, SHA_ORIGINAL_XML);
			pr_notice("desktop audio policy bind=%d, vendor sensor HALs\n", audio);
			return;
		}
	}
	if (ret == -EBADMSG)
		ret = checked_data("/vendor_dlkm/etc/build.prop", SHA_HARDWARE_PROP, &prop, true);
	hardware = !ret;
	if (ret == -EBADMSG)
		ret = checked_data("/vendor_dlkm/etc/build.prop", SHA_ORIGINAL_PROP, &prop, true);
	if (ret) {
		pr_notice("disabled build.prop ret=%d\n", ret);
		return;
	}
	path_put(&prop);

	if (!hardware)
		audio = bind_data("/vendor_dlkm/etc/myron25_audio.xml", SHA_AUDIO_XML,
				  myron_audio, SHA_ORIGINAL_XML);
	sensors = bind_data("/vendor_dlkm/etc/myron25_sensors.conf",
			    SHA_SENSORS_CONF, myron_sensors, SHA_ORIGINAL_CONF);
	pr_notice("readonly binds audio=%d sensors=%d\n", audio, sensors);
}

/* The tracepoint cannot sleep. Defer VFS operations until return to init. */
static void myron_exec(void *unused, struct task_struct *task,
		       pid_t old_pid, struct linux_binprm *bprm)
{
	if (task_pid_nr(task) != 1 || strcmp(bprm->filename, "/system/bin/init"))
		return;

	init_task_work(&config_work, bind_test_configs);
	if (task_work_add(task, &config_work, TWA_RESUME))
		pr_notice("init task work unavailable\n");
}

static int __init myron_desktop_init(void)
{
	if (!of_machine_is_compatible("qcom,canoe") && !of_machine_is_compatible("qcom,canoep"))
		return 0;
	return register_trace_sched_process_exec(myron_exec, NULL);
}
late_initcall(myron_desktop_init);
