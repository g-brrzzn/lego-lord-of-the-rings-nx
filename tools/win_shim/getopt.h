#pragma once
// lotr: a minimal getopt_long for uam's main.cpp in an MSVC-target host build (no POSIX getopt.h): short options with or
// without an argument, long options as --name value or --name=value; options end at the first non-option or "--".
// Not reentrant (one parse per process, as uam does).
#include <string.h>

#define no_argument 0
#define required_argument 1
#define optional_argument 2

struct option {
	const char* name;
	int has_arg;
	int* flag;
	int val;
};

static char* optarg = 0;
static int optind = 1;
static int shim_optpos = 0;

static inline int getopt_long(int argc, char* const argv[], const char* shortopts, const struct option* longopts,
                              int* longindex)
{
	optarg = 0;
	if (optind >= argc) return -1;
	char* a = argv[optind];
	if (shim_optpos == 0) {
		if (a[0] != '-' || a[1] == 0) return -1;
		if (a[1] == '-' && a[2] == 0) { ++optind; return -1; }
		if (a[1] == '-') {
			const char* name = a + 2;
			const char* eq = strchr(name, '=');
			size_t len = eq ? (size_t)(eq - name) : strlen(name);
			++optind;
			for (int i = 0; longopts && longopts[i].name; ++i) {
				if (strlen(longopts[i].name) != len || strncmp(longopts[i].name, name, len) != 0) continue;
				if (longindex) *longindex = i;
				if (longopts[i].has_arg != no_argument) {
					if (eq) optarg = (char*)eq + 1;
					else if (longopts[i].has_arg == required_argument) {
						if (optind >= argc) return '?';
						optarg = argv[optind++];
					}
				}
				if (longopts[i].flag) { *longopts[i].flag = longopts[i].val; return 0; }
				return longopts[i].val;
			}
			return '?';
		}
		shim_optpos = 1;
	}
	char c = a[shim_optpos++];
	const char* p = strchr(shortopts, c);
	if (!p || c == ':') {
		if (a[shim_optpos] == 0) { shim_optpos = 0; ++optind; }
		return '?';
	}
	if (p[1] == ':') {
		if (a[shim_optpos] != 0) optarg = a + shim_optpos;
		else if (optind + 1 < argc) optarg = argv[++optind];
		else { shim_optpos = 0; ++optind; return '?'; }
		shim_optpos = 0;
		++optind;
		return c;
	}
	if (a[shim_optpos] == 0) { shim_optpos = 0; ++optind; }
	return c;
}
