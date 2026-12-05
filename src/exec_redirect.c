/*
 * exec_redirect.c - runtime shebang redirection through LD_PRELOAD
 *
 * The library interposes the exec family of functions.  When the file that
 * is about to be executed is a script whose interpreter lives outside the
 * prefix, the call is rerouted to the prefixed interpreter:
 *
 *     execve("/usr/bin/foo", argv, envp)
 *       -> execve(PREFIX "/bin/foo", [interp, optarg] + [path] + argv[1:])
 *
 * which reproduces the argv layout the kernel itself would have built.  The
 * script is never modified and "$0" inside the script stays the original
 * path.
 */

#if defined(HAVE_CONFIG_H) && !defined(PREFIX)
# include "config.h"
#endif

#define _GNU_SOURCE 1

#include "shebang.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

extern char **environ;

/*
 * Hard limit on successive redirections in one process tree.  A prefixed
 * interpreter may itself be a script (for example a wrapper installed into
 * PREFIX/bin), and two such wrappers may point at each other.
 */
#define ER_MAX_DEPTH 4

#define ER_DEPTH_ENV   "_EXEC_REDIRECT_DEPTH"
#define ER_DISABLE_ENV "_EXEC_REDIRECT_DISABLE"

static int (*real_execve)(const char *, char *const[], char *const[]);
static int (*real_fexecve)(int, char *const[], char *const[]);
static int (*real_posix_spawn)(pid_t *, const char *,
			       const posix_spawn_file_actions_t *,
			       const posix_spawnattr_t *,
			       char *const[], char *const[]);
static int (*real_posix_spawnp)(pid_t *, const char *,
				const posix_spawn_file_actions_t *,
				const posix_spawnattr_t *,
				char *const[], char *const[]);

static void er_resolve(void)
{
	if (real_execve)
		return;
	real_execve = (int (*)(const char *, char *const[], char *const[]))
		dlsym(RTLD_NEXT, "execve");
	real_fexecve = (int (*)(int, char *const[], char *const[]))
		dlsym(RTLD_NEXT, "fexecve");
	real_posix_spawn = (int (*)(pid_t *, const char *,
				    const posix_spawn_file_actions_t *,
				    const posix_spawnattr_t *,
				    char *const[], char *const[]))
		dlsym(RTLD_NEXT, "posix_spawn");
	real_posix_spawnp = (int (*)(pid_t *, const char *,
				     const posix_spawn_file_actions_t *,
				     const posix_spawnattr_t *,
				     char *const[], char *const[]))
		dlsym(RTLD_NEXT, "posix_spawnp");
}

/*
 * True when this process must not be touched at all: either redirection was
 * switched off explicitly, or the loader flagged the process as secure
 * (setuid/setgid).  Interfering with a privileged process is never correct.
 */
static int er_bypass(void)
{
	const char *v = getenv(ER_DISABLE_ENV);

	if (v && *v && strcmp(v, "0") != 0)
		return 1;
	if (getauxval(AT_SECURE) != 0)
		return 1;
	return 0;
}

static const char *er_env_get(char *const envp[], const char *name)
{
	size_t n = strlen(name);
	size_t i;

	if (!envp)
		return NULL;
	for (i = 0; envp[i]; i++)
		if (strncmp(envp[i], name, n) == 0 && envp[i][n] == '=')
			return envp[i] + n + 1;
	return NULL;
}

static int er_depth(char *const envp[])
{
	const char *v = er_env_get(envp, ER_DEPTH_ENV);
	int d;

	if (!v)
		return 0;
	d = atoi(v);
	return d < 0 ? 0 : d;
}

/*
 * Return a copy of envp with NAME=VALUE set.  Array and string are one
 * allocation, so a single free() releases both.
 */
