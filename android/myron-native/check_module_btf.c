// SPDX-License-Identifier: GPL-2.0-only
/* Read-only host check of module BTF parsing/relocation, not kernel loading. */
#include <stdio.h>
#include "btf.h"
#include "libbpf.h"

int main(int argc, char **argv)
{
	struct btf *base, *module;
	unsigned int checked = 0, failed = 0;
	long err;
	int i;

	if (argc < 3) {
		fprintf(stderr, "usage: %s VMLINUX_OR_RAW_BTF MODULE.ko...\n", argv[0]);
		return 2;
	}
	base = btf__parse(argv[1], NULL);
	err = libbpf_get_error(base);
	if (err) {
		fprintf(stderr, "FAIL: base BTF: %ld\n", err);
		return 1;
	}
	for (i = 2; i < argc; i++) {
		/* libbpf reads .BTF.base and relocates it against base when present. */
		module = btf__parse_elf_split(argv[i], base);
		err = libbpf_get_error(module);
		if (err) {
			fprintf(stderr, "FAIL: %s: %ld\n", argv[i], err);
			failed++;
			continue;
		}
		checked++;
		btf__free(module);
	}
	btf__free(base);
	printf("%s: %u module BTF records parsed/relocated; %u failures\n",
	       failed ? "FAIL" : "PASS", checked, failed);
	puts("Host libbpf check only; kernel verifier/loading and signatures not tested.");
	return failed ? 1 : 0;
}
