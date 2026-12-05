/*
 * test_shebang.c - unit tests for the pure parsing/mapping code
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "shebang.h"

#ifndef PREFIX
# error "PREFIX must be defined by the build system"
#endif

static int failures;
static int checks;

#define CHECK(cond, what) do {						\
	checks++;							\
	if (!(cond)) {							\
		failures++;						\
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, what); \
	}								\
} while (0)

static int write_temp(const char *content, size_t len, char *path, size_t pathsz)
{
	static int counter;
	int fd;

	snprintf(path, pathsz, "/tmp/er-shebang-%ld-%d", (long)getpid(),
		 counter++);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0700);
	if (fd < 0)
		return -1;
	if (write(fd, content, len) != (ssize_t)len) {
		close(fd);
		unlink(path);
		return -1;
	}
	close(fd);
	return 0;
}

static enum er_action plan_for(const char *content, struct er_plan *plan)
{
	char path[256];
	int fd;
	enum er_action action;

	if (write_temp(content, strlen(content), path, sizeof path) != 0)
		return ER_NOT_SCRIPT;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return ER_NOT_SCRIPT;
	action = er_plan_fd(fd, plan);
	close(fd);
	unlink(path);
	return action;
}

static void mkdir_p(const char *path)
{
	char buf[PATH_MAX];
	size_t i;

	snprintf(buf, sizeof buf, "%s", path);
	for (i = 1; buf[i]; i++) {
		if (buf[i] != '/')
			continue;
		buf[i] = '\0';
		mkdir(buf, 0755);
		buf[i] = '/';
	}
	mkdir(buf, 0755);
}

/* Make sure PREFIX/bin/{sh,env} exist so that mapping succeeds. */
static int prepare_prefix(void)
{
	char dir[PATH_MAX], target[PATH_MAX];
	const char *prefix = er_prefix();

	snprintf(dir, sizeof dir, "%s/bin", prefix);
	mkdir_p(prefix);
	mkdir(dir, 0755);

	snprintf(target, sizeof target, "%s/sh", dir);
	unlink(target);
	if (symlink("/bin/sh", target) != 0)
		return -1;

	snprintf(target, sizeof target, "%s/env", dir);
	unlink(target);
	if (symlink("/usr/bin/env", target) != 0)
		return -1;

	return 0;
}

int main(void)
{
	struct er_plan plan;
	char expect[PATH_MAX];
	const char *prefix = er_prefix();

	if (prepare_prefix() != 0) {
		fprintf(stderr, "cannot prepare test prefix %s: %s\n",
			prefix, strerror(errno));
		return 77;	/* skip */
	}

	/* 1. plain /bin/sh shebang is redirected */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!/bin/sh\necho hi\n", &plan) == ER_REDIRECT,
	      "#!/bin/sh is redirected");
	snprintf(expect, sizeof expect, "%s/bin/sh", prefix);
	CHECK(strcmp(plan.interp, expect) == 0, "interpreter points into prefix");
	CHECK(plan.has_optarg == 0, "no optional argument");

	/* 2. /usr/bin/python3 style */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!/usr/bin/sh\n", &plan) == ER_REDIRECT,
	      "#!/usr/bin/... is redirected");
	CHECK(strcmp(plan.interp, expect) == 0, "/usr/bin maps to prefix/bin");

	/* 3. env without arguments */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!/usr/bin/env sh\n", &plan) == ER_REDIRECT,
	      "#!/usr/bin/env is redirected");
	snprintf(expect, sizeof expect, "%s/bin/env", prefix);
	CHECK(strcmp(plan.interp, expect) == 0, "env maps to prefix/bin/env");
	CHECK(plan.has_optarg == 1 && strcmp(plan.optarg, "sh") == 0,
	      "env keeps its argument");

	/* 4. env -S, the whole remainder is a single argument */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!/usr/bin/env -S sh -e\n", &plan) == ER_REDIRECT,
	      "env -S is redirected");
	CHECK(plan.has_optarg == 1 && strcmp(plan.optarg, "-S sh -e") == 0,
	      "optional argument is not split");

	/* 5. already prefixed: nothing to do */
	{
		char script[PATH_MAX + 32];

		snprintf(script, sizeof script, "#!%s/bin/sh\n", prefix);
		memset(&plan, 0, sizeof plan);
		CHECK(plan_for(script, &plan) == ER_KEEP,
		      "already prefixed shebang is left alone");
	}

	/* 6. interpreter that does not exist in the prefix: no redirect */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!/usr/bin/nonexistent-interpreter\n", &plan) == ER_KEEP,
	      "missing prefix interpreter means no redirect");

	/* 7. not a script at all */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("echo hi\n", &plan) == ER_NOT_SCRIPT, "text file ignored");
	CHECK(plan_for("\177ELFxxxxxxxx\n", &plan) == ER_NOT_SCRIPT,
	      "ELF file ignored");

	/* 8. empty interpreter */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!\n", &plan) == ER_KEEP, "empty shebang is left alone");

	/* 9. blanks between #! and the interpreter */
	memset(&plan, 0, sizeof plan);
	CHECK(plan_for("#!   /bin/sh\n", &plan) == ER_REDIRECT,
	      "blanks before the interpreter are accepted");

	/* 10. mapping helper on its own */
	{
		char out[PATH_MAX];
		size_t plen;

		CHECK(er_map_interpreter("/usr/bin/envoy", out, sizeof out) == 1,
		      "/usr/bin/envoy matches the /usr/bin/ rule");
		plen = strlen(prefix);
		CHECK(strncmp(out, prefix, plen) == 0 &&
		      strcmp(out + plen, "/bin/envoy") == 0,
		      "mapped path is prefix/bin/envoy");
		CHECK(er_map_interpreter("/opt/other/python", out, sizeof out) == 0,
		      "unrelated paths are not mapped");
	}

	printf("%d checks, %d failure(s)\n", checks, failures);
	return failures ? 1 : 0;
}