static char **er_env_with(char *const envp[], const char *name, const char *value)
{
	size_t n = 0, j = 0, i;
	size_t nlen = strlen(name), vlen = strlen(value);
	size_t nentry;
	char **out;
	char *slot;
	int replaced = 0;

	if (envp)
		while (envp[n])
			n++;
	nentry = (n + 2) * sizeof(char *);

	out = malloc(nentry + nlen + vlen + 2);
	if (!out)
		return NULL;
	slot = (char *)(out + n + 2);
	memcpy(slot, name, nlen);
	slot[nlen] = '=';
	memcpy(slot + nlen + 1, value, vlen);
	slot[nlen + 1 + vlen] = '\0';

	for (i = 0; i < n; i++) {
		if (strncmp(envp[i], name, nlen) == 0 && envp[i][nlen] == '=') {
			if (!replaced) {
				out[j++] = slot;
				replaced = 1;
			}
			continue;
		}
		out[j++] = envp[i];
	}
	if (!replaced)
		out[j++] = slot;
	out[j] = NULL;
	return out;
}

/*
 * Build the argv the kernel would have built for the script:
 *
 *     [interp, (optarg)?, path, argv[1], argv[2], ...]
 */
static char **er_build_argv(const char *interp, const char *optarg,
			    int has_optarg, const char *path,
			    char *const argv[])
{
	size_t argc = 0, j = 0, i;
	char **nargv;
	size_t extra = has_optarg ? 2 : 1;

	if (argv)
		while (argv[argc])
			argc++;

	nargv = malloc((argc + extra + 1) * sizeof(char *));
	if (!nargv)
		return NULL;

	nargv[j++] = (char *)interp;
	if (has_optarg)
		nargv[j++] = (char *)optarg;
	nargv[j++] = (char *)path;
	for (i = 1; i < argc; i++)
		nargv[j++] = argv[i];
	nargv[j] = NULL;
	return nargv;
}

/*
 * Decide whether "path" has to be executed through a different interpreter.
 *
 * Returns 1 and fills *argv_out / *envp_out when a redirect is prepared,
 * 0 when the original call should be used unchanged, -1 on allocation
 * failure (caller falls back to the original call).
 */
static int er_prepare(const char *path, char *const argv[], char *const envp[],
		      char ***argv_out, char ***envp_out)
{
	struct er_plan plan;
	char depthbuf[16];
	char **nargv, **nenvp;
	int fd, action, depth;

	if (!path || !*path)
		return 0;
	if (er_bypass())
		return 0;

	depth = er_depth(envp);
	if (depth >= ER_MAX_DEPTH)
		return 0;

	fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY);
	if (fd < 0)
		return 0;	/* let the real call report the error */
	action = er_plan_fd(fd, &plan);
	close(fd);
	if (action != ER_REDIRECT)
		return 0;

	/*
	 * Preserve the kernel's permission semantics.  Executing the
	 * interpreter instead of the script would otherwise make a script
	 * without the execute bit runnable.
	 */
	if (faccessat(AT_FDCWD, path, X_OK, AT_EACCESS) != 0)
		return 0;

	nargv = er_build_argv(plan.interp, plan.optarg, plan.has_optarg,
			      path, argv);
	if (!nargv)
		return -1;

	snprintf(depthbuf, sizeof depthbuf, "%d", depth + 1);
	nenvp = er_env_with(envp, ER_DEPTH_ENV, depthbuf);
	if (!nenvp) {
		free(nargv);
		return -1;
	}

	*argv_out = nargv;
	*envp_out = nenvp;
	return 1;
}

static int er_do_execve(const char *path, char *const argv[], char *const envp[])
{
	char **nargv = NULL, **nenvp = NULL;

	er_resolve();
	if (!real_execve) {
		errno = ENOSYS;
		return -1;
	}

	if (er_prepare(path, argv, envp, &nargv, &nenvp) == 1) {
		real_execve(nargv[0], nargv, nenvp);
		/* Only reached on failure: drop the redirect and let the
		 * kernel deal with the file exactly as before. */
		free(nargv);
		free(nenvp);
	}
	return real_execve(path, argv, envp);
}

