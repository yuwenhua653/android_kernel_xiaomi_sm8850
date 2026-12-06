// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the post-firmware dump setup and extraction with an optional IPC logger. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IPAERR(...) ((void)0)
#define IPADBG(...) ((void)0)
#define GFP_KERNEL 0
#define IPA_ELF_CHUNK_SIZE 16384
#define IPC_BUF_CHUNKS 14
#define IPC_BUF_SIZE (IPC_BUF_CHUNKS * IPA_ELF_CHUNK_SIZE)

struct ipa3_context { void *logbuf; };
struct gsi_ctx { unsigned int version; };
struct elf_ssr_driver_dump_entry {
	char region_name[100];
	void *buffer_pointer;
	size_t buffer_size;
	unsigned char entry_num;
};

static struct elf_ssr_driver_dump_entry entries[32];
static size_t num_of_regions_registered;
static char *ipc_buf[IPC_BUF_CHUNKS];
static struct ipa3_context ipa;
static int region_list_mutex, extract_calls, read_sizes[IPC_BUF_CHUNKS];
static bool fail_alloc;
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static void *kmalloc(size_t size, int flags) { return fail_alloc ? NULL : malloc(size); }
static void *ipa3_get_ipc_logbuf(void) { return ipa.logbuf; }
static int ipc_log_extract(void *handle, char *buf, int size)
{
	assert(handle && handle == ipa.logbuf && buf && size == IPA_ELF_CHUNK_SIZE);
	assert(extract_calls < IPC_BUF_CHUNKS);
	return read_sizes[extract_calls++];
}
static void strscpy(char *dst, const char *src, size_t size)
{
	assert(strlen(src) < size);
	strcpy(dst, src);
}
static struct elf_ssr_driver_dump_entry *ipa_ssr_driver_dump_find_entry_by_name(const char *name)
{
	for (size_t i = 0; i < num_of_regions_registered; i++)
		if (!strcmp(entries[i].region_name, name))
			return &entries[i];
	return NULL;
}
static struct elf_ssr_driver_dump_entry *ipa_ssr_driver_dump_find_next_free_entry(void)
{
	assert(region_list_mutex);
	return num_of_regions_registered < 32 ? &entries[num_of_regions_registered] : NULL;
}

/* DRIVER FUNCTIONS */

static void reset(void)
{
	assert(!region_list_mutex);
	for (size_t i = 0; i < IPC_BUF_CHUNKS; i++) {
		free(ipc_buf[i]);
		ipc_buf[i] = NULL;
	}
	memset(entries, 0, sizeof(entries));
	memset(read_sizes, 0, sizeof(read_sizes));
	num_of_regions_registered = 0;
	extract_calls = 0;
	ipa.logbuf = NULL;
	fail_alloc = false;
}

int main(void)
{
	struct gsi_ctx gsi = { 0 };
	char logger;

	ipa_ssr_driver_dump_init(&ipa, &gsi);
	assert(num_of_regions_registered == 2);
	assert(entries[0].buffer_pointer == &ipa && entries[0].buffer_size == sizeof(ipa));
	assert(entries[1].buffer_pointer == &gsi && entries[1].buffer_size == sizeof(gsi));
	assert(!ipa_ipc_logs_register_each_page("ipc_logs"));
	assert(!extract_calls && !ipc_buf[0] && num_of_regions_registered == 2);

	ipa.logbuf = &logger;
	assert(!ipa_ipc_logs_register_each_page("ipc_logs"));
	assert(extract_calls == 1 && num_of_regions_registered == 2);
	extract_calls = 0;
	read_sizes[0] = IPA_ELF_CHUNK_SIZE;
	read_sizes[1] = 27;
	assert(!ipa_ipc_logs_register_each_page("ipc_logs"));
	assert(extract_calls == 3 && num_of_regions_registered == 4);
	assert(entries[2].entry_num == 1 && entries[2].buffer_size == IPA_ELF_CHUNK_SIZE);
	assert(entries[3].entry_num == 2 && entries[3].buffer_size == 27);
	reset();

	ipa_ssr_driver_dump_init(&ipa, NULL);
	assert(num_of_regions_registered == 1);
	ipa.logbuf = &logger;
	fail_alloc = true;
	assert(ipa_ipc_logs_register_each_page("ipc_logs") != 0 && !extract_calls);
	fail_alloc = false;
	read_sizes[0] = -EIO;
	assert(ipa_ipc_logs_register_each_page("ipc_logs") == -EIO);
	read_sizes[1] = IPA_ELF_CHUNK_SIZE + 1;
	assert(ipa_ipc_logs_register_each_page("ipc_logs") == -EOVERFLOW);
	assert(num_of_regions_registered == 1);
	reset();

	ipa.logbuf = &logger;
	for (size_t i = 0; i < IPC_BUF_CHUNKS; i++)
		read_sizes[i] = IPA_ELF_CHUNK_SIZE;
	assert(!ipa_ipc_logs_register_each_page("ipc_logs"));
	assert(num_of_regions_registered == IPC_BUF_CHUNKS && extract_calls == IPC_BUF_CHUNKS);
	reset();
	puts("PASS IPA post-firmware dump setup: missing and present IPC logger, mandatory contexts, empty, partial, failed and bounded extraction");
}
