# common.mk - shared automake settings for every Makefile.am in the package
#
# Included by the top-level Makefile.am as well as by src/ and tests/, so
# compiler flags and internal include paths are defined exactly once.

# Language level and warnings.  _GNU_SOURCE is needed for dlsym(RTLD_NEXT),
# AT_EACCESS, strchrnul, getauxval and friends.
AM_CFLAGS = -Wall -Wextra -std=c99 -D_GNU_SOURCE -D_DEFAULT_SOURCE

# Internal headers plus the generated config.h.
AM_CPPFLAGS = -I$(top_srcdir)/src -I$(top_builddir)