static int er_errno_fatal(int err)
{
	/*
	 * Errors that make an execvp() path search continue to the next
	 * directory, mirroring glibc.
	 */
	return !(err == ENOENT || err == ENOTDIR || err == ESTALE ||
		 err == ENODEV || err == ETIMEDOUT || err == EACCES);
}

static int er_execvpe(const char *file, char *const argv[], char *const envp[])
{
	const char *path_env;
	char buf[PATH_MAX];
	size_t flen;
	int seen_eacces = 0;

	if (!file) {
		errno = ENOENT;
		return -1;
	}
	if (strchr(file, '/'))
		return er_do_execve(file, argv, envp);

	flen = strlen(file);
	path_env = getenv("PATH");
	if (!path_env || !*path_env)
		path_env = "/bin:/usr/bin";

	for (;;) {
		const char *end = strchrnul(path_env, ':');
		size_t dlen = (size_t)(end - path_env);
		int have = 0;

		if (dlen == 0) {
			/* empty component means the current directory */
			int n = snprintf(buf, sizeof buf, "./%s", file);

			have = n > 0 && (size_t)n < sizeof buf;
		} else if (dlen + 1 + flen < sizeof buf) {
			memcpy(buf, path_env, dlen);
			buf[dlen] = '/';
			memcpy(buf + dlen + 1, file, flen + 1);
			have = 1;
		}

		if (have) {
			int err;

			er_do_execve(buf, argv, envp);
			err = errno;
			if (err == EACCES)
				seen_eacces = 1;
			else if (er_errno_fatal(err))
				return -1;
		}

		if (*end != ':')
			break;
		path_env = end + 1;
	}

	errno = seen_eacces ? EACCES : ENOENT;
	return -1;
}

/* Find "file" in PATH, used by posix_spawnp before rearranging the call. */
static int er_find_in_path(const char *file, char *out, size_t outsz)
{
	const char *path_env;
	size_t flen = strlen(file);

	if (strchr(file, '/')) {
		if (flen >= outsz)
			return -1;
		memcpy(out, file, flen + 1);
		return 0;
	}

	path_env = getenv("PATH");
	if (!path_env || !*path_env)
		path_env = "/bin:/usr/bin";

	for (;;) {
		const char *end = strchrnul(path_env, ':');
		size_t dlen = (size_t)(end - path_env);

		if (dlen == 0) {
			if (2 + flen < outsz) {
				out[0] = '.';
				out[1] = '/';
				memcpy(out + 2, file, flen + 1);
				if (access(out, X_OK) == 0)
					return 0;
			}
		} else if (dlen + 1 + flen < outsz) {
			memcpy(out, path_env, dlen);
			out[dlen] = '/';
			memcpy(out + dlen + 1, file, flen + 1);
			if (access(out, X_OK) == 0)
				return 0;
		}

		if (*end != ':')
			break;
		path_env = end + 1;
	}
	return -1;
}

static char **er_collect_argv(const char *arg, va_list ap, char ***envp_out)
{
	va_list copy;
	size_t count = 1, i;
	char **argv;

	va_copy(copy, ap);
	while (va_arg(copy, char *) != NULL)
		count++;
	va_end(copy);

	argv = malloc((count + 1) * sizeof(char *));
	if (!argv)
		return NULL;

	argv[0] = (char *)arg;
	for (i = 1; i < count; i++)
		argv[i] = va_arg(ap, char *);
	(void)va_arg(ap, char *);	/* the terminating NULL */
	argv[count] = NULL;

	if (envp_out)
		*envp_out = va_arg(ap, char **);
	return argv;
}

/* ------------------------------------------------------------------ */
/* interposed entry points                                            */
/* ------------------------------------------------------------------ */

int execve(const char *path, char *const argv[], char *const envp[])
{
	return er_do_execve(path, argv, envp);
}

