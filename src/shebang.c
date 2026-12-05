/*
 * shebang.c - shebang parsing and interpreter path mapping
 */

#if defined(HAVE_CONFIG_H) && !defined(PREFIX)
# include "config.h"
#endif

#include "shebang.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PREFIX
# error "PREFIX must be defined by the build system"
#endif

const char *er_prefix(void)
{
	static char buf[PATH_MAX];
	static int ready;

	if (!ready) {
		size_t n = strlen(PREFIX);

		if (n >= sizeof buf)
			n = sizeof buf - 1;
		memcpy(buf, PREFIX, n);
		buf[n] = '\0';
		/* The build system already strips a trailing slash, but a prefix
		 * normalised at build time may still be "/" on a very unusual
		 * installation. */
		while (n > 1 && buf[n - 1] == '/')
			buf[--n] = '\0';
		ready = 1;
	}
	return buf;
}

struct er_rule {
	const char *from;	/* path (or path prefix) as written in the script */
	const char *to;		/* replacement, relative to the prefix */
	int exact;		/* 1: whole string must match */
};

/*
 * Order matters: the first match wins, so the most specific rules come
 * first.  "/usr/bin/env" has to be matched exactly, a script that says
 * "#!/usr/bin/envoy" must not be touched.
 */
static const struct er_rule er_rules[] = {
	{ "/usr/bin/env",	"/bin/env",	1 },
	{ "/usr/local/bin/",	"/bin/",	0 },
	{ "/usr/local/sbin/",	"/bin/",	0 },
	{ "/usr/bin/",		"/bin/",	0 },
	{ "/usr/sbin/",		"/bin/",	0 },
	{ "/bin/",		"/bin/",	0 },
	{ "/sbin/",		"/bin/",	0 },
};

int er_map_interpreter(const char *interp, char *dst, size_t dstsz)
{
	const char *prefix = er_prefix();
	size_t i;

	if (!interp || !dst || dstsz == 0)
		return 0;

	for (i = 0; i < sizeof er_rules / sizeof er_rules[0]; i++) {
		const struct er_rule *rule = &er_rules[i];
		size_t flen = strlen(rule->from);
		int n;

		if (rule->exact) {
			if (strcmp(interp, rule->from) != 0)
				continue;
			n = snprintf(dst, dstsz, "%s%s", prefix, rule->to);
		} else {
			if (strncmp(interp, rule->from, flen) != 0)
				continue;
			n = snprintf(dst, dstsz, "%s%s%s",
				     prefix, rule->to, interp + flen);
		}
		if (n < 0 || (size_t)n >= dstsz)
			return 0;
		return 1;
	}
	return 0;
}

enum er_action er_plan_fd(int fd, struct er_plan *plan)
{
	char buf[ER_SHEBANG_MAX + 1];
	char interp[PATH_MAX];
	char mapped[PATH_MAX];
	struct stat st;
	ssize_t n;
	size_t i, start, len;

	if (!plan)
		return ER_KEEP;

	n = pread(fd, buf, ER_SHEBANG_MAX, 0);
	if (n < 2)
		return ER_NOT_SCRIPT;
	if (buf[0] != '#' || buf[1] != '!')
		return ER_NOT_SCRIPT;
	buf[n] = '\0';

	/* The kernel skips blanks between "#!" and the interpreter. */
	i = 2;
	while (i < (size_t)n && (buf[i] == ' ' || buf[i] == '\t'))
		i++;
	start = i;
	while (i < (size_t)n && buf[i] != ' ' && buf[i] != '\t' && buf[i] != '\n')
		i++;
	len = i - start;
	if (len == 0 || len >= sizeof interp)
		return ER_KEEP;	/* kernel would fail as well, do not interfere */

	memcpy(interp, buf + start, len);
	interp[len] = '\0';

	/*
	 * Everything after the interpreter, up to the end of the line, is a
	 * single optional argument.  The kernel does not split it and neither
	 * do we; "#!/usr/bin/env -S python3 -u" relies on env(1) to split.
	 */
	plan->has_optarg = 0;
	plan->optarg[0] = '\0';
	while (i < (size_t)n && (buf[i] == ' ' || buf[i] == '\t'))
		i++;
	if (i < (size_t)n && buf[i] != '\n') {
		start = i;
		while (i < (size_t)n && buf[i] != '\n')
			i++;
		len = i - start;
		if (len >= sizeof plan->optarg)
			return ER_KEEP;
		memcpy(plan->optarg, buf + start, len);
		plan->optarg[len] = '\0';
		plan->has_optarg = 1;
	}

	if (!er_map_interpreter(interp, mapped, sizeof mapped))
		return ER_KEEP;
	if (strcmp(mapped, interp) == 0)
		return ER_KEEP;	/* already points into the prefix */

	/*
	 * Only redirect when the replacement is really usable.  Otherwise the
	 * original call is forwarded and the kernel reports the true error
	 * instead of a misleading one invented here.
	 */
	if (stat(mapped, &st) != 0 || !S_ISREG(st.st_mode))
		return ER_KEEP;
	if (access(mapped, X_OK) != 0)
		return ER_KEEP;

	memcpy(plan->interp, mapped, strlen(mapped) + 1);
	return ER_REDIRECT;
}
