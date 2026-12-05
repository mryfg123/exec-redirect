# Shared settings for the whole package (compiler flags, include paths).
include $(top_srcdir)/common.mk

# The test build gets its own prefix so that "make check" never needs write
# access to the prefix the library will be installed into.
AM_CPPFLAGS += -DPREFIX=\"$(ER_PREFIX)\"

check_PROGRAMS = test_shebang erun
test_shebang_SOURCES = test_shebang.c shebang_unit.c

check_LTLIBRARIES = libexec_redirect_test.la
libexec_redirect_test_la_SOURCES = \
	$(top_srcdir)/src/exec_redirect.c \
	$(top_srcdir)/src/shebang.c \
	$(top_srcdir)/src/shebang.h
libexec_redirect_test_la_LDFLAGS = -module -avoid-version -shared \
	-rpath $(abs_builddir)

TESTS = test_shebang run-tests.sh
TESTS_ENVIRONMENT = \
	ER_LIB='$(abs_builddir)/.libs/libexec_redirect_test.so' \
	ER_PREFIX='$(ER_PREFIX)' \
	ER_RUN='$(abs_builddir)/erun'

EXTRA_DIST = run-tests.sh

# The integration tests create the prefix tree they redirect into.
clean-local:
	rm -rf prefix