int execv(const char *path, char *const argv[])
{
	return er_do_execve(path, argv, environ);
}

int execvp(const char *file, char *const argv[])
{
	return er_execvpe(file, argv, environ);
}

int execvpe(const char *file, char *const argv[], char *const envp[])
{
	return er_execvpe(file, argv, envp);
}

int execl(const char *path, const char *arg, ...)
{
	va_list ap;
	char **argv;
	int rc;

	va_start(ap, arg);
	argv = er_collect_argv(arg, ap, NULL);
	va_end(ap);
	if (!argv) {
		errno = ENOMEM;
		return -1;
	}
	rc = er_do_execve(path, argv, environ);
	free(argv);
	return rc;
}

int execlp(const char *file, const char *arg, ...)
{
	va_list ap;
	char **argv;
	int rc;

	va_start(ap, arg);
	argv = er_collect_argv(arg, ap, NULL);
	va_end(ap);
	if (!argv) {
		errno = ENOMEM;
		return -1;
	}
	rc = er_execvpe(file, argv, environ);
	free(argv);
	return rc;
}

int execle(const char *path, const char *arg, ...)
{
	va_list ap;
	char **argv;
	char **envp = environ;
	int rc;

	va_start(ap, arg);
	argv = er_collect_argv(arg, ap, &envp);
	va_end(ap);
	if (!argv) {
		errno = ENOMEM;
		return -1;
	}
	rc = er_do_execve(path, argv, envp);
	free(argv);
	return rc;
}

int fexecve(int fd, char *const argv[], char *const envp[])
{
	char proc[64];
	char path[PATH_MAX];
	ssize_t n;

	er_resolve();
	snprintf(proc, sizeof proc, "/proc/self/fd/%d", fd);
	n = readlink(proc, path, sizeof path - 1);
	if (n > 0) {
		path[n] = '\0';
		/*
		 * A path that no interpreter can re-open later (deleted file,
		 * memfd, pipe) is not useful here; fall through to the real
		 * implementation in that case.
		 */
		if (path[0] == '/' && !strstr(path, " (deleted)"))
			er_do_execve(path, argv, envp);
	}
	if (!real_fexecve) {
		errno = ENOSYS;
		return -1;
	}
	return real_fexecve(fd, argv, envp);
}

int posix_spawn(pid_t *pid, const char *path,
		const posix_spawn_file_actions_t *file_actions,
		const posix_spawnattr_t *attrp,
		char *const argv[], char *const envp[])
{
	char **nargv = NULL, **nenvp = NULL;
	int rc;

	er_resolve();
	if (!real_posix_spawn)
		return ENOSYS;

	if (er_prepare(path, argv, envp, &nargv, &nenvp) == 1) {
		rc = real_posix_spawn(pid, nargv[0], file_actions, attrp,
				      nargv, nenvp);
		free(nargv);
		free(nenvp);
		if (rc == 0)
			return 0;
	}
	return real_posix_spawn(pid, path, file_actions, attrp, argv, envp);
}

int posix_spawnp(pid_t *pid, const char *file,
		 const posix_spawn_file_actions_t *file_actions,
		 const posix_spawnattr_t *attrp,
		 char *const argv[], char *const envp[])
{
	char resolved[PATH_MAX];
	char **nargv = NULL, **nenvp = NULL;
	int rc;

	er_resolve();
	if (!real_posix_spawnp)
		return ENOSYS;

	if (er_find_in_path(file, resolved, sizeof resolved) == 0 &&
	    er_prepare(resolved, argv, envp, &nargv, &nenvp) == 1) {
		rc = real_posix_spawn(pid, nargv[0], file_actions, attrp,
				      nargv, nenvp);
		free(nargv);
		free(nenvp);
		if (rc == 0)
			return 0;
	}
	return real_posix_spawnp(pid, file, file_actions, attrp, argv, envp);
}
