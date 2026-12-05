/*
 * shebang.h - shebang parsing and interpreter path mapping
 *
 * Pure logic, no side effects on the caller's process.  Kept in its own
 * translation unit so that it can be unit tested without loading the
 * LD_PRELOAD shim.
 */

#ifndef EXEC_REDIRECT_SHEBANG_H
#define EXEC_REDIRECT_SHEBANG_H 1

#include <limits.h>
#include <stddef.h>

#ifndef PATH_MAX
# define PATH_MAX 4096
#endif

/*
 * Longest shebang line we are willing to parse.  The kernel itself only
 * looks at the first 256 bytes (127 before Linux 5.1).  We are more
 * generous: since we hand the script to the interpreter ourselves, the
 * kernel limit does not apply to us.
 */
#define ER_SHEBANG_MAX 512

enum er_action {
	ER_NOT_SCRIPT = 0,	/* file does not start with "#!" */
	ER_KEEP = 1,		/* it is a script, but nothing to redirect */
	ER_REDIRECT = 2		/* execute plan->interp instead */
};

struct er_plan {
	char interp[PATH_MAX];		/* mapped interpreter path */
	char optarg[ER_SHEBANG_MAX];	/* optional shebang argument */
	int  has_optarg;
};

/*
 * Inspect the file behind fd (position independent, the fd offset is not
 * modified) and decide what to do.  On ER_REDIRECT the plan is filled in.
 */
enum er_action er_plan_fd(int fd, struct er_plan *plan);

/*
 * Map an interpreter path onto the prefix.  Returns 1 and stores the result
 * in dst when a mapping rule matched, 0 otherwise.  No file system access
 * happens here.
 */
int er_map_interpreter(const char *interp, char *dst, size_t dstsz);

/* The compiled in prefix, normalised (no trailing slash). */
const char *er_prefix(void);

#endif /* EXEC_REDIRECT_SHEBANG_H */
