// SPDX-License-Identifier: GPL-2.0-only
/* Check real captured base types without publishing the captured BTF. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "btf.h"
#include "libbpf.h"

int main(int argc, char **argv)
{
	const char *names[] = { "file", "dentry", "device", "kernfs_open_file",
		"kobject", "page", "address_space", "class", "device_node",
		"attribute_group" };
	struct btf *base, *split, *distilled, *out, *parsed_base, *parsed_split;
	const struct btf_type *t, *got, *ptr;
	const struct btf_member *a, *b;
	const void *raw;
	__u32 size, id, count, targets[128];
	unsigned int i, j, n = 0;
	int ret;
	bool old;

	if (argc < 2 || argc > 3 ||
	    (argc == 3 && strcmp(argv[2], "--expect-ambiguity"))) {
		fprintf(stderr, "usage: %s BASE.btf [--expect-ambiguity]\n", argv[0]);
		return 2;
	}
	old = argc == 3;
	base = btf__parse_raw(argv[1]);
	assert(!libbpf_get_error(base));
	count = btf__type_cnt(base);
	split = btf__new_empty_split(base);
	assert(split && !libbpf_get_error(split));
	for (id = 1; id < count; id++) {
		t = btf__type_by_id(base, id);
		if (!btf_is_struct(t))
			continue;
		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			if (strcmp(btf__name_by_offset(base, t->name_off), names[i]))
				continue;
			assert(n < sizeof(targets) / sizeof(targets[0]));
			targets[n++] = id;
			assert(btf__add_ptr(split, id) == count + n - 1);
			break;
		}
	}
	assert(n > 0);
	assert(!btf__distill_base(split, &distilled, &out));
	raw = btf__raw_data(distilled, &size);
	assert(raw);
	parsed_base = btf__new(raw, size);
	assert(parsed_base && !libbpf_get_error(parsed_base));
	printf("distilled_base_bytes=%u ", size);
	raw = btf__raw_data(out, &size);
	assert(raw);
	parsed_split = btf__new_split(raw, size, parsed_base);
	assert(parsed_split && !libbpf_get_error(parsed_split));
	printf("split_bytes=%u ", size);
	ret = btf__relocate(parsed_split, base);
	if (old) {
		assert(ret == -EINVAL);
		printf("PASS: captured base reproduces relocation ambiguity\n");
	} else {
		assert(!ret);
		for (i = 0; i < n; i++) {
			t = btf__type_by_id(base, targets[i]);
			ptr = btf__type_by_id(parsed_split, count + i);
			assert(ptr && btf_is_ptr(ptr));
			got = btf__type_by_id(parsed_split, ptr->type);
			assert(got && btf_is_struct(got));
			assert(t->size == got->size && t->info == got->info);
			assert(!strcmp(btf__name_by_offset(base, t->name_off),
				       btf__name_by_offset(parsed_split, got->name_off)));
			a = btf_members(t);
			b = btf_members(got);
			for (j = 0; j < btf_vlen(t); j++) {
				assert(a[j].offset == b[j].offset);
				assert(!strcmp(btf__name_by_offset(base, a[j].name_off),
					       btf__name_by_offset(parsed_split, b[j].name_off)));
				assert(btf__resolve_size(base, a[j].type) ==
				       btf__resolve_size(parsed_split, b[j].type));
			}
		}
		printf("PASS: %u captured composites retain names, sizes, members and offsets\n", n);
	}
	btf__free(parsed_split);
	btf__free(parsed_base);
	btf__free(out);
	btf__free(distilled);
	btf__free(split);
	btf__free(base);
	return 0;
}
