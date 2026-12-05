AC_PREREQ([2.69])
AC_INIT([exec-redirect], [0.1.0], [dev@example.com])
AC_CONFIG_SRCDIR([src/exec_redirect.c])
AC_CONFIG_HEADERS([config.h])
AC_CONFIG_MACRO_DIRS([m4])
AM_INIT_AUTOMAKE([foreign subdir-objects])

AC_USE_SYSTEM_EXTENSIONS
AC_PROG_CC
AM_PROG_AR
LT_INIT

# The runtime prefix is baked into the library.  It cannot be changed at
# run time on purpose: this library is injected into every process of a
# prefix installation, so its behaviour has to be predictable.
AC_PREFIX_DEFAULT([/usr/local])

AC_MSG_CHECKING([for the runtime prefix])
AS_IF([test "x$prefix" = xNONE], [prefix=$ac_default_prefix])

# A relative prefix is resolved against the build directory by autoconf and
# would point at a directory that does not exist on the target machine.
AS_CASE([$prefix],
	[/*], [],
	[AC_MSG_ERROR([--prefix must be an absolute path, got "$prefix"])])

# DESTDIR is a packaging staging directory and must never leak into PREFIX.
AS_IF([test "x$prefix" != x/], [prefix=${prefix%/}])
AC_MSG_RESULT([$prefix])

# A prefix containing a quote or a backslash cannot be pasted into a C string
# literal reliably; refuse it instead of generating broken code.
AS_IF([printf '%s' "$prefix" | grep -q '["\\]'],
      [AC_MSG_ERROR([--prefix must not contain quotes or backslashes])])

AC_DEFINE_UNQUOTED([PREFIX], ["$prefix"],
		   [Runtime install prefix, see --prefix])
AC_SUBST([ER_PREFIX], ["$prefix"])

AC_SEARCH_LIBS([dlsym], [dl], [],
	       [AC_MSG_ERROR([dlsym is required but was not found])])

AC_CONFIG_FILES([
	Makefile
	src/Makefile
	tests/Makefile
	exec-redirect.pc
	exec-redirect.sh
])
AC_OUTPUT
